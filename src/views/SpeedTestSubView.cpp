#include "views/SpeedTestSubView.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace volt {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

// Dial geometry constants (local coordinates around (0, 0))
constexpr float kBezelRadius = 118.0f;
constexpr float kDialRadius = 112.0f;
constexpr float kTickOuterR = 105.0f;
constexpr float kTickMajorInnerR = 96.0f;
constexpr float kTickMinorInnerR = 99.5f;
constexpr float kArcRadius = 88.0f;
constexpr float kArcStrokeW = 7.5f;
constexpr float kLabelRadius = 71.0f;
constexpr float kDialStartDeg = 150.0f; // 8 o'clock
constexpr float kDialSweepDeg = 240.0f; // CW through 12 o'clock (270 deg) to 4 o'clock (390/30 deg)

constexpr std::array<double, 9> kScaleStops = {
    0.0, 5.0, 10.0, 50.0, 100.0, 250.0, 500.0, 750.0, 1000.0
};

constexpr std::array<const wchar_t*, 9> kScaleLabels = {
    L"0", L"5", L"10", L"50", L"100", L"250", L"500", L"750", L"1000"
};

// Spring-damper physics constants (60 FPS smooth supercar needle)
constexpr float kNeedleStiffness = 140.0f;
constexpr float kNeedleDamping = 19.0f;
constexpr float kNeedlePosEps = 0.001f;
constexpr float kNeedleVelEps = 0.002f;

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

void ApplyEllipsisTrimming(IDWriteFactory* dw,
                           IDWriteTextFormat* fmt,
                           IDWriteInlineObject*& signOut) noexcept {
    if (!dw || !fmt) {
        return;
    }
    SafeRelease(signOut);
    if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(fmt, &signOut)) && signOut) {
        DWRITE_TRIMMING trim{};
        trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
        fmt->SetTrimming(&trim, signOut);
    }
}

D2D1_POINT_2F PolarPoint(float radius, float angleDeg) noexcept {
    const float rad = angleDeg * kDegToRad;
    return D2D1::Point2F(std::cos(rad) * radius, std::sin(rad) * radius);
}

D2D1_COLOR_F SamplePlasmaArcColor(float t) noexcept {
    const float k = (std::clamp)(t, 0.0f, 1.0f);
    if (k <= 0.5f) {
        return Theme::LerpColor(Theme::ST32_ARC_S0, Theme::ST32_ARC_S1, k * 2.0f);
    }
    return Theme::LerpColor(Theme::ST32_ARC_S1, Theme::ST32_ARC_S2, (k - 0.5f) * 2.0f);
}

ID2D1PathGeometry* BuildArcGeometry(ID2D1Factory* factory,
                                    float radius,
                                    float startDeg,
                                    float endDeg) noexcept {
    if (!factory || endDeg <= startDeg + 0.01f) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    const D2D1_POINT_2F p0 = PolarPoint(radius, startDeg);
    const D2D1_POINT_2F p1 = PolarPoint(radius, endDeg);
    const float sweep = endDeg - startDeg;

    sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(
        p1,
        D2D1::SizeF(radius, radius),
        0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,
        (sweep > 180.0f) ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildNeedleGeometry(ID2D1Factory* factory,
                                       float tipX,
                                       float tailX,
                                       float halfBaseW,
                                       float tailHalfW) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    sink->BeginFigure(D2D1::Point2F(tipX, 0.0f), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(D2D1::Point2F(0.0f, -halfBaseW));
    sink->AddLine(D2D1::Point2F(tailX, -tailHalfW));
    sink->AddLine(D2D1::Point2F(tailX, tailHalfW));
    sink->AddLine(D2D1::Point2F(0.0f, halfBaseW));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildStarGeometry(ID2D1Factory* factory,
                                     float outerR,
                                     float innerR) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    for (int i = 0; i < 10; ++i) {
        const float deg = -90.0f + static_cast<float>(i) * 36.0f;
        const float r = ((i % 2) == 0) ? outerR : innerR;
        const D2D1_POINT_2F pt = PolarPoint(r, deg);
        if (i == 0) {
            sink->BeginFigure(pt, D2D1_FIGURE_BEGIN_FILLED);
        } else {
            sink->AddLine(pt);
        }
    }
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1LinearGradientBrush* CreateLinearBrush2(ID2D1RenderTarget* rt,
                                             const D2D1_COLOR_F& c0,
                                             const D2D1_COLOR_F& c1) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, c0},
        {1.0f, c1}
    };
    ID2D1GradientStopCollection* col = nullptr;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &col)) || !col) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(1.0f, 0.0f));
    const HRESULT hr = rt->CreateLinearGradientBrush(props, col, &br);
    col->Release();
    return SUCCEEDED(hr) ? br : nullptr;
}

ID2D1LinearGradientBrush* CreateLinearBrush3(ID2D1RenderTarget* rt,
                                             const D2D1_COLOR_F& c0,
                                             const D2D1_COLOR_F& c1,
                                             const D2D1_COLOR_F& c2) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[3] = {
        {0.0f, c0},
        {0.5f, c1},
        {1.0f, c2}
    };
    ID2D1GradientStopCollection* col = nullptr;
    if (FAILED(rt->CreateGradientStopCollection(stops, 3, &col)) || !col) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(1.0f, 0.0f));
    const HRESULT hr = rt->CreateLinearGradientBrush(props, col, &br);
    col->Release();
    return SUCCEEDED(hr) ? br : nullptr;
}

float EstimateMetricValueWidth(const std::wstring& s) noexcept {
    float w = 0.0f;
    for (wchar_t ch : s) {
        if (ch >= L'0' && ch <= L'9') {
            w += 11.8f;
        } else if (ch == L'.' || ch == L',') {
            w += 5.6f;
        } else if (ch == L' ') {
            w += 5.2f;
        } else if (ch == L'm' || ch == L'M' || ch == L'W') {
            w += 17.5f;
        } else if (ch == L's') {
            w += 9.8f;
        } else {
            w += 11.5f;
        }
    }
    return w + 5.0f;
}

std::wstring FormatTwoDecimals(double val) {
    wchar_t buf[32]{};
    const double clamped = (std::max)(0.0, val);
    std::swprintf(buf, 32, L"%.2f", clamped);
    return std::wstring(buf);
}

std::wstring FormatOneDecimal(double val) {
    wchar_t buf[32]{};
    const double clamped = (std::max)(0.0, val);
    std::swprintf(buf, 32, L"%.1f", clamped);
    return std::wstring(buf);
}

std::wstring FormatRoundedInt(double val) {
    wchar_t buf[32]{};
    const int rounded = static_cast<int>(std::lround((std::max)(0.0, val)));
    std::swprintf(buf, 32, L"%d", rounded);
    return std::wstring(buf);
}

const wchar_t* RatingLabelForStars(int stars) noexcept {
    switch (stars) {
        case 5: return L"Xuất sắc";
        case 4: return L"Tốt";
        case 3: return L"Khá";
        case 2: return L"Trung bình";
        case 1: return L"Yếu";
        default: return L"Chưa đo";
    }
}

void RatingBadgeColors(int stars, D2D1_COLOR_F& bg, D2D1_COLOR_F& fg) noexcept {
    switch (stars) {
        case 5:
            bg = Theme::STATUS_OK_BG;
            fg = Theme::STATUS_OK;
            break;
        case 4:
            bg = Theme::HEADER_PILL_BG;
            fg = Theme::HEADER_PILL_TEXT;
            break;
        case 3:
            bg = Theme::ACCENT_SOFT_BG;
            fg = Theme::ACCENT_TEXT;
            break;
        case 2:
            bg = Theme::STATUS_WARN_BG;
            fg = Theme::STATUS_WARN;
            break;
        case 1:
            bg = Theme::STATUS_ERROR_BG;
            fg = Theme::STATUS_ERROR;
            break;
        default:
            bg = Theme::TURBO_PILL_NEUTRAL_BG;
            fg = Theme::TURBO_PILL_NEUTRAL_TEXT;
            break;
    }
}

// Clean thin vector glyphs for metric cards & 4 star rating categories (ZERO lightning!)
void DrawDownloadArrowIcon(const UiResources& ui, const D2D1_RECT_F& r, const D2D1_COLOR_F& color, ID2D1StrokeStyle* stroke) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);
    const float cx = (r.left + r.right) * 0.5f;
    const float w = r.right - r.left;
    const float h = r.bottom - r.top;
    ui.rt->DrawLine(D2D1::Point2F(cx, r.top + h * 0.14f), D2D1::Point2F(cx, r.top + h * 0.68f), ui.brush, 1.7f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(cx - w * 0.24f, r.top + h * 0.46f), D2D1::Point2F(cx, r.top + h * 0.70f), ui.brush, 1.7f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(cx + w * 0.24f, r.top + h * 0.46f), D2D1::Point2F(cx, r.top + h * 0.70f), ui.brush, 1.7f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(r.left + w * 0.18f, r.bottom - h * 0.14f), D2D1::Point2F(r.right - w * 0.18f, r.bottom - h * 0.14f), ui.brush, 1.7f, stroke);
}

void DrawUploadArrowIcon(const UiResources& ui, const D2D1_RECT_F& r, const D2D1_COLOR_F& color, ID2D1StrokeStyle* stroke) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);
    const float cx = (r.left + r.right) * 0.5f;
    const float w = r.right - r.left;
    const float h = r.bottom - r.top;
    ui.rt->DrawLine(D2D1::Point2F(cx, r.top + h * 0.68f), D2D1::Point2F(cx, r.top + h * 0.14f), ui.brush, 1.7f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(cx - w * 0.24f, r.top + h * 0.38f), D2D1::Point2F(cx, r.top + h * 0.14f), ui.brush, 1.7f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(cx + w * 0.24f, r.top + h * 0.38f), D2D1::Point2F(cx, r.top + h * 0.14f), ui.brush, 1.7f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(r.left + w * 0.18f, r.bottom - h * 0.14f), D2D1::Point2F(r.right - w * 0.18f, r.bottom - h * 0.14f), ui.brush, 1.7f, stroke);
}

void DrawPingPulseIcon(const UiResources& ui, const D2D1_RECT_F& r, const D2D1_COLOR_F& color, ID2D1StrokeStyle* stroke) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);
    const float w = r.right - r.left;
    const float h = r.bottom - r.top;
    const float cy = (r.top + r.bottom) * 0.5f;
    const D2D1_POINT_2F pts[6] = {
        D2D1::Point2F(r.left + w * 0.08f, cy),
        D2D1::Point2F(r.left + w * 0.28f, cy),
        D2D1::Point2F(r.left + w * 0.42f, r.top + h * 0.18f),
        D2D1::Point2F(r.left + w * 0.58f, r.bottom - h * 0.18f),
        D2D1::Point2F(r.left + w * 0.72f, cy),
        D2D1::Point2F(r.right - w * 0.08f, cy)
    };
    for (int i = 0; i < 5; ++i) {
        ui.rt->DrawLine(pts[i], pts[i + 1], ui.brush, 1.65f, stroke);
    }
}

void DrawDnsServerIcon(const UiResources& ui, const D2D1_RECT_F& r, const D2D1_COLOR_F& color) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    const float w = r.right - r.left;
    const float h = r.bottom - r.top;
    const D2D1_RECT_F topBox = D2D1::RectF(r.left + w * 0.12f, r.top + h * 0.16f, r.right - w * 0.12f, r.top + h * 0.46f);
    const D2D1_RECT_F botBox = D2D1::RectF(r.left + w * 0.12f, r.top + h * 0.54f, r.right - w * 0.12f, r.bottom - h * 0.16f);
    ui.brush->SetColor(col);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(topBox, 2.5f, 2.5f), ui.brush, 1.5f);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(botBox, 2.5f, 2.5f), ui.brush, 1.5f);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(topBox.left + 3.5f, (topBox.top + topBox.bottom) * 0.5f), 1.1f, 1.1f), ui.brush);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(botBox.left + 3.5f, (botBox.top + botBox.bottom) * 0.5f), 1.1f, 1.1f), ui.brush);
}

void DrawGamepadIcon(const UiResources& ui, const D2D1_RECT_F& r, const D2D1_COLOR_F& color, ID2D1StrokeStyle* stroke) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    const float w = r.right - r.left;
    const float h = r.bottom - r.top;
    const D2D1_RECT_F body = D2D1::RectF(r.left + w * 0.10f, r.top + h * 0.25f, r.right - w * 0.10f, r.bottom - h * 0.25f);
    ui.brush->SetColor(col);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(body, 5.5f, 5.5f), ui.brush, 1.55f);
    const float cy = (body.top + body.bottom) * 0.5f;
    // Left D-pad cross
    const float dx = body.left + (body.right - body.left) * 0.28f;
    ui.rt->DrawLine(D2D1::Point2F(dx - 2.4f, cy), D2D1::Point2F(dx + 2.4f, cy), ui.brush, 1.4f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(dx, cy - 2.4f), D2D1::Point2F(dx, cy + 2.4f), ui.brush, 1.4f, stroke);
    // Right action dots
    const float bx = body.right - (body.right - body.left) * 0.28f;
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bx + 1.8f, cy - 1.4f), 1.15f, 1.15f), ui.brush);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bx - 1.5f, cy + 1.4f), 1.15f, 1.15f), ui.brush);
}

void DrawGlobeIcon(const UiResources& ui, const D2D1_RECT_F& r, const D2D1_COLOR_F& color, ID2D1StrokeStyle* stroke) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    const float rad = (std::min)(r.right - r.left, r.bottom - r.top) * 0.40f;
    ui.brush->SetColor(col);
    ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), ui.brush, 1.5f);
    ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad * 0.48f, rad), ui.brush, 1.25f);
    ui.rt->DrawLine(D2D1::Point2F(cx - rad, cy), D2D1::Point2F(cx + rad, cy), ui.brush, 1.25f, stroke);
}

void DrawPlayScreenIcon(const UiResources& ui, const D2D1_RECT_F& r, const D2D1_COLOR_F& color, ID2D1StrokeStyle* stroke) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    const float w = r.right - r.left;
    const float h = r.bottom - r.top;
    const D2D1_RECT_F scr = D2D1::RectF(r.left + w * 0.12f, r.top + h * 0.20f, r.right - w * 0.12f, r.bottom - h * 0.22f);
    ui.brush->SetColor(col);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(scr, 3.0f, 3.0f), ui.brush, 1.5f);
    const float cx = (scr.left + scr.right) * 0.5f;
    const float cy = (scr.top + scr.bottom) * 0.5f;
    ui.rt->DrawLine(D2D1::Point2F(cx - 2.0f, cy - 2.6f), D2D1::Point2F(cx + 2.8f, cy), ui.brush, 1.5f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(cx + 2.8f, cy), D2D1::Point2F(cx - 2.0f, cy + 2.6f), ui.brush, 1.5f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(cx - 2.0f, cy + 2.6f), D2D1::Point2F(cx - 2.0f, cy - 2.6f), ui.brush, 1.5f, stroke);
}

void DrawVideoCamIcon(const UiResources& ui, const D2D1_RECT_F& r, const D2D1_COLOR_F& color, ID2D1StrokeStyle* stroke) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    const float w = r.right - r.left;
    const float h = r.bottom - r.top;
    const D2D1_RECT_F cam = D2D1::RectF(r.left + w * 0.12f, r.top + h * 0.26f, r.left + w * 0.66f, r.bottom - h * 0.26f);
    const float cy = (cam.top + cam.bottom) * 0.5f;
    ui.brush->SetColor(col);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(cam, 2.8f, 2.8f), ui.brush, 1.5f);
    const float lx = cam.right + 1.0f;
    const float rx = r.right - w * 0.12f;
    ui.rt->DrawLine(D2D1::Point2F(lx, cy - 1.5f), D2D1::Point2F(rx, cy - 3.6f), ui.brush, 1.45f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(rx, cy - 3.6f), D2D1::Point2F(rx, cy + 3.6f), ui.brush, 1.45f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(rx, cy + 3.6f), D2D1::Point2F(lx, cy + 1.5f), ui.brush, 1.45f, stroke);
}

void DrawPlayTriangleMini(const UiResources& ui, float cx, float cy, const D2D1_COLOR_F& color, ID2D1StrokeStyle* stroke) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);
    ui.rt->DrawLine(D2D1::Point2F(cx - 3.2f, cy - 4.2f), D2D1::Point2F(cx + 4.0f, cy), ui.brush, 1.7f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(cx + 4.0f, cy), D2D1::Point2F(cx - 3.2f, cy + 4.2f), ui.brush, 1.7f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(cx - 3.2f, cy + 4.2f), D2D1::Point2F(cx - 3.2f, cy - 4.2f), ui.brush, 1.7f, stroke);
}

} // namespace

SpeedTestSubView::SpeedTestSubView() = default;

SpeedTestSubView::~SpeedTestSubView() {
    ReleaseAllResources();
}

void SpeedTestSubView::SetCallbacks(SpeedTestSubViewCallbacks cb) {
    callbacks_ = std::move(cb);
}

void SpeedTestSubView::SetSnapshot(const SpeedTestSnapshot& snap) {
    snap_ = snap;
    if (!snap_.activeDnsText.empty() && snap_.activeDnsText != activeDnsLabel_) {
        activeDnsLabel_ = snap_.activeDnsText;
        dnsPillText_ = L"DNS: " + activeDnsLabel_;
        dnsPillWidthDirty_ = true;
    }

    targetProgress_ = (std::clamp)(snap_.progress01, 0.0f, 1.0f);

    switch (snap_.phase) {
        case SpeedTestPhase::Download:
        case SpeedTestPhase::Upload:
            targetMbps_ = (std::max)(0.0, snap_.liveMbps);
            targetNeedleNorm_ = SpeedToNormalized(targetMbps_);
            break;
        case SpeedTestPhase::Completed:
            targetProgress_ = 1.0f;
            targetMbps_ = (std::max)(0.0, snap_.downloadMbps);
            targetNeedleNorm_ = SpeedToNormalized(targetMbps_);
            break;
        case SpeedTestPhase::MetaPing:
            targetMbps_ = 0.0;
            targetNeedleNorm_ = 0.0f;
            break;
        case SpeedTestPhase::Idle:
        case SpeedTestPhase::Cancelled:
        case SpeedTestPhase::Failed:
        default:
            targetMbps_ = 0.0;
            targetNeedleNorm_ = 0.0f;
            if (snap_.phase == SpeedTestPhase::Idle) {
                targetProgress_ = 0.0f;
                displayedProgress_ = 0.0f;
            }
            break;
    }
}

void SpeedTestSubView::SetActiveDnsLabel(const std::wstring& dnsLabel) {
    const std::wstring clean = dnsLabel.empty() ? L"Tự động DHCP" : dnsLabel;
    if (clean != activeDnsLabel_) {
        activeDnsLabel_ = clean;
        dnsPillText_ = L"DNS: " + activeDnsLabel_;
        dnsPillWidthDirty_ = true;
    }
}

bool SpeedTestSubView::IsRunning() const noexcept {
    return snap_.phase == SpeedTestPhase::MetaPing ||
           snap_.phase == SpeedTestPhase::Download ||
           snap_.phase == SpeedTestPhase::Upload;
}

float SpeedTestSubView::SpeedToNormalized(double mbps) noexcept {
    if (mbps <= 0.0) {
        return 0.0f;
    }
    if (mbps >= kScaleStops.back()) {
        return 1.0f;
    }
    constexpr size_t kIntervals = kScaleStopCount - 1u; // 8 equal 30-deg intervals
    for (size_t i = 0; i < kIntervals; ++i) {
        if (mbps <= kScaleStops[i + 1u]) {
            const double span = kScaleStops[i + 1u] - kScaleStops[i];
            const double frac = (span > 0.0) ? ((mbps - kScaleStops[i]) / span) : 0.0;
            return static_cast<float>((static_cast<double>(i) + frac) / static_cast<double>(kIntervals));
        }
    }
    return 1.0f;
}

SpeedTestSubView::LayoutMetrics SpeedTestSubView::ComputeLayout(const D2D1_RECT_F& bounds) const noexcept {
    LayoutMetrics m{};
    const float left = bounds.left;
    const float top = bounds.top;
    const float right = bounds.right;
    const float bottom = bounds.bottom;
    const float width = (std::max)(480.0f, right - left);
    const float height = (std::max)(380.0f, bottom - top);

    // 1. Top Header Row (h = 44px)
    constexpr float kHeaderH = 44.0f;
    m.headerRect = D2D1::RectF(left, top, right, top + kHeaderH);

    constexpr float kBtnH = 34.0f;
    const float btnTop = top + (kHeaderH - kBtnH) * 0.5f;
    constexpr float kPrimaryBtnW = 134.0f;
    constexpr float kDnsBtnW = 96.0f;
    constexpr float kBtnGap = 10.0f;

    m.btnPrimaryCtaRect = D2D1::RectF(right - kPrimaryBtnW, btnTop, right, btnTop + kBtnH);
    m.btnOpenDnsRect = D2D1::RectF(
        m.btnPrimaryCtaRect.left - kBtnGap - kDnsBtnW,
        btnTop,
        m.btnPrimaryCtaRect.left - kBtnGap,
        btnTop + kBtnH);

    // 3. Bottom Unified 4-Column Network Telemetry Strip (h = 72px)
    constexpr float kStripH = 72.0f;
    constexpr float kRowGap = 12.0f;
    m.stripRect = D2D1::RectF(left, bottom - kStripH, right, bottom);
    const float cellW = width * 0.25f;
    for (size_t i = 0; i < 4u; ++i) {
        const float cx0 = left + static_cast<float>(i) * cellW;
        const float cx1 = (i == 3u) ? right : (cx0 + cellW);
        m.stripCellRects[i] = D2D1::RectF(cx0, m.stripRect.top, cx1, m.stripRect.bottom);
    }

    // 2. Upper Asymmetric 2-Column Main Stage
    const float stageTop = m.headerRect.bottom + kRowGap;
    const float stageBot = (std::max)(stageTop + 260.0f, m.stripRect.top - kRowGap);
    constexpr float kColGap = 14.0f;
    const float leftW = (std::clamp)(std::round(width * 0.425f), 370.0f, 436.0f);

    m.leftCardRect = D2D1::RectF(left, stageTop, left + leftW, stageBot);
    m.rightCardRect = D2D1::RectF(m.leftCardRect.right + kColGap, stageTop, right, stageBot);

    // Left Card: Dial Center & Mandatory Bottom Live Progress Bar
    constexpr float kLeftHeaderH = 44.0f;
    constexpr float kProgressZoneH = 62.0f;
    const float progTop = m.leftCardRect.bottom - kProgressZoneH;
    m.progressZoneRect = D2D1::RectF(
        m.leftCardRect.left + 18.0f,
        progTop,
        m.leftCardRect.right - 18.0f,
        m.leftCardRect.bottom - 12.0f);
    m.progressTrackRect = D2D1::RectF(
        m.progressZoneRect.left,
        m.progressZoneRect.top + 32.0f,
        m.progressZoneRect.right,
        m.progressZoneRect.top + 40.0f);

    const float dialAreaTop = m.leftCardRect.top + kLeftHeaderH + 4.0f;
    const float dialAreaBot = progTop - 6.0f;
    const float dialAreaW = (std::max)(160.0f, (m.leftCardRect.right - m.leftCardRect.left) - 24.0f);
    const float dialAreaH = (std::max)(160.0f, dialAreaBot - dialAreaTop);
    m.dialCenter = D2D1::Point2F(
        (m.leftCardRect.left + m.leftCardRect.right) * 0.5f,
        (dialAreaTop + dialAreaBot) * 0.5f + 2.0f);

    const float neededDiameter = (kBezelRadius + 8.0f) * 2.0f;
    const float fitScale = (std::min)(dialAreaW / neededDiameter, dialAreaH / neededDiameter);
    m.dialScale = (std::clamp)(fitScale, 0.72f, 1.0f);

    // Right Card: 2x2 Big Metric Cards + Section Heading + 2x2 Star Rating Cards
    constexpr float kRightPad = 16.0f;
    const float rLeft = m.rightCardRect.left + kRightPad;
    const float rRight = m.rightCardRect.right - kRightPad;
    const float rInnerW = (std::max)(240.0f, rRight - rLeft);
    constexpr float kGridGap = 10.0f;
    const float halfW = (rInnerW - kGridGap) * 0.5f;

    const float rTop = m.rightCardRect.top + 14.0f;
    const float rHeaderBot = rTop + 30.0f;
    const float rBot = m.rightCardRect.bottom - 14.0f;
    const float availH = (std::max)(200.0f, rBot - rHeaderBot - 10.0f);

    constexpr float kMidHeadingH = 24.0f;
    constexpr float kMidGapTop = 12.0f;
    constexpr float kMidGapBot = 8.0f;
    const float cardsTotalH = (std::max)(140.0f, availH - kMidHeadingH - kMidGapTop - kMidGapBot - kGridGap * 2.0f);
    const float metricH = std::floor(cardsTotalH * 0.265f);
    const float ratingH = std::floor((cardsTotalH - metricH * 2.0f) * 0.5f);

    const float mStartY = rHeaderBot + 10.0f;
    for (int row = 0; row < 2; ++row) {
        const float y0 = mStartY + static_cast<float>(row) * (metricH + kGridGap);
        for (int col = 0; col < 2; ++col) {
            const float x0 = rLeft + static_cast<float>(col) * (halfW + kGridGap);
            const size_t idx = static_cast<size_t>(row * 2 + col);
            m.metricCardRects[idx] = D2D1::RectF(x0, y0, x0 + halfW, y0 + metricH);
        }
    }

    const float ratingHeadY = mStartY + metricH * 2.0f + kGridGap + kMidGapTop;
    m.ratingHeadingRect = D2D1::RectF(rLeft, ratingHeadY, rRight, ratingHeadY + kMidHeadingH);

    const float sStartY = m.ratingHeadingRect.bottom + kMidGapBot;
    for (int row = 0; row < 2; ++row) {
        const float y0 = sStartY + static_cast<float>(row) * (ratingH + kGridGap);
        const float y1 = (row == 1) ? rBot : (y0 + ratingH);
        for (int col = 0; col < 2; ++col) {
            const float x0 = rLeft + static_cast<float>(col) * (halfW + kGridGap);
            const size_t idx = static_cast<size_t>(row * 2 + col);
            m.ratingCardRects[idx] = D2D1::RectF(x0, y0, x0 + halfW, (std::max)(y0 + 48.0f, y1));
        }
    }

    (void)height;
    return m;
}

SpeedTestSubView::HitKind SpeedTestSubView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (draw::PointInRect(x, y, m.btnPrimaryCtaRect)) {
        return HitKind::BtnPrimaryCta;
    }
    if (draw::PointInRect(x, y, m.btnOpenDnsRect)) {
        return HitKind::BtnOpenDns;
    }
    return HitKind::None;
}

void SpeedTestSubView::EnsureFactoryResources(const UiResources& ui) noexcept {
    if (factoryResReady_ || !ui.factory || !ui.dw) {
        return;
    }

    // 1. Stroke styles
    {
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
        ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStroke_);
    }
    {
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER);
        ui.factory->CreateStrokeStyle(props, nullptr, 0, &flatStroke_);
    }

    // 2. Pre-baked 65 precision speed ticks (9 major stops + 56 minor ticks, 3.75 deg apart)
    {
        ID2D1PathGeometry* minorGeo = nullptr;
        ID2D1PathGeometry* majorGeo = nullptr;
        if (SUCCEEDED(ui.factory->CreatePathGeometry(&minorGeo)) && minorGeo &&
            SUCCEEDED(ui.factory->CreatePathGeometry(&majorGeo)) && majorGeo) {
            ID2D1GeometrySink* minorSink = nullptr;
            ID2D1GeometrySink* majorSink = nullptr;
            if (SUCCEEDED(minorGeo->Open(&minorSink)) && minorSink &&
                SUCCEEDED(majorGeo->Open(&majorSink)) && majorSink) {
                constexpr int kTotalIntervals = 64; // 8 major intervals * 8 subdivisions = 65 ticks
                for (int i = 0; i <= kTotalIntervals; ++i) {
                    const float deg = kDialStartDeg + (kDialSweepDeg * static_cast<float>(i)) / static_cast<float>(kTotalIntervals);
                    const bool isMajor = ((i % 8) == 0);
                    const D2D1_POINT_2F pIn = PolarPoint(isMajor ? kTickMajorInnerR : kTickMinorInnerR, deg);
                    const D2D1_POINT_2F pOut = PolarPoint(kTickOuterR, deg);
                    ID2D1GeometrySink* s = isMajor ? majorSink : minorSink;
                    s->BeginFigure(pIn, D2D1_FIGURE_BEGIN_HOLLOW);
                    s->AddLine(pOut);
                    s->EndFigure(D2D1_FIGURE_END_OPEN);
                }
                minorSink->Close();
                majorSink->Close();
                minorSink->Release();
                majorSink->Release();
                minorTicksGeo_ = minorGeo;
                majorTicksGeo_ = majorGeo;
            } else {
                SafeRelease(minorSink);
                SafeRelease(majorSink);
                SafeRelease(minorGeo);
                SafeRelease(majorGeo);
            }
        } else {
            SafeRelease(minorGeo);
            SafeRelease(majorGeo);
        }
    }

    // 3. Pre-baked 240-deg Plasma Arc Track + 64 gradient arc segments
    arcTrackGeo_ = BuildArcGeometry(ui.factory, kArcRadius, kDialStartDeg, kDialStartDeg + kDialSweepDeg);
    const float segStep = kDialSweepDeg / static_cast<float>(kArcSegments);
    for (size_t i = 0; i < kArcSegments; ++i) {
        const float a0 = kDialStartDeg + static_cast<float>(i) * segStep;
        const float a1 = a0 + segStep + 0.35f; // tiny overlap prevents hairline seams
        arcSegGeos_[i] = BuildArcGeometry(
            ui.factory, kArcRadius, a0, (std::min)(kDialStartDeg + kDialSweepDeg, a1));
    }

    // 4. Pre-baked Supercar Needle geometries (pointing along +X at 0 deg) & 5-point Star
    needleGlowGeo_ = BuildNeedleGeometry(ui.factory, 82.0f, -15.0f, 3.8f, 1.8f);
    needleCoreGeo_ = BuildNeedleGeometry(ui.factory, 84.5f, -13.5f, 2.2f, 1.1f);
    starGeo_ = BuildStarGeometry(ui.factory, 7.2f, 3.1f);

    // 5. Cached DirectWrite Text Formats (ZERO per-frame creation!)
    auto makeFmt = [&](float size, DWRITE_FONT_WEIGHT weight, IDWriteTextFormat*& out, int ellipsisSlot) {
        ui.dw->CreateTextFormat(
            Theme::FONT_FAMILY, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, size, L"vi-VN", &out);
        if (out && ellipsisSlot >= 0 && ellipsisSlot < static_cast<int>(ellipsisSigns_.size())) {
            ApplyEllipsisTrimming(ui.dw, out, ellipsisSigns_[static_cast<size_t>(ellipsisSlot)]);
        }
    };

    makeFmt(20.0f, DWRITE_FONT_WEIGHT_BOLD,      fontTitle20Bold_,   0);
    makeFmt(14.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, fontCard14Semi_,    1);
    makeFmt(9.5f,  DWRITE_FONT_WEIGHT_SEMI_BOLD, fontDialScale_,    -1);
    makeFmt(26.0f, DWRITE_FONT_WEIGHT_BOLD,      fontDialHero_,     -1);
    makeFmt(11.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, fontDialUnit_,     -1);
    makeFmt(21.0f, DWRITE_FONT_WEIGHT_BOLD,      fontMetricVal_,     2);
    makeFmt(12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, fontMetricUnit_,    3);
    makeFmt(12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, fontLabelSemi_,     4);
    makeFmt(10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, fontMicroCaps_,     5);
    makeFmt(13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, fontTelemetryVal_,  6);

    cachedTitleW_ = draw::MeasureTextWidth(
        ui, L"Đo tốc độ mạng & DNS", fontTitle20Bold_ ? fontTitle20Bold_ : ui.fontTitle, 420.0f);
    dnsPillWidthDirty_ = true;

    factoryResReady_ = true;
}

void SpeedTestSubView::EnsureDeviceResources(ID2D1RenderTarget* rt) noexcept {
    if (deviceResReady_ || !rt) {
        return;
    }

    brBezel_ = CreateLinearBrush2(rt, Theme::ST32_BEZEL_S0, Theme::ST32_BEZEL_S1);

    // Radial gradient for Obsidian-Carbon dial disk
    {
        const D2D1_GRADIENT_STOP stops[2] = {
            {0.0f, Theme::ST32_DIAL_BG_CENTER},
            {1.0f, Theme::ST32_DIAL_BG_EDGE}
        };
        ID2D1GradientStopCollection* col = nullptr;
        if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &col)) && col) {
            const D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES props = D2D1::RadialGradientBrushProperties(
                D2D1::Point2F(0.0f, -14.0f),
                D2D1::Point2F(0.0f, -10.0f),
                kDialRadius,
                kDialRadius);
            rt->CreateRadialGradientBrush(props, col, &brDialDisk_);
            col->Release();
        }
    }

    brProgressFill_ = CreateLinearBrush3(rt, Theme::ST32_ARC_S0, Theme::ST32_ARC_S1, Theme::ST32_ARC_S2);
    brProgressShimmer_ = CreateLinearBrush3(
        rt,
        Theme::WithAlpha(Theme::ST32_PROG_SHIMMER, 0.0f),
        Theme::ST32_PROG_SHIMMER,
        Theme::WithAlpha(Theme::ST32_PROG_SHIMMER, 0.0f));

    brCtaNormal_  = CreateLinearBrush2(rt, Theme::BRAND_LOGO_START, Theme::BRAND_LOGO_END);
    brCtaHover_   = CreateLinearBrush2(rt, Theme::BTN_PRIMARY_TOP, Theme::BRAND_LOGO_END);
    brCtaPressed_ = CreateLinearBrush2(rt, Theme::BTN_PRIMARY_PRESSED_TOP, Theme::BRAND_LOGO_START);
    brStopNormal_ = CreateLinearBrush2(rt, Theme::OD29_CORE_STOP_TOP, Theme::OD29_CORE_STOP_BOT);
    brStopHover_  = CreateLinearBrush2(rt, Theme::WINBTN_CLOSE_HOVER_TOP, Theme::WINBTN_CLOSE_HOVER_BOT);

    deviceResReady_ = true;
}

void SpeedTestSubView::ReleaseDeviceResources() noexcept {
    SafeRelease(brBezel_);
    SafeRelease(brDialDisk_);
    SafeRelease(brProgressFill_);
    SafeRelease(brProgressShimmer_);
    SafeRelease(brCtaNormal_);
    SafeRelease(brCtaHover_);
    SafeRelease(brCtaPressed_);
    SafeRelease(brStopNormal_);
    SafeRelease(brStopHover_);
    deviceResReady_ = false;
}

void SpeedTestSubView::ReleaseAllResources() noexcept {
    ReleaseDeviceResources();

    SafeRelease(roundStroke_);
    SafeRelease(flatStroke_);
    SafeRelease(minorTicksGeo_);
    SafeRelease(majorTicksGeo_);
    SafeRelease(arcTrackGeo_);
    for (auto*& g : arcSegGeos_) {
        SafeRelease(g);
    }
    SafeRelease(needleGlowGeo_);
    SafeRelease(needleCoreGeo_);
    SafeRelease(starGeo_);

    SafeRelease(fontTitle20Bold_);
    SafeRelease(fontCard14Semi_);
    SafeRelease(fontDialScale_);
    SafeRelease(fontDialHero_);
    SafeRelease(fontDialUnit_);
    SafeRelease(fontMetricVal_);
    SafeRelease(fontMetricUnit_);
    SafeRelease(fontLabelSemi_);
    SafeRelease(fontMicroCaps_);
    SafeRelease(fontTelemetryVal_);
    for (auto*& s : ellipsisSigns_) {
        SafeRelease(s);
    }
    factoryResReady_ = false;
}

void SpeedTestSubView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    EnsureFactoryResources(ui);
    EnsureDeviceResources(ui.rt);

    if (dnsPillWidthDirty_ && ui.dw) {
        const float textW = draw::MeasureTextWidth(ui, dnsPillText_, ui.fontBadge, 280.0f);
        cachedDnsPillW_ = (std::clamp)(textW + 26.0f, 90.0f, 260.0f);
        dnsPillWidthDirty_ = false;
    }

    const LayoutMetrics m = ComputeLayout(bounds);

    ui.rt->PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_ALIASED);

    RenderHeader(ui, m);
    RenderTachometerCard(ui, m);
    RenderMetricsAndRatingsCard(ui, m);
    RenderNetworkStrip(ui, m);

    ui.rt->PopAxisAlignedClip();
}

void SpeedTestSubView::RenderHeader(const UiResources& ui, const LayoutMetrics& m) const noexcept {
    IDWriteTextFormat* titleFmt = fontTitle20Bold_ ? fontTitle20Bold_ : ui.fontTitle;
    const float maxLeftRight = m.btnOpenDnsRect.left - 14.0f;
    const float titleW = (cachedTitleW_ > 0.0f) ? cachedTitleW_ : 225.0f;
    const float titleRight = (std::min)(maxLeftRight, m.headerRect.left + titleW + 4.0f);

    draw::DrawTextClipped(
        ui,
        L"Đo tốc độ mạng & DNS",
        titleFmt,
        D2D1::RectF(m.headerRect.left, m.headerRect.top, titleRight, m.headerRect.bottom),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Inline DNS Pill beside title
    const float pillLeft = titleRight + 10.0f;
    const float pillMaxW = maxLeftRight - pillLeft;
    if (pillMaxW >= 78.0f) {
        const float pillW = (std::min)(pillMaxW, (cachedDnsPillW_ > 0.0f) ? cachedDnsPillW_ : 150.0f);
        constexpr float kPillH = 26.0f;
        const float pillTop = m.headerRect.top + (m.headerRect.bottom - m.headerRect.top - kPillH) * 0.5f;
        const D2D1_RECT_F pillR = D2D1::RectF(pillLeft, pillTop, pillLeft + pillW, pillTop + kPillH);

        draw::FillRoundRect(ui, pillR, 13.0f, Theme::HEADER_PILL_BG);
        draw::DrawRoundRect(ui, pillR, 13.0f, Theme::HEADER_PILL_BORDER, 1.0f);
        draw::FillCircle(
            ui,
            pillR.left + 10.0f,
            (pillR.top + pillR.bottom) * 0.5f,
            3.0f,
            Theme::BRAND_LOGO_START);
        draw::DrawTextClipped(
            ui,
            dnsPillText_,
            ui.fontBadge,
            D2D1::RectF(pillR.left + 17.0f, pillR.top, pillR.right - 8.0f, pillR.bottom),
            Theme::HEADER_PILL_TEXT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Secondary Button: "Đổi DNS →"
    draw::DrawSecondaryButton(
        ui,
        m.btnOpenDnsRect,
        L"Đổi DNS →",
        hover_ == HitKind::BtnOpenDns,
        pressed_ == HitKind::BtnOpenDns,
        Theme::RADIUS_PRIMARY_BTN);

    // Primary CTA Button: "Bắt đầu đo" / "Kiểm tra lại" / Coral "Dừng đo"
    const bool running = IsRunning();
    const bool hov = (hover_ == HitKind::BtnPrimaryCta);
    const bool prs = (pressed_ == HitKind::BtnPrimaryCta);
    ID2D1LinearGradientBrush* ctaBr = nullptr;
    if (running) {
        ctaBr = (hov || prs) ? brStopHover_ : brStopNormal_;
    } else {
        ctaBr = prs ? brCtaPressed_ : (hov ? brCtaHover_ : brCtaNormal_);
    }

    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (ctaBr && op > 0.001f) {
        ctaBr->SetStartPoint(D2D1::Point2F(m.btnPrimaryCtaRect.left, m.btnPrimaryCtaRect.top));
        ctaBr->SetEndPoint(D2D1::Point2F(m.btnPrimaryCtaRect.right, m.btnPrimaryCtaRect.bottom));
        ctaBr->SetOpacity(op);
        ui.rt->FillRoundedRectangle(
            D2D1::RoundedRect(m.btnPrimaryCtaRect, Theme::RADIUS_PRIMARY_BTN, Theme::RADIUS_PRIMARY_BTN),
            ctaBr);
    } else {
        draw::FillRoundRect(
            ui, m.btnPrimaryCtaRect, Theme::RADIUS_PRIMARY_BTN,
            running ? Theme::OD29_CORE_STOP_TOP : Theme::BRAND_LOGO_START);
    }

    const float btnCy = (m.btnPrimaryCtaRect.top + m.btnPrimaryCtaRect.bottom) * 0.5f;
    const float iconX = m.btnPrimaryCtaRect.left + 18.0f;
    if (running) {
        draw::FillRoundRect(
            ui,
            D2D1::RectF(iconX - 4.0f, btnCy - 4.0f, iconX + 4.0f, btnCy + 4.0f),
            1.8f,
            Theme::TEXT_ON_ACCENT);
    } else {
        DrawPlayTriangleMini(ui, iconX, btnCy, Theme::TEXT_ON_ACCENT, roundStroke_);
    }

    const std::wstring_view ctaLabel = running
        ? std::wstring_view(L"Dừng đo")
        : (snap_.hasCompletedOnce ? std::wstring_view(L"Kiểm tra lại") : std::wstring_view(L"Bắt đầu đo"));
    draw::DrawTextClipped(
        ui,
        ctaLabel,
        fontLabelSemi_ ? fontLabelSemi_ : ui.fontSmall,
        D2D1::RectF(iconX + 10.0f, m.btnPrimaryCtaRect.top, m.btnPrimaryCtaRect.right - 10.0f, m.btnPrimaryCtaRect.bottom),
        Theme::TEXT_ON_ACCENT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void SpeedTestSubView::RenderTachometerCard(const UiResources& ui, const LayoutMetrics& m) const noexcept {
    // Card surface (#FFFFFF + 1px BORDER_DEFAULT, r = 14px)
    draw::FillRoundRect(ui, m.leftCardRect, Theme::RADIUS_CARD, Theme::BG_CARD);
    draw::DrawRoundRect(ui, m.leftCardRect, Theme::RADIUS_CARD, Theme::BORDER_DEFAULT, 1.0f);

    // Top row inside Left Card: "VOLT Hyper-Tachometer" + live phase badge
    const float ix = m.leftCardRect.left + 16.0f;
    const float ir = m.leftCardRect.right - 16.0f;
    const float iy = m.leftCardRect.top + 12.0f;

    std::wstring_view badgeLbl = L"Sẵn sàng";
    D2D1_COLOR_F badgeBg = Theme::TURBO_READY_PILL_BG;
    D2D1_COLOR_F badgeBd = Theme::BORDER_DEFAULT;
    D2D1_COLOR_F badgeFg = Theme::TURBO_READY_PILL_TEXT;
    switch (snap_.phase) {
        case SpeedTestPhase::MetaPing:
        case SpeedTestPhase::Download:
        case SpeedTestPhase::Upload:
            badgeLbl = L"Đang đo...";
            badgeBg = Theme::HEADER_PILL_BG;
            badgeBd = Theme::HEADER_PILL_BORDER;
            badgeFg = Theme::HEADER_PILL_TEXT;
            break;
        case SpeedTestPhase::Completed:
            badgeLbl = L"Hoàn tất";
            badgeBg = Theme::STATUS_OK_BG;
            badgeBd = Theme::BTN_OK_BORDER;
            badgeFg = Theme::STATUS_OK;
            break;
        case SpeedTestPhase::Cancelled:
            badgeLbl = L"Đã dừng";
            badgeBg = Theme::STATUS_WARN_BG;
            badgeBd = Theme::VSS_BADGE_BORDER;
            badgeFg = Theme::STATUS_WARN;
            break;
        case SpeedTestPhase::Failed:
            badgeLbl = L"Lỗi mạng";
            badgeBg = Theme::STATUS_ERROR_BG;
            badgeBd = Theme::DANGER_SOFT_BORDER;
            badgeFg = Theme::STATUS_ERROR;
            break;
        case SpeedTestPhase::Idle:
        default:
            break;
    }

    constexpr float kBadgeW = 78.0f;
    constexpr float kBadgeH = 22.0f;
    const D2D1_RECT_F badgeR = D2D1::RectF(ir - kBadgeW, iy + 2.0f, ir, iy + 2.0f + kBadgeH);
    draw::DrawPastelBadge(ui, badgeR, badgeLbl, badgeBg, badgeBd, badgeFg, 11.0f);

    draw::DrawTextClipped(
        ui,
        L"Sora Hyper-Tachometer",
        fontCard14Semi_ ? fontCard14Semi_ : ui.fontCardTitle,
        D2D1::RectF(ix, iy, badgeR.left - 8.0f, iy + 26.0f),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Centerpiece Supercar Cockpit Dial
    RenderDial(ui, m);

    // Mandatory Live Progress Bar directly below dial
    RenderProgressBar(ui, m);
}

void SpeedTestSubView::RenderDial(const UiResources& ui, const LayoutMetrics& m) const noexcept {
    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }

    D2D1_MATRIX_3X2_F savedTransform{};
    ui.rt->GetTransform(&savedTransform);

    const D2D1_MATRIX_3X2_F dialTransform =
        D2D1::Matrix3x2F::Scale(m.dialScale, m.dialScale) *
        D2D1::Matrix3x2F::Translation(m.dialCenter.x, m.dialCenter.y);
    ui.rt->SetTransform(dialTransform * savedTransform);

    // 1. Subtle elevation halo + Outer CNC Brushed Aluminum Bezel (r = 118px)
    draw::FillCircle(ui, 0.0f, 3.0f, kBezelRadius + 3.0f, Theme::TURBO_ELEV_SHADOW_1);
    if (brBezel_) {
        brBezel_->SetStartPoint(D2D1::Point2F(-kBezelRadius * 0.7f, -kBezelRadius * 0.7f));
        brBezel_->SetEndPoint(D2D1::Point2F(kBezelRadius * 0.7f, kBezelRadius * 0.7f));
        brBezel_->SetOpacity(op);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), kBezelRadius, kBezelRadius), brBezel_);
    } else {
        draw::FillCircle(ui, 0.0f, 0.0f, kBezelRadius, Theme::ST32_BEZEL_S1);
    }
    draw::DrawCircle(ui, 0.0f, 0.0f, kBezelRadius - 0.5f, Theme::BORDER_DEFAULT, 1.0f);

    // 2. Deep Obsidian-Carbon Cockpit Disk (r = 112px)
    if (brDialDisk_) {
        brDialDisk_->SetOpacity(op);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), kDialRadius, kDialRadius), brDialDisk_);
    } else {
        draw::FillCircle(ui, 0.0f, 0.0f, kDialRadius, Theme::ST32_DIAL_BG_EDGE);
    }
    draw::DrawCircle(ui, 0.0f, 0.0f, kDialRadius - 0.5f, Theme::ST32_DIAL_TRACK, 1.0f);

    // 3. Pre-baked 65 Precision Speed Ticks
    if (minorTicksGeo_) {
        ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::ST32_DIAL_TICK_MINOR));
        ui.rt->DrawGeometry(minorTicksGeo_, ui.brush, 1.05f, flatStroke_);
    }
    if (majorTicksGeo_) {
        ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::ST32_DIAL_TICK_MAJOR));
        ui.rt->DrawGeometry(majorTicksGeo_, ui.brush, 1.75f, flatStroke_);
    }

    // 4. Dynamic Plasma Speed Arc (r = 88px, 7.5px round cap)
    if (arcTrackGeo_) {
        ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::ST32_DIAL_TRACK));
        ui.rt->DrawGeometry(arcTrackGeo_, ui.brush, kArcStrokeW, roundStroke_);
    }

    const float clampedNorm = (std::clamp)(needleNorm_, 0.0f, 1.0f);
    if (clampedNorm > 0.002f) {
        const size_t litCount = (std::min)(
            kArcSegments,
            static_cast<size_t>(std::floor(clampedNorm * static_cast<float>(kArcSegments))));
        for (size_t i = 0; i < litCount; ++i) {
            if (!arcSegGeos_[i]) {
                continue;
            }
            const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(kArcSegments);
            const D2D1_COLOR_F segCol = SamplePlasmaArcColor(t);
            ui.brush->SetColor(draw::ApplyContentAlpha(ui, segCol));
            ui.rt->DrawGeometry(arcSegGeos_[i], ui.brush, kArcStrokeW, roundStroke_);
        }

        // Leading glowing tip dot at exact live needle angle
        const float tipDeg = kDialStartDeg + kDialSweepDeg * clampedNorm;
        const D2D1_POINT_2F tipPt = PolarPoint(kArcRadius, tipDeg);
        const D2D1_COLOR_F tipCol = SamplePlasmaArcColor(clampedNorm);
        draw::FillCircle(ui, tipPt.x, tipPt.y, 6.2f, Theme::WithAlpha(tipCol, 0.34f));
        draw::FillCircle(ui, tipPt.x, tipPt.y, 3.2f, Theme::ST32_NEEDLE_CORE);
    }

    // 5. 9 Piecewise-Logarithmic Numeric Scale Labels (0..1000)
    IDWriteTextFormat* scaleFmt = fontDialScale_ ? fontDialScale_ : ui.fontBadge;
    constexpr size_t kIntervals = kScaleStopCount - 1u;
    for (size_t i = 0; i < kScaleStopCount; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(kIntervals);
        const float deg = kDialStartDeg + kDialSweepDeg * u;
        const float rLab = (i == 0u || i == kIntervals) ? (kLabelRadius + 2.0f) : kLabelRadius;
        const D2D1_POINT_2F p = PolarPoint(rLab, deg);
        const D2D1_RECT_F lr = D2D1::RectF(p.x - 16.0f, p.y - 7.5f, p.x + 16.0f, p.y + 7.5f);
        const bool passed = (clampedNorm + 0.004f >= u) && (clampedNorm > 0.002f);
        draw::DrawTextClipped(
            ui,
            kScaleLabels[i],
            scaleFmt,
            lr,
            passed ? Theme::ST32_NEEDLE_CORE : Theme::ST32_DIAL_LABEL,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // 6. Digital Readout inside Bottom 120-deg Cockpit Opening
    {
        const std::wstring speedStr = FormatTwoDecimals(displayedMbps_);
        draw::DrawTextClipped(
            ui,
            speedStr,
            fontDialHero_ ? fontDialHero_ : ui.fontHeroNum,
            D2D1::RectF(-56.0f, 39.0f, 56.0f, 71.0f),
            Theme::ST32_NEEDLE_CORE,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        draw::DrawTextClipped(
            ui,
            L"Mbps",
            fontDialUnit_ ? fontDialUnit_ : ui.fontBadge,
            D2D1::RectF(-40.0f, 69.0f, 40.0f, 84.0f),
            Theme::ST32_NEEDLE_GLOW,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        std::wstring_view phaseCaption = L"Sẵn sàng";
        switch (snap_.phase) {
            case SpeedTestPhase::MetaPing:  phaseCaption = L"DNS & Ping"; break;
            case SpeedTestPhase::Download:  phaseCaption = L"Tải xuống"; break;
            case SpeedTestPhase::Upload:    phaseCaption = L"Tải lên"; break;
            case SpeedTestPhase::Completed: phaseCaption = L"Tải xuống"; break;
            case SpeedTestPhase::Cancelled: phaseCaption = L"Đã dừng"; break;
            case SpeedTestPhase::Failed:    phaseCaption = L"Lỗi kết nối"; break;
            case SpeedTestPhase::Idle:
            default:                        phaseCaption = L"Sẵn sàng"; break;
        }
        draw::DrawTextClipped(
            ui,
            phaseCaption,
            fontMicroCaps_ ? fontMicroCaps_ : ui.fontBadge,
            D2D1::RectF(-54.0f, 84.0f, 54.0f, 100.0f),
            Theme::ST32_DIAL_LABEL,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // 7. 60 FPS Spring-Damper Supercar Needle + Machined Hub Cap
    {
        const float needleDeg = kDialStartDeg + kDialSweepDeg * clampedNorm;
        const D2D1_MATRIX_3X2_F needleTransform =
            D2D1::Matrix3x2F::Rotation(needleDeg) * dialTransform;
        ui.rt->SetTransform(needleTransform * savedTransform);

        if (needleGlowGeo_) {
            ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::WithAlpha(Theme::ST32_NEEDLE_GLOW, 0.42f)));
            ui.rt->FillGeometry(needleGlowGeo_, ui.brush);
        }
        if (needleCoreGeo_) {
            ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::ST32_NEEDLE_CORE));
            ui.rt->FillGeometry(needleCoreGeo_, ui.brush);
        }

        // Machined Center Hub Cap (drawn in dial space)
        ui.rt->SetTransform(dialTransform * savedTransform);
        draw::FillCircle(ui, 0.0f, 0.0f, 11.0f, Theme::ST32_BEZEL_S1);
        draw::FillCircle(ui, 0.0f, 0.0f, 8.0f, Theme::ST32_DIAL_BG_EDGE);
        draw::DrawCircle(ui, 0.0f, 0.0f, 8.0f, Theme::ST32_NEEDLE_GLOW, 1.2f);
        draw::FillCircle(ui, 0.0f, 0.0f, 3.2f, Theme::ST32_NEEDLE_GLOW);
    }

    ui.rt->SetTransform(savedTransform);
}

void SpeedTestSubView::RenderProgressBar(const UiResources& ui, const LayoutMetrics& m) const noexcept {
    // Subtle hairline separator above progress zone
    draw::DrawLine(
        ui,
        m.leftCardRect.left + 16.0f,
        m.progressZoneRect.top - 4.0f,
        m.leftCardRect.right - 16.0f,
        m.progressZoneRect.top - 4.0f,
        Theme::DIVIDER_SOFT,
        1.0f);

    // Phase label (left) + percentage (right)
    std::wstring statusLbl;
    D2D1_COLOR_F statusCol = Theme::TEXT_SECONDARY;
    switch (snap_.phase) {
        case SpeedTestPhase::MetaPing:
            statusLbl = L"Đang đo DNS & Ping...";
            statusCol = Theme::ACCENT_TEXT;
            break;
        case SpeedTestPhase::Download:
            statusLbl = L"Đang đo Tải xuống...";
            statusCol = Theme::ACCENT_TEXT;
            break;
        case SpeedTestPhase::Upload:
            statusLbl = L"Đang đo Tải lên...";
            statusCol = Theme::ACCENT_TEXT;
            break;
        case SpeedTestPhase::Completed:
            statusLbl = L"Hoàn tất kiểm tra";
            statusCol = Theme::STATUS_OK;
            break;
        case SpeedTestPhase::Cancelled:
            statusLbl = L"Đã dừng đo tốc độ";
            statusCol = Theme::STATUS_WARN;
            break;
        case SpeedTestPhase::Failed:
            statusLbl = snap_.errorDetail.empty() ? L"Không thể kết nối máy chủ đo" : snap_.errorDetail;
            statusCol = Theme::STATUS_ERROR;
            break;
        case SpeedTestPhase::Idle:
        default:
            statusLbl = snap_.statusText.empty() ? L"Sẵn sàng kiểm tra tốc độ mạng" : snap_.statusText;
            statusCol = Theme::TEXT_SECONDARY;
            break;
    }

    const float pct = (std::clamp)(displayedProgress_, 0.0f, 1.0f);
    const int pctInt = static_cast<int>(std::lround(pct * 100.0f));
    const std::wstring pctStr = std::to_wstring(pctInt) + L"%";

    const D2D1_RECT_F lblRow = D2D1::RectF(
        m.progressZoneRect.left,
        m.progressZoneRect.top + 4.0f,
        m.progressZoneRect.right,
        m.progressZoneRect.top + 24.0f);

    draw::DrawTextClipped(
        ui,
        statusLbl,
        fontLabelSemi_ ? fontLabelSemi_ : ui.fontSmall,
        D2D1::RectF(lblRow.left, lblRow.top, lblRow.right - 46.0f, lblRow.bottom),
        statusCol,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    draw::DrawTextClipped(
        ui,
        pctStr,
        fontLabelSemi_ ? fontLabelSemi_ : ui.fontSmall,
        D2D1::RectF(lblRow.right - 44.0f, lblRow.top, lblRow.right, lblRow.bottom),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_TRAILING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Horizontal rounded track (h = 8px, r = 4px)
    const D2D1_RECT_F& tr = m.progressTrackRect;
    const float radius = (tr.bottom - tr.top) * 0.5f;
    draw::FillRoundRect(ui, tr, radius, Theme::ST32_PROG_TRACK);

    const float trackW = tr.right - tr.left;
    const float fillW = trackW * pct;
    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (fillW >= 2.0f && op > 0.001f) {
        const D2D1_RECT_F fillR = D2D1::RectF(tr.left, tr.top, tr.left + fillW, tr.bottom);
        const float fillRad = (std::min)(radius, fillW * 0.5f);

        if (brProgressFill_) {
            brProgressFill_->SetStartPoint(D2D1::Point2F(tr.left, tr.top));
            brProgressFill_->SetEndPoint(D2D1::Point2F(tr.right, tr.top));
            brProgressFill_->SetOpacity(op);
            ui.rt->FillRoundedRectangle(D2D1::RoundedRect(fillR, fillRad, fillRad), brProgressFill_);
        } else {
            draw::FillRoundRect(ui, fillR, fillRad, Theme::ST32_ARC_S0);
        }

        // Live shimmer sweep ONLY while test is actively running!
        if (IsRunning() && brProgressShimmer_ && fillW > 14.0f) {
            constexpr float kShimmerW = 68.0f;
            const float travel = fillW + kShimmerW;
            const float sx = fillR.left - kShimmerW + shimmerPhase_ * travel;
            const D2D1_RECT_F shimmerR = D2D1::RectF(sx, fillR.top, sx + kShimmerW, fillR.bottom);

            ui.rt->PushAxisAlignedClip(fillR, D2D1_ANTIALIAS_MODE_ALIASED);
            brProgressShimmer_->SetStartPoint(D2D1::Point2F(shimmerR.left, shimmerR.top));
            brProgressShimmer_->SetEndPoint(D2D1::Point2F(shimmerR.right, shimmerR.top));
            brProgressShimmer_->SetOpacity(op);
            ui.rt->FillRectangle(shimmerR, brProgressShimmer_);
            ui.rt->PopAxisAlignedClip();
        }
    }
}

void SpeedTestSubView::RenderMetricsAndRatingsCard(const UiResources& ui, const LayoutMetrics& m) const noexcept {
    // Card surface (#FFFFFF + 1px BORDER_DEFAULT, r = 14px)
    draw::FillRoundRect(ui, m.rightCardRect, Theme::RADIUS_CARD, Theme::BG_CARD);
    draw::DrawRoundRect(ui, m.rightCardRect, Theme::RADIUS_CARD, Theme::BORDER_DEFAULT, 1.0f);

    const float ix = m.rightCardRect.left + 16.0f;
    const float ir = m.rightCardRect.right - 16.0f;
    const float iy = m.rightCardRect.top + 14.0f;

    // Right Card Header
    draw::DrawTextClipped(
        ui,
        L"Phân tích Hiệu năng & Chấm điểm",
        fontCard14Semi_ ? fontCard14Semi_ : ui.fontCardTitle,
        D2D1::RectF(ix, iy, ir - 110.0f, iy + 26.0f),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Optional right pill summary
    const bool hasAnyStars = (snap_.ratings.gaming > 0 || snap_.ratings.browsing > 0 ||
                              snap_.ratings.video4k > 0 || snap_.ratings.calls > 0);
    if (hasAnyStars) {
        const double avg = static_cast<double>(
            snap_.ratings.gaming + snap_.ratings.browsing +
            snap_.ratings.video4k + snap_.ratings.calls) / 4.0;
        const std::wstring avgText = L"Điểm TB: " + FormatOneDecimal(avg) + L" / 5";
        const D2D1_RECT_F avgR = D2D1::RectF(ir - 108.0f, iy + 2.0f, ir, iy + 24.0f);
        draw::DrawPastelBadge(
            ui, avgR, avgText,
            Theme::HEADER_PILL_BG, Theme::HEADER_PILL_BORDER, Theme::HEADER_PILL_TEXT, 11.0f);
    } else {
        const D2D1_RECT_F idleR = D2D1::RectF(ir - 98.0f, iy + 2.0f, ir, iy + 24.0f);
        draw::DrawPastelBadge(
            ui, idleR, L"Chưa có dữ liệu",
            Theme::TURBO_PILL_NEUTRAL_BG, Theme::BORDER_DEFAULT, Theme::TURBO_PILL_NEUTRAL_TEXT, 11.0f);
    }

    // 1. 2x2 Big Metric Cards
    struct MetricSpec {
        const wchar_t* title;
        std::wstring value;
        std::wstring unit;
        std::wstring sub;
        D2D1_COLOR_F accent;
        bool activePhase;
    };

    const bool hasDl = (snap_.downloadMbps > 0.001) || (snap_.phase == SpeedTestPhase::Download && snap_.liveMbps > 0.001);
    const double shownDl = (snap_.phase == SpeedTestPhase::Download && snap_.liveMbps > 0.001)
        ? snap_.liveMbps : snap_.downloadMbps;

    const bool hasUl = (snap_.uploadMbps > 0.001) || (snap_.phase == SpeedTestPhase::Upload && snap_.liveMbps > 0.001);
    const double shownUl = (snap_.phase == SpeedTestPhase::Upload && snap_.liveMbps > 0.001)
        ? snap_.liveMbps : snap_.uploadMbps;

    const bool hasPing = (snap_.pingMs >= 0.0);
    const bool hasJitter = (snap_.jitterMs >= 0.0);
    const bool hasDns = (snap_.dnsMs >= 0.0);

    std::wstring pingVal = L"—";
    std::wstring pingUnit;
    if (hasPing) {
        pingVal = FormatRoundedInt(snap_.pingMs) + L" ms";
        if (hasJitter) {
            pingUnit = L"• ±" + FormatOneDecimal(snap_.jitterMs) + L" ms";
        }
    }

    const std::array<MetricSpec, 4> metrics = {{
        {
            L"Tải xuống",
            hasDl ? FormatTwoDecimals(shownDl) : L"—",
            hasDl ? L"Mbps" : L"",
            (snap_.phase == SpeedTestPhase::Download) ? L"Đang đo đa luồng..." : L"Băng thông nhận dữ liệu",
            Theme::ST32_METRIC_DL,
            snap_.phase == SpeedTestPhase::Download
        },
        {
            L"Tải lên",
            hasUl ? FormatTwoDecimals(shownUl) : L"—",
            hasUl ? L"Mbps" : L"",
            (snap_.phase == SpeedTestPhase::Upload) ? L"Đang gửi gói 256 KB..." : L"Băng thông truyền tải",
            Theme::ST32_METRIC_UL,
            snap_.phase == SpeedTestPhase::Upload
        },
        {
            L"Ping / Jitter",
            pingVal,
            pingUnit,
            (snap_.phase == SpeedTestPhase::MetaPing) ? L"Đang đo độ trễ..." : L"Độ trễ & độ dao động",
            Theme::ST32_METRIC_PING,
            snap_.phase == SpeedTestPhase::MetaPing
        },
        {
            L"Phản hồi DNS",
            hasDns ? (FormatOneDecimal(snap_.dnsMs) + L" ms") : L"—",
            L"",
            (snap_.phase == SpeedTestPhase::MetaPing) ? L"Đang kiểm tra DNS..." : L"Tốc độ phân giải tên miền",
            Theme::ST32_METRIC_DNS,
            snap_.phase == SpeedTestPhase::MetaPing
        }
    }};

    IDWriteTextFormat* valFmt = fontMetricVal_ ? fontMetricVal_ : ui.fontMetric;
    IDWriteTextFormat* unitFmt = fontMetricUnit_ ? fontMetricUnit_ : ui.fontSmall;
    IDWriteTextFormat* lblFmt = fontLabelSemi_ ? fontLabelSemi_ : ui.fontSmall;

    for (size_t i = 0; i < 4u; ++i) {
        const D2D1_RECT_F& cr = m.metricCardRects[i];
        const MetricSpec& ms = metrics[i];

        draw::FillRoundRect(ui, cr, 12.0f, Theme::ST32_METRIC_BG);
        draw::DrawRoundRect(
            ui, cr, 12.0f,
            ms.activePhase ? Theme::BORDER_ACTIVE : Theme::ST32_METRIC_BORDER,
            ms.activePhase ? 1.3f : 1.0f);

        // Crisp 3.0px colored left accent bar
        draw::FillRoundRect(
            ui,
            D2D1::RectF(cr.left + 1.5f, cr.top + 11.0f, cr.left + 4.5f, cr.bottom - 11.0f),
            1.5f,
            ms.accent);

        const float tx = cr.left + 14.0f;
        const float tr = cr.right - 12.0f;
        const float cardH = cr.bottom - cr.top;

        // Top row: label + mini icon
        const D2D1_RECT_F iconR = D2D1::RectF(tr - 18.0f, cr.top + 10.0f, tr, cr.top + 28.0f);
        if (i == 0u) {
            DrawDownloadArrowIcon(ui, iconR, ms.accent, roundStroke_);
        } else if (i == 1u) {
            DrawUploadArrowIcon(ui, iconR, ms.accent, roundStroke_);
        } else if (i == 2u) {
            DrawPingPulseIcon(ui, iconR, ms.accent, roundStroke_);
        } else {
            DrawDnsServerIcon(ui, iconR, ms.accent);
        }

        draw::DrawTextClipped(
            ui, ms.title, lblFmt,
            D2D1::RectF(tx, cr.top + 9.0f, iconR.left - 6.0f, cr.top + 27.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Middle row: Big metric value + inline unit
        const float valTop = cr.top + (cardH >= 80.0f ? 29.0f : 25.0f);
        const float valBot = valTop + 28.0f;
        if (ms.unit.empty()) {
            draw::DrawTextClipped(
                ui, ms.value, valFmt,
                D2D1::RectF(tx, valTop, tr, valBot),
                (ms.value == L"—") ? Theme::TEXT_MUTED : Theme::HEADER_TITLE_DEEP,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            // Render combined crisp value + unit without per-frame layout allocation
            const float valAreaW = (tr - tx);
            const float splitW = (std::min)(valAreaW * 0.64f, EstimateMetricValueWidth(ms.value));
            draw::DrawTextClipped(
                ui, ms.value, valFmt,
                D2D1::RectF(tx, valTop, tx + splitW, valBot),
                Theme::HEADER_TITLE_DEEP,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            draw::DrawTextClipped(
                ui, ms.unit, unitFmt,
                D2D1::RectF(tx + splitW + 2.0f, valTop + 4.0f, tr, valBot),
                (i == 2u) ? Theme::TEXT_SECONDARY : ms.accent,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        // Bottom caption (when vertical space allows cleanly)
        if (cardH >= 72.0f) {
            draw::DrawTextClipped(
                ui, ms.sub, fontMicroCaps_ ? fontMicroCaps_ : ui.fontBadge,
                D2D1::RectF(tx, cr.bottom - 20.0f, tr, cr.bottom - 6.0f),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }

    // 2. Section Heading: "Đánh giá trải nghiệm thực tế"
    draw::DrawTextClipped(
        ui,
        L"Đánh giá trải nghiệm thực tế",
        fontCard14Semi_ ? fontCard14Semi_ : ui.fontCardTitle,
        m.ratingHeadingRect,
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // 3. 2x2 Star Rating Cards (Chơi game | Duyệt web | Xem video 4K | Gọi video)
    struct RatingSpec {
        const wchar_t* title;
        int stars;
    };
    const std::array<RatingSpec, 4> ratings = {{
        {L"Chơi game",    (std::clamp)(snap_.ratings.gaming,   0, 5)},
        {L"Duyệt web",    (std::clamp)(snap_.ratings.browsing, 0, 5)},
        {L"Xem video 4K", (std::clamp)(snap_.ratings.video4k,  0, 5)},
        {L"Gọi video",    (std::clamp)(snap_.ratings.calls,    0, 5)}
    }};

    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    D2D1_MATRIX_3X2_F savedTransform{};
    ui.rt->GetTransform(&savedTransform);

    for (size_t i = 0; i < 4u; ++i) {
        const D2D1_RECT_F& sr = m.ratingCardRects[i];
        const RatingSpec& rs = ratings[i];

        draw::FillRoundRect(ui, sr, 12.0f, Theme::ST32_METRIC_BG);
        draw::DrawRoundRect(ui, sr, 12.0f, Theme::ST32_METRIC_BORDER, 1.0f);

        const float padX = 12.0f;
        const float boxS = ((sr.bottom - sr.top) >= 72.0f) ? 28.0f : 24.0f;
        const float topY = sr.top + ((sr.bottom - sr.top) >= 72.0f ? 11.0f : 8.0f);
        const D2D1_RECT_F iconBox = D2D1::RectF(sr.left + padX, topY, sr.left + padX + boxS, topY + boxS);
        draw::DrawIconBox(ui, iconBox, 8.0f);

        const D2D1_RECT_F glyphR = D2D1::RectF(iconBox.left + 4.0f, iconBox.top + 4.0f, iconBox.right - 4.0f, iconBox.bottom - 4.0f);
        if (i == 0u) {
            DrawGamepadIcon(ui, glyphR, Theme::ICON_STROKE, roundStroke_);
        } else if (i == 1u) {
            DrawGlobeIcon(ui, glyphR, Theme::ICON_STROKE, roundStroke_);
        } else if (i == 2u) {
            DrawPlayScreenIcon(ui, glyphR, Theme::ICON_STROKE, roundStroke_);
        } else {
            DrawVideoCamIcon(ui, glyphR, Theme::ICON_STROKE, roundStroke_);
        }

        // Rating badge on top-right
        D2D1_COLOR_F rBg{};
        D2D1_COLOR_F rFg{};
        RatingBadgeColors(rs.stars, rBg, rFg);
        constexpr float kRPillW = 68.0f;
        constexpr float kRPillH = 20.0f;
        const D2D1_RECT_F pillR = D2D1::RectF(
            sr.right - padX - kRPillW,
            topY + (boxS - kRPillH) * 0.5f,
            sr.right - padX,
            topY + (boxS + kRPillH) * 0.5f);
        draw::DrawPastelBadge(ui, pillR, RatingLabelForStars(rs.stars), rBg, rFg, 10.0f);

        // Task title beside icon
        draw::DrawTextClipped(
            ui,
            rs.title,
            lblFmt,
            D2D1::RectF(iconBox.right + 9.0f, topY, pillR.left - 6.0f, topY + boxS),
            Theme::HEADER_TITLE_DEEP,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Bottom row: 5 pre-baked vector stars + "X/5" score
        const float starCy = sr.bottom - ((sr.bottom - sr.top) >= 72.0f ? 20.0f : 16.0f);
        const float starStartX = sr.left + padX + 8.0f;
        constexpr float kStarStepX = 18.0f;

        if (starGeo_ && op > 0.001f) {
            for (int s = 0; s < 5; ++s) {
                const bool filled = (s < rs.stars);
                const float sx = starStartX + static_cast<float>(s) * kStarStepX;
                ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(sx, starCy) * savedTransform);
                ui.brush->SetColor(draw::ApplyContentAlpha(
                    ui, filled ? Theme::ST32_STAR_FILLED : Theme::ST32_STAR_EMPTY));
                ui.rt->FillGeometry(starGeo_, ui.brush);
            }
            ui.rt->SetTransform(savedTransform);
        }

        const std::wstring scoreText = (rs.stars > 0)
            ? (std::to_wstring(rs.stars) + L"/5")
            : L"—";
        draw::DrawTextClipped(
            ui,
            scoreText,
            fontMicroCaps_ ? fontMicroCaps_ : ui.fontBadge,
            D2D1::RectF(starStartX + kStarStepX * 5.0f + 4.0f, starCy - 9.0f, sr.right - padX, starCy + 9.0f),
            (rs.stars > 0) ? Theme::TEXT_SECONDARY : Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_TRAILING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

void SpeedTestSubView::RenderNetworkStrip(const UiResources& ui, const LayoutMetrics& m) const noexcept {
    draw::FillRoundRect(ui, m.stripRect, Theme::RADIUS_CARD, Theme::BG_CARD);
    draw::DrawRoundRect(ui, m.stripRect, Theme::RADIUS_CARD, Theme::BORDER_DEFAULT, 1.0f);

    struct StripCell {
        const wchar_t* label;
        std::wstring value;
        D2D1_COLOR_F dotCol;
    };

    const std::array<StripCell, 4> cells = {{
        {L"ĐỊA CHỈ IP",          snap_.publicIp.empty()   ? L"—" : snap_.publicIp,   Theme::ST32_METRIC_DL},
        {L"NHÀ CUNG CẤP (ISP)",  snap_.isp.empty()        ? L"—" : snap_.isp,        Theme::ST32_METRIC_UL},
        {L"VỊ TRÍ",              snap_.location.empty()   ? L"—" : snap_.location,   Theme::ST32_METRIC_PING},
        {L"MÁY CHỦ ĐO",          snap_.serverName.empty() ? L"—" : snap_.serverName, Theme::ST32_METRIC_DNS}
    }};

    IDWriteTextFormat* capFmt = fontMicroCaps_ ? fontMicroCaps_ : ui.fontBadge;
    IDWriteTextFormat* valFmt = fontTelemetryVal_ ? fontTelemetryVal_ : ui.fontCardTitle;

    for (size_t i = 0; i < 4u; ++i) {
        const D2D1_RECT_F& cr = m.stripCellRects[i];
        if (i > 0u) {
            draw::DrawLine(
                ui, cr.left, cr.top + 14.0f, cr.left, cr.bottom - 14.0f,
                Theme::DIVIDER_SOFT, 1.0f);
        }

        const float padX = 16.0f;
        const float lblTop = cr.top + 14.0f;
        const float lblBot = lblTop + 16.0f;

        draw::FillCircle(ui, cr.left + padX + 3.0f, (lblTop + lblBot) * 0.5f, 3.0f, cells[i].dotCol);
        draw::DrawTextClipped(
            ui,
            cells[i].label,
            capFmt,
            D2D1::RectF(cr.left + padX + 11.0f, lblTop, cr.right - padX, lblBot),
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        draw::DrawTextClipped(
            ui,
            cells[i].value,
            valFmt,
            D2D1::RectF(cr.left + padX, lblBot + 4.0f, cr.right - padX, cr.bottom - 12.0f),
            (cells[i].value == L"—") ? Theme::TEXT_MUTED : Theme::HEADER_TITLE_DEEP,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

bool SpeedTestSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    const HitKind prev = hover_;
    if (draw::PointInRect(x, y, bounds)) {
        const LayoutMetrics m = ComputeLayout(bounds);
        hover_ = HitTest(x, y, m);
    } else {
        hover_ = HitKind::None;
    }
    return hover_ != prev;
}

bool SpeedTestSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    pressed_ = HitKind::None;
    if (!draw::PointInRect(x, y, bounds)) {
        return false;
    }
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitKind h = HitTest(x, y, m);
    if (h != HitKind::None) {
        pressed_ = h;
        hover_ = h;
        return true;
    }
    return false;
}

bool SpeedTestSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    const HitKind wasPressed = pressed_;
    pressed_ = HitKind::None;
    if (wasPressed == HitKind::None) {
        return false;
    }
    if (!draw::PointInRect(x, y, bounds)) {
        return true;
    }
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitKind nowHit = HitTest(x, y, m);
    if (nowHit != wasPressed) {
        return true;
    }

    if (wasPressed == HitKind::BtnOpenDns) {
        if (callbacks_.onOpenDnsTab) {
            callbacks_.onOpenDnsTab();
        }
    } else if (wasPressed == HitKind::BtnPrimaryCta) {
        if (IsRunning()) {
            if (callbacks_.onCancelTest) {
                callbacks_.onCancelTest();
            }
        } else {
            if (callbacks_.onStartTest) {
                callbacks_.onStartTest();
            }
        }
    }
    return true;
}

void SpeedTestSubView::OnDeactivate() {
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
}

void SpeedTestSubView::OnDiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
}

bool SpeedTestSubView::WantsHandCursor() const noexcept {
    return hover_ == HitKind::BtnOpenDns || hover_ == HitKind::BtnPrimaryCta;
}

bool SpeedTestSubView::UpdateAnimation(float dtSeconds) {
    const float dt = (std::clamp)(dtSeconds, 0.001f, 0.033f);
    bool active = false;

    // 1. 60 FPS Spring-Damper Supercar Needle physics
    if (std::fabs(needleNorm_ - targetNeedleNorm_) >= kNeedlePosEps ||
        std::fabs(needleVel_) >= kNeedleVelEps) {
        const float accel = kNeedleStiffness * (targetNeedleNorm_ - needleNorm_) - kNeedleDamping * needleVel_;
        needleVel_ += accel * dt;
        needleNorm_ += needleVel_ * dt;
        if (needleNorm_ < 0.0f) {
            needleNorm_ = 0.0f;
            if (needleVel_ < 0.0f) {
                needleVel_ = 0.0f;
            }
        } else if (needleNorm_ > 1.0f) {
            needleNorm_ = 1.0f;
            if (needleVel_ > 0.0f) {
                needleVel_ = 0.0f;
            }
        }
        if (std::fabs(needleNorm_ - targetNeedleNorm_) < kNeedlePosEps &&
            std::fabs(needleVel_) < kNeedleVelEps) {
            needleNorm_ = targetNeedleNorm_;
            needleVel_ = 0.0f;
        }
        active = true;
    }

    // 2. Smooth readout Mbps interpolation
    const double mbpsDiff = targetMbps_ - displayedMbps_;
    if (std::fabs(mbpsDiff) >= 0.05) {
        const double alpha = 1.0 - std::exp(-12.0 * static_cast<double>(dt));
        displayedMbps_ += mbpsDiff * alpha;
        if (std::fabs(targetMbps_ - displayedMbps_) < 0.05) {
            displayedMbps_ = targetMbps_;
        }
        active = true;
    } else if (displayedMbps_ != targetMbps_) {
        displayedMbps_ = targetMbps_;
        active = true;
    }

    // 3. Smooth progress bar interpolation
    const float progDiff = targetProgress_ - displayedProgress_;
    if (std::fabs(progDiff) >= 0.001f) {
        const float alpha = 1.0f - std::exp(-10.0f * dt);
        displayedProgress_ += progDiff * alpha;
        if (std::fabs(targetProgress_ - displayedProgress_) < 0.001f) {
            displayedProgress_ = targetProgress_;
        }
        active = true;
    } else if (displayedProgress_ != targetProgress_) {
        displayedProgress_ = targetProgress_;
        active = true;
    }

    // 4. Live progress shimmer sweep ONLY while actively running
    if (IsRunning()) {
        shimmerPhase_ += dt * 1.15f;
        if (shimmerPhase_ >= 1.0f) {
            shimmerPhase_ -= std::floor(shimmerPhase_);
        }
        active = true;
    } else {
        shimmerPhase_ = 0.0f;
    }

    return active;
}

bool SpeedTestSubView::NeedsAnimation() const noexcept {
    if (IsRunning()) {
        return true;
    }
    if (std::fabs(needleNorm_ - targetNeedleNorm_) >= kNeedlePosEps ||
        std::fabs(needleVel_) >= kNeedleVelEps) {
        return true;
    }
    if (std::fabs(displayedProgress_ - targetProgress_) >= 0.001f) {
        return true;
    }
    if (std::fabs(displayedMbps_ - targetMbps_) >= 0.05) {
        return true;
    }
    return false;
}

} // namespace volt
