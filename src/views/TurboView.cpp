#include "views/TurboView.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace volt {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

constexpr float kMarginX = 22.0f;
constexpr float kHeaderHeight = 48.0f;
constexpr float kBodyTopGap = 10.0f;
constexpr float kViewportBottomMargin = 104.0f; // >= 104px clearance above raised 8-tab Floating Bottom Dock
constexpr float kColGap = 14.0f;
constexpr float kLeftColMinW = 360.0f;
constexpr float kLeftColMaxW = 420.0f;
constexpr float kLeftColRatio = 0.3355f; // 408px at 1260px (innerW = 1216px)
constexpr float kCardRadius = 16.0f;
constexpr float kCardPad = 18.0f;
constexpr float kCardHeaderH = 46.0f; // Aligned single-row header across both columns

// Phase 31 Concentric Obsidian-Chrome Reactor Core (6 Layers — 100% cached D2D primitives)
constexpr float kHaloRadius = 136.0f;
constexpr float kAxisRingRadius = 128.0f;

constexpr float kChronoMajorInnerR = 114.5f;
constexpr float kChronoMinorInnerR = 118.0f;
constexpr float kChronoOuterR = 122.0f;

constexpr float kOuterOrbitRadius = 110.0f;
constexpr float kOuterOrbitSweepDeg = 38.0f;
constexpr std::array<float, 3> kOuterOrbitStartsDeg = {0.0f, 120.0f, 240.0f};

constexpr float kRamArcRadius = 101.0f;
constexpr float kRamGrooveRimRadius = 97.25f;
constexpr float kRamArcStroke = 7.5f;
constexpr float kRamArcStartDeg = 126.0f; // 72-deg bottom gap around 6 o'clock (54..126 deg)
constexpr float kRamArcSweepDeg = 288.0f;
constexpr int   kRamArcSamples = 72;

constexpr float kInnerOrbitRadius = 88.0f;
constexpr float kInnerOrbitSweepDeg = 50.0f;
constexpr std::array<float, 3> kInnerOrbitStartsDeg = {20.0f, 140.0f, 260.0f};

constexpr float kBezelRadius = 77.0f;
constexpr float kPlasmaRingRadius = 70.5f;
constexpr float kCoreRadius = 67.0f;
constexpr float kCoreHudSolidRadius = 56.0f;
constexpr float kCoreHudDashRadius = 48.0f;
constexpr float kCoreHitRadius = 71.0f;

constexpr std::wstring_view kDeepBoostBadgeText = L"12 mô-đun sâu";
constexpr float kResetBtnW = 74.0f;

// Right Column 2x6 Scrollable Module Grid
constexpr float kGridGapX = 10.0f;
constexpr float kGridGapY = 8.0f;
constexpr float kModCardRadius = 12.0f;
constexpr float kToggleW = 34.0f;
constexpr float kToggleH = 19.0f;
constexpr float kScrollbarLaneW = 10.0f;
constexpr float kScrollbarWidth = 4.5f;
constexpr float kScrollbarWidthHover = 6.0f;

constexpr std::array<std::wstring_view, 12> kModuleNums = {
    L"01", L"02", L"03", L"04", L"05", L"06",
    L"07", L"08", L"09", L"10", L"11", L"12"
};

constexpr std::array<std::wstring_view, 12> kModuleTitles = {
    L"Xả RAM đa tầng",
    L"Dừng dịch vụ nền thừa",
    L"Mở khóa CPU & Điện năng",
    L"Nhịp Timer & Quantum",
    L"Cách ly tiến trình & I/O",
    L"Tối ưu độ trễ mạng",
    L"Giảm tải GPU & Popup",
    L"Xả bộ đệm & Ổ đĩa",
    L"Tự động Overdrive Game",
    L"Chế độ Siêu nhẹ",
    L"Dọn tiến trình rác nền an toàn",
    L"Phân cấp ưu tiên động Game & Giả lập"
};

constexpr std::array<std::wstring_view, 12> kModuleDescs = {
    L"Xả Standby, Modified, Working Set & MemoryCombine (2 lượt)",
    L"Tạm ngưng tác vụ nền qua SCM, bảo vệ Loa & Mạng",
    L"Gói Hiệu năng tối đa, Core Parking 0% & EPP 0 (Không CPU ảo)",
    L"Ép nhịp Timer 0.5ms & Win32PrioritySeparation 0x26",
    L"Game ưu tiên cao; tiến trình nền ép EcoQoS & I/O thấp",
    L"Xả DNS, bỏ giới hạn băng thông & bảo vệ driver Wi-Fi an toàn",
    L"Tạm tắt trong suốt DWM & chặn thông báo Windows",
    L"Xả System File Cache & dọn nhanh %TEMP% không khóa",
    L"Tự kích hoạt khi mở BlueStacks, MSI, Roblox, Valorant...",
    L"Tạm ẩn explorer.exe [Ctrl + Shift + T], giữ bộ gõ & loa",
    L"Tắt tiến trình rác không cửa sổ (Widgets, Copilot, Updater...)",
    L"Tự đẩy Game/Giả lập mức High khi focus & hạ nền (0% CPU Idle)"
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

float EaseOutCubic(float t) noexcept {
    const float u = 1.0f - (std::clamp)(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

std::wstring FormatGbOneDecimal(uint64_t mb) {
    const uint64_t tenths = (mb * 10u + 512u) / 1024u;
    return std::to_wstring(tenths / 10u) + L"." + std::to_wstring(tenths % 10u);
}

std::wstring FormatTwoDecimals(double val) {
    if (!std::isfinite(val) || val < 0.0) {
        val = 0.0;
    }
    const long long hundredths = std::llround(val * 100.0);
    const long long whole = hundredths / 100;
    const long long frac = hundredths % 100;
    return std::to_wstring(whole) + L"." +
           ((frac < 10) ? L"0" : L"") + std::to_wstring(frac);
}

D2D1_POINT_2F CirclePt(float cx, float cy, float radius, float deg) noexcept {
    const float rad = deg * kDegToRad;
    return D2D1::Point2F(cx + radius * std::cos(rad), cy + radius * std::sin(rad));
}

D2D1_COLOR_F LerpColor3(const D2D1_COLOR_F& c0,
                        const D2D1_COLOR_F& c1,
                        const D2D1_COLOR_F& c2,
                        float t) noexcept {
    const float clamped = (std::clamp)(t, 0.0f, 1.0f);
    if (clamped <= 0.5f) {
        return Theme::LerpColor(c0, c1, clamped * 2.0f);
    }
    return Theme::LerpColor(c1, c2, (clamped - 0.5f) * 2.0f);
}

ID2D1LinearGradientBrush* CreateLinearBrush(ID2D1RenderTarget* rt,
                                            const D2D1_COLOR_F& c0,
                                            const D2D1_COLOR_F& c1) noexcept {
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
        D2D1::Point2F(0.0f, 1.0f));
    if (FAILED(rt->CreateLinearGradientBrush(props, stopCol.ptr, &br))) {
        return nullptr;
    }
    return br;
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
    ComScoped<ID2D1GradientStopCollection> stopCol;
    if (FAILED(rt->CreateGradientStopCollection(stops, 3, &stopCol.ptr)) || !stopCol.ptr) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(1.0f, 1.0f));
    if (FAILED(rt->CreateLinearGradientBrush(props, stopCol.ptr, &br))) {
        return nullptr;
    }
    return br;
}

ID2D1RadialGradientBrush* CreateRadialBrush2(ID2D1RenderTarget* rt,
                                             const D2D1_COLOR_F& centerCol,
                                             const D2D1_COLOR_F& edgeCol) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, centerCol},
        {1.0f, edgeCol}
    };
    ComScoped<ID2D1GradientStopCollection> stopCol;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &stopCol.ptr)) || !stopCol.ptr) {
        return nullptr;
    }
    ID2D1RadialGradientBrush* br = nullptr;
    const D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES props = D2D1::RadialGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(0.0f, 0.0f),
        kHaloRadius,
        kHaloRadius);
    if (FAILED(rt->CreateRadialGradientBrush(props, stopCol.ptr, &br))) {
        return nullptr;
    }
    return br;
}

ID2D1RadialGradientBrush* CreateRadialBrush3(ID2D1RenderTarget* rt,
                                             const D2D1_COLOR_F& c0,
                                             const D2D1_COLOR_F& c1,
                                             const D2D1_COLOR_F& c2,
                                             float radius) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[3] = {
        {0.0f, c0},
        {0.55f, c1},
        {1.0f, c2}
    };
    ComScoped<ID2D1GradientStopCollection> stopCol;
    if (FAILED(rt->CreateGradientStopCollection(stops, 3, &stopCol.ptr)) || !stopCol.ptr) {
        return nullptr;
    }
    ID2D1RadialGradientBrush* br = nullptr;
    const D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES props = D2D1::RadialGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(-16.0f, -20.0f),
        radius,
        radius);
    if (FAILED(rt->CreateRadialGradientBrush(props, stopCol.ptr, &br))) {
        return nullptr;
    }
    return br;
}

// 4 Cardinal Twin Crosshair Sight Tick Pairs (N/E/S/W, 7px radial length across r = 124.5..131.5)
ID2D1PathGeometry* BuildSightTicksGeometry(ID2D1Factory* factory) noexcept {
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

    constexpr float kInR = 124.5f;
    constexpr float kOutR = 131.5f;
    constexpr float kPairOff = 2.2f;

    auto addLine = [&](float x0, float y0, float x1, float y1) {
        sink.ptr->BeginFigure(D2D1::Point2F(x0, y0), D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddLine(D2D1::Point2F(x1, y1));
        sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
    };

    // 12h (-90 deg) & 6h (90 deg)
    for (float off : {-kPairOff, kPairOff}) {
        addLine(off, -kOutR, off, -kInR);
        addLine(off, kInR, off, kOutR);
    }
    // 3h (0 deg) & 9h (180 deg)
    for (float off : {-kPairOff, kPairOff}) {
        addLine(kInR, off, kOutR, off);
        addLine(-kOutR, off, -kInR, off);
    }

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Fixed 60-Tick Chronograph Scale: either 12 major ticks (every 30 deg) or 48 minor ticks (remaining 6 deg)
ID2D1PathGeometry* BuildChronoTicksGeometry(ID2D1Factory* factory, bool majorOnly) noexcept {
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

    const float rIn = majorOnly ? kChronoMajorInnerR : kChronoMinorInnerR;
    for (int i = 0; i < 60; ++i) {
        const bool isMajor = ((i % 5) == 0);
        if (isMajor != majorOnly) {
            continue;
        }
        const float deg = static_cast<float>(i) * 6.0f;
        const D2D1_POINT_2F p0 = CirclePt(0.0f, 0.0f, rIn, deg);
        const D2D1_POINT_2F p1 = CirclePt(0.0f, 0.0f, kChronoOuterR, deg);
        sink.ptr->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddLine(p1);
        sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
    }

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildArcGeometry(ID2D1Factory* factory,
                                    float radius,
                                    float startDeg,
                                    float sweepDeg) noexcept {
    if (!factory || sweepDeg < 0.5f) {
        return nullptr;
    }
    const float clampedSweep = (std::min)(sweepDeg, 359.5f);
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) {
        geo->Release();
        return nullptr;
    }

    const D2D1_POINT_2F startPt = CirclePt(0.0f, 0.0f, radius, startDeg);
    const D2D1_POINT_2F endPt = CirclePt(0.0f, 0.0f, radius, startDeg + clampedSweep);
    sink.ptr->BeginFigure(startPt, D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddArc(D2D1::ArcSegment(
        endPt,
        D2D1::SizeF(radius, radius),
        0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,
        (clampedSweep > 180.0f) ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Symmetrical multi-arc orbital ring centered at (0, 0)
ID2D1PathGeometry* BuildMultiArcOrbitGeometry(ID2D1Factory* factory,
                                              float radius,
                                              const float* startsDeg,
                                              size_t count,
                                              float sweepDeg) noexcept {
    if (!factory || !startsDeg || count == 0u || sweepDeg < 0.5f) {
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

    for (size_t i = 0; i < count; ++i) {
        const float sDeg = startsDeg[i];
        const float eDeg = sDeg + sweepDeg;
        const D2D1_POINT_2F pStart = CirclePt(0.0f, 0.0f, radius, sDeg);
        const D2D1_POINT_2F pEnd = CirclePt(0.0f, 0.0f, radius, eDeg);

        sink.ptr->BeginFigure(pStart, D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddArc(D2D1::ArcSegment(
            pEnd,
            D2D1::SizeF(radius, radius),
            0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE,
            (sweepDeg > 180.0f) ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
        sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
    }

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Overdrive Hex Core outer housing (26px diameter centered at (0, 0))
ID2D1PathGeometry* BuildTurbineHexFrameGeometry(ID2D1Factory* factory) noexcept {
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

    constexpr float kHexR = 12.2f;
    sink.ptr->BeginFigure(CirclePt(0.0f, 0.0f, kHexR, -90.0f), D2D1_FIGURE_BEGIN_HOLLOW);
    for (int k = 1; k < 6; ++k) {
        sink.ptr->AddLine(CirclePt(0.0f, 0.0f, kHexR, -90.0f + static_cast<float>(k) * 60.0f));
    }
    sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// 3 Swept Aerodynamic Turbine Blades radiating from central rotor hub (r = 3.2 -> 8.8px)
ID2D1PathGeometry* BuildTurbineBladesGeometry(ID2D1Factory* factory) noexcept {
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

    for (int b = 0; b < 3; ++b) {
        const float a0 = -90.0f + static_cast<float>(b) * 120.0f;
        const D2D1_POINT_2F p0 = CirclePt(0.0f, 0.0f, 3.2f, a0);
        const D2D1_POINT_2F c1 = CirclePt(0.0f, 0.0f, 6.0f, a0 + 6.0f);
        const D2D1_POINT_2F c2 = CirclePt(0.0f, 0.0f, 7.8f, a0 + 22.0f);
        const D2D1_POINT_2F p1 = CirclePt(0.0f, 0.0f, 8.8f, a0 + 36.0f);
        sink.ptr->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddBezier(D2D1::BezierSegment(c1, c2, p1));
        sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
    }

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Power-Off symbol (~26px centered at (0,0)): r=11.2 open arc sweeping 280 deg + top vertical stem
ID2D1PathGeometry* BuildPowerOffArcGeometry(ID2D1Factory* factory) noexcept {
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

    constexpr float kPowerR = 11.2f;
    const D2D1_POINT_2F startPt = CirclePt(0.0f, 0.0f, kPowerR, -50.0f);
    const D2D1_POINT_2F endPt = CirclePt(0.0f, 0.0f, kPowerR, 230.0f);
    sink.ptr->BeginFigure(startPt, D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddArc(D2D1::ArcSegment(
        endPt,
        D2D1::SizeF(kPowerR, kPowerR),
        0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,
        D2D1_ARC_SIZE_LARGE));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    sink.ptr->BeginFigure(D2D1::Point2F(0.0f, -12.4f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(0.0f, -1.6f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Minimalist Clean Sparkle icon (15x15px centered at (0,0), strokeWidth = 1.6f round cap/join)
ID2D1PathGeometry* BuildCleanSparkleGeometry(ID2D1Factory* factory) noexcept {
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

    sink.ptr->BeginFigure(D2D1::Point2F(-1.6f, -4.1f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-1.6f, 0.2f),
        D2D1::Point2F(-0.4f, 1.4f),
        D2D1::Point2F(3.9f, 1.4f)));
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-0.4f, 1.4f),
        D2D1::Point2F(-1.6f, 2.6f),
        D2D1::Point2F(-1.6f, 6.9f)));
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-1.6f, 2.6f),
        D2D1::Point2F(-2.8f, 1.4f),
        D2D1::Point2F(-7.1f, 1.4f)));
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-2.8f, 1.4f),
        D2D1::Point2F(-1.6f, 0.2f),
        D2D1::Point2F(-1.6f, -4.1f)));
    sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

    sink.ptr->BeginFigure(D2D1::Point2F(4.6f, -6.9f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(4.6f, -1.9f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    sink.ptr->BeginFigure(D2D1::Point2F(2.1f, -4.4f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(7.1f, -4.4f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

void FillRoundRectVertCached(const UiResources& ui,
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

// Soft 2-layer elevation stroke drawn BEFORE filling a card (pure Direct2D, ZERO PushLayer!)
void DrawSoftElevatedCardShadow(const UiResources& ui,
                                const D2D1_RECT_F& rect,
                                float radius) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const D2D1_COLOR_F shadow2 = draw::ApplyContentAlpha(ui, Theme::TURBO_ELEV_SHADOW_2);
    if (shadow2.a > 0.0005f) {
        ui.brush->SetColor(shadow2);
        const D2D1_RECT_F r2 = D2D1::RectF(rect.left, rect.top + 2.0f, rect.right, rect.bottom + 2.0f);
        ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(r2, radius, radius), ui.brush, 2.0f);
    }
    const D2D1_COLOR_F shadow1 = draw::ApplyContentAlpha(ui, Theme::TURBO_ELEV_SHADOW_1);
    if (shadow1.a > 0.0005f) {
        ui.brush->SetColor(shadow1);
        const D2D1_RECT_F r1 = D2D1::RectF(rect.left, rect.top + 1.0f, rect.right, rect.bottom + 1.0f);
        ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(r1, radius, radius), ui.brush, 1.5f);
    }
}

void DrawCardTopHighlight(const UiResources& ui,
                          const D2D1_RECT_F& rect,
                          float radius) noexcept {
    const float x0 = rect.left + radius;
    const float x1 = rect.right - radius;
    if (x1 > x0) {
        draw::DrawLine(ui, x0, rect.top + 1.0f, x1, rect.top + 1.0f, Theme::TURBO_CARD_TOP_HIGHLIGHT, 1.0f);
    }
}

void DrawRefreshArrowMini(const UiResources& ui,
                          const D2D1_RECT_F& rect,
                          const D2D1_COLOR_F& color,
                          ID2D1StrokeStyle* strokeStyle) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);

    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float r = (std::min)(rect.right - rect.left, rect.bottom - rect.top) * 0.44f;

    constexpr int kSegs = 12;
    constexpr float kStartRad = 0.52f;
    constexpr float kEndRad = 5.42f;
    D2D1_POINT_2F prev = D2D1::Point2F(cx + r * std::cos(kStartRad), cy + r * std::sin(kStartRad));
    for (int i = 1; i <= kSegs; ++i) {
        const float a = kStartRad + (kEndRad - kStartRad) * (static_cast<float>(i) / static_cast<float>(kSegs));
        const D2D1_POINT_2F cur = D2D1::Point2F(cx + r * std::cos(a), cy + r * std::sin(a));
        ui.rt->DrawLine(prev, cur, ui.brush, 1.6f, strokeStyle);
        prev = cur;
    }
    ui.rt->DrawLine(prev, D2D1::Point2F(prev.x - 3.6f, prev.y - 0.5f), ui.brush, 1.6f, strokeStyle);
    ui.rt->DrawLine(prev, D2D1::Point2F(prev.x + 0.5f, prev.y - 3.7f), ui.brush, 1.6f, strokeStyle);
}

// Clean zero-allocation thin vector icons for all 10 Overdrive modules (uniform 1.45f stroke, ZERO lightning!)
void DrawModuleIcon(const UiResources& ui,
                    int index,
                    const D2D1_RECT_F& rect,
                    const D2D1_COLOR_F& color,
                    ID2D1StrokeStyle* strokeStyle) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);
    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    constexpr float kStroke = 1.45f;

    switch (index) {
        case 0: {
            // 01: RAM Chip (square body + inner core + pins)
            const D2D1_RECT_F body = D2D1::RectF(cx - 4.0f, cy - 4.0f, cx + 4.0f, cy + 4.0f);
            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(body, 1.5f, 1.5f), ui.brush, kStroke, strokeStyle);
            const D2D1_RECT_F core = D2D1::RectF(cx - 1.5f, cy - 1.5f, cx + 1.5f, cy + 1.5f);
            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(core, 0.5f, 0.5f), ui.brush, 1.2f, strokeStyle);
            for (float d : {-2.0f, 2.0f}) {
                ui.rt->DrawLine(D2D1::Point2F(cx + d, cy - 6.2f), D2D1::Point2F(cx + d, cy - 4.1f), ui.brush, kStroke, strokeStyle);
                ui.rt->DrawLine(D2D1::Point2F(cx + d, cy + 4.1f), D2D1::Point2F(cx + d, cy + 6.2f), ui.brush, kStroke, strokeStyle);
                ui.rt->DrawLine(D2D1::Point2F(cx - 6.2f, cy + d), D2D1::Point2F(cx - 4.1f, cy + d), ui.brush, kStroke, strokeStyle);
                ui.rt->DrawLine(D2D1::Point2F(cx + 4.1f, cy + d), D2D1::Point2F(cx + 6.2f, cy + d), ui.brush, kStroke, strokeStyle);
            }
            break;
        }
        case 1: {
            // 02: Precision Gear (inner hole + ring + 8 radial teeth)
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.1f, 2.1f), ui.brush, kStroke);
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 4.6f, 4.6f), ui.brush, kStroke);
            for (int t = 0; t < 8; ++t) {
                const float rad = static_cast<float>(t) * (kPi * 0.25f);
                const float c = std::cos(rad);
                const float s = std::sin(rad);
                ui.rt->DrawLine(
                    D2D1::Point2F(cx + 4.6f * c, cy + 4.6f * s),
                    D2D1::Point2F(cx + 6.3f * c, cy + 6.3f * s),
                    ui.brush, kStroke, strokeStyle);
            }
            break;
        }
        case 2: {
            // 03: Precision Speedometer / Gauge (ZERO lightning!)
            const float gcy = cy + 1.0f;
            constexpr float kGaugeR = 5.6f;
            constexpr int kArcSegs = 12;
            D2D1_POINT_2F prev = CirclePt(cx, gcy, kGaugeR, 150.0f);
            for (int seg = 1; seg <= kArcSegs; ++seg) {
                const float deg = 150.0f + 240.0f * (static_cast<float>(seg) / static_cast<float>(kArcSegs));
                const D2D1_POINT_2F cur = CirclePt(cx, gcy, kGaugeR, deg);
                ui.rt->DrawLine(prev, cur, ui.brush, kStroke, strokeStyle);
                prev = cur;
            }
            ui.rt->DrawLine(D2D1::Point2F(cx, gcy + 0.3f), D2D1::Point2F(cx + 3.2f, gcy - 3.0f), ui.brush, kStroke, strokeStyle);
            ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, gcy + 0.3f), 1.2f, 1.2f), ui.brush);
            break;
        }
        case 3: {
            // 04: Precision Stopwatch / High-Res Timer
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 0.8f), 5.2f, 5.2f), ui.brush, kStroke);
            ui.rt->DrawLine(D2D1::Point2F(cx - 1.8f, cy - 6.0f), D2D1::Point2F(cx + 1.8f, cy - 6.0f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx, cy - 6.0f), D2D1::Point2F(cx, cy - 4.4f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx, cy + 0.8f), D2D1::Point2F(cx, cy - 2.2f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx, cy + 0.8f), D2D1::Point2F(cx + 2.6f, cy + 2.2f), ui.brush, kStroke, strokeStyle);
            break;
        }
        case 4: {
            // 05: Process & I/O Priority Sliders (3 precision equalizer lanes)
            for (int row = 0; row < 3; ++row) {
                const float y = cy - 4.0f + static_cast<float>(row) * 4.0f;
                const float knobX = (row == 0) ? (cx + 2.4f) : ((row == 1) ? (cx - 2.2f) : (cx + 1.0f));
                ui.rt->DrawLine(D2D1::Point2F(cx - 5.6f, y), D2D1::Point2F(knobX - 1.5f, y), ui.brush, kStroke, strokeStyle);
                ui.rt->DrawLine(D2D1::Point2F(knobX + 1.5f, y), D2D1::Point2F(cx + 5.6f, y), ui.brush, kStroke, strokeStyle);
                ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, y), 1.4f, 1.4f), ui.brush, 1.3f);
            }
            break;
        }
        case 5: {
            // 06: Network Globe (circle + meridian + equator)
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 5.6f, 5.6f), ui.brush, kStroke);
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.6f, 5.6f), ui.brush, 1.25f);
            ui.rt->DrawLine(D2D1::Point2F(cx - 5.4f, cy), D2D1::Point2F(cx + 5.4f, cy), ui.brush, 1.25f, strokeStyle);
            break;
        }
        case 6: {
            // 07: Display / GPU Lite Frame
            const D2D1_RECT_F scr = D2D1::RectF(cx - 6.0f, cy - 4.8f, cx + 6.0f, cy + 2.6f);
            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(scr, 1.6f, 1.6f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx, cy + 2.6f), D2D1::Point2F(cx, cy + 5.2f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx - 3.0f, cy + 5.2f), D2D1::Point2F(cx + 3.0f, cy + 5.2f), ui.brush, kStroke, strokeStyle);
            break;
        }
        case 7: {
            // 08: Hard Drive / System Cache Flush
            const D2D1_RECT_F drv = D2D1::RectF(cx - 5.8f, cy - 4.6f, cx + 5.8f, cy + 4.6f);
            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(drv, 1.8f, 1.8f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx - 5.6f, cy + 1.0f), D2D1::Point2F(cx + 5.6f, cy + 1.0f), ui.brush, 1.25f, strokeStyle);
            ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 3.2f, cy + 2.8f), 1.0f, 1.0f), ui.brush);
            break;
        }
        case 8: {
            // 09: Gamepad (sleek capsule + D-pad + 2 action dots)
            const D2D1_RECT_F padR = D2D1::RectF(cx - 6.4f, cy - 3.8f, cx + 6.4f, cy + 3.8f);
            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(padR, 3.6f, 3.6f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx - 4.1f, cy), D2D1::Point2F(cx - 1.7f, cy), ui.brush, 1.3f, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx - 2.9f, cy - 1.2f), D2D1::Point2F(cx - 2.9f, cy + 1.2f), ui.brush, 1.3f, strokeStyle);
            ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 2.2f, cy + 0.9f), 0.95f, 0.95f), ui.brush);
            ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 4.1f, cy - 0.9f), 0.95f, 0.95f), ui.brush);
            break;
        }
        case 9: {
            // 10: Ultra-Light Feather (diagonal quill + curved vane)
            ui.rt->DrawLine(D2D1::Point2F(cx - 5.6f, cy + 5.6f), D2D1::Point2F(cx + 5.4f, cy - 5.4f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx - 3.0f, cy + 3.0f), D2D1::Point2F(cx - 4.2f, cy - 1.6f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx - 4.2f, cy - 1.6f), D2D1::Point2F(cx + 0.4f, cy - 5.1f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx + 0.4f, cy - 5.1f), D2D1::Point2F(cx + 5.4f, cy - 5.4f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx + 5.4f, cy - 5.4f), D2D1::Point2F(cx + 4.8f, cy - 0.4f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx + 4.8f, cy - 0.4f), D2D1::Point2F(cx + 1.2f, cy + 3.3f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx + 1.2f, cy + 3.3f), D2D1::Point2F(cx - 3.0f, cy + 3.0f), ui.brush, kStroke, strokeStyle);
            break;
        }
        case 10: {
            // 11: Deep Bloat Process Cleaner (3 task bars + crisp shield check)
            ui.rt->DrawLine(D2D1::Point2F(cx - 5.6f, cy - 4.0f), D2D1::Point2F(cx + 1.6f, cy - 4.0f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx - 5.6f, cy), D2D1::Point2F(cx + 0.6f, cy), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx - 5.6f, cy + 4.0f), D2D1::Point2F(cx - 0.4f, cy + 4.0f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx + 1.4f, cy + 2.2f), D2D1::Point2F(cx + 3.1f, cy + 4.1f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx + 3.1f, cy + 4.1f), D2D1::Point2F(cx + 6.0f, cy - 1.2f), ui.brush, kStroke, strokeStyle);
            break;
        }
        case 11:
        default: {
            // 12: Dynamic Game Priority (rising priority chevron + target ring, ZERO lightning!)
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 5.6f, 5.6f), ui.brush, 1.35f);
            ui.rt->DrawLine(D2D1::Point2F(cx - 2.8f, cy + 1.2f), D2D1::Point2F(cx, cy - 2.0f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx, cy - 2.0f), D2D1::Point2F(cx + 2.8f, cy + 1.2f), ui.brush, kStroke, strokeStyle);
            ui.rt->DrawLine(D2D1::Point2F(cx, cy - 1.6f), D2D1::Point2F(cx, cy + 3.2f), ui.brush, kStroke, strokeStyle);
            break;
        }
    }
}

void DrawTactileToggle(const UiResources& ui,
                       const D2D1_RECT_F& rect,
                       float animPos,
                       bool hovered,
                       bool enabled,
                       ID2D1LinearGradientBrush* brOn,
                       ID2D1LinearGradientBrush* brOnHover) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float p = (std::clamp)(animPos, 0.0f, 1.0f);
    const float h = rect.bottom - rect.top;
    const float radius = h * 0.5f;

    draw::FillRoundRect(ui, rect, radius, Theme::TOGGLE_OFF_BG);
    if (p > 0.02f) {
        ID2D1LinearGradientBrush* onBrush = (enabled && hovered && brOnHover) ? brOnHover : brOn;
        const float onOp = p * (enabled ? 1.0f : 0.45f);
        FillRoundRectVertCached(ui, onBrush, rect, radius, Theme::TOGGLE_ON_TOP, onOp);
    }

    if (p < 0.90f) {
        const D2D1_COLOR_F bd = (hovered && enabled) ? Theme::BORDER_ACTIVE : Theme::TOGGLE_OFF_BORDER;
        draw::DrawRoundRect(ui, rect, radius, Theme::WithAlpha(bd, 1.0f - p), 1.0f);
    }

    draw::DrawRoundRect(ui, rect, radius, Theme::TURBO_TOGGLE_INNER_RIM, 1.0f);

    const float thumbR = (std::max)(2.0f, (h - 5.0f) * 0.5f);
    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float leftCx = rect.left + radius;
    const float rightCx = rect.right - radius;
    const float cx = leftCx + (rightCx - leftCx) * p;

    draw::FillCircle(ui, cx, cy + 0.8f, thumbR, Theme::TURBO_TOGGLE_KNOB_SHADOW);

    const D2D1_COLOR_F thumbCol = enabled
        ? Theme::TEXT_ON_ACCENT
        : Theme::WithAlpha(Theme::TEXT_ON_ACCENT, 0.85f);
    draw::FillCircle(ui, cx, cy, thumbR, thumbCol);

    const D2D1_COLOR_F ringCol = (p > 0.5f)
        ? Theme::WithAlpha(Theme::SIDEBAR_ACTIVE_DOT, 0.25f)
        : Theme::WithAlpha(Theme::TOGGLE_OFF_BORDER, 0.80f);
    const D2D1_COLOR_F finalRing = draw::ApplyContentAlpha(ui, ringCol);
    if (finalRing.a > 0.001f) {
        ui.brush->SetColor(finalRing);
        ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), thumbR - 0.5f, thumbR - 0.5f), ui.brush, 0.9f);
    }
}

bool GetOptionField(const TurboOptions& opts, int idx) noexcept {
    switch (idx) {
        case 0: return opts.cleanStandbyRam;
        case 1: return opts.pauseBgServices;
        case 2: return opts.highPerfPowerPlan;
        case 3: return opts.timerAndQuantum;
        case 4: return opts.processAndIoIsolation;
        case 5: return opts.networkLowLatency;
        case 6: return opts.gpuAndPopupLite;
        case 7: return opts.cacheAndTempFlush;
        case 8: return opts.autoTurboGames;
        case 9: return opts.ultraLightMode;
        case 10: return opts.deepBloatProcessCut;
        case 11: return opts.dynamicGamePriority;
        default: return false;
    }
}

void ToggleOptionField(TurboOptions& opts, int idx) noexcept {
    switch (idx) {
        case 0: opts.cleanStandbyRam = !opts.cleanStandbyRam; break;
        case 1: opts.pauseBgServices = !opts.pauseBgServices; break;
        case 2: opts.highPerfPowerPlan = !opts.highPerfPowerPlan; break;
        case 3: opts.timerAndQuantum = !opts.timerAndQuantum; break;
        case 4: opts.processAndIoIsolation = !opts.processAndIoIsolation; break;
        case 5: opts.networkLowLatency = !opts.networkLowLatency; break;
        case 6: opts.gpuAndPopupLite = !opts.gpuAndPopupLite; break;
        case 7: opts.cacheAndTempFlush = !opts.cacheAndTempFlush; break;
        case 8: opts.autoTurboGames = !opts.autoTurboGames; break;
        case 9: opts.ultraLightMode = !opts.ultraLightMode; break;
        case 10: opts.deepBloatProcessCut = !opts.deepBloatProcessCut; break;
        case 11: opts.dynamicGamePriority = !opts.dynamicGamePriority; break;
        default: break;
    }
}

IDWriteTextLayout* CreateCachedLayout(IDWriteFactory* dw,
                                      std::wstring_view text,
                                      IDWriteTextFormat* fmt,
                                      float maxW,
                                      float maxH,
                                      DWRITE_TEXT_ALIGNMENT hAlign,
                                      DWRITE_PARAGRAPH_ALIGNMENT vAlign) noexcept {
    if (!dw || !fmt || text.empty()) {
        return nullptr;
    }
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(dw->CreateTextLayout(
            text.data(),
            static_cast<UINT32>(text.size()),
            fmt,
            (std::max)(8.0f, maxW),
            (std::max)(8.0f, maxH),
            &layout)) || !layout) {
        return nullptr;
    }
    layout->SetTextAlignment(hAlign);
    layout->SetParagraphAlignment(vAlign);
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0u, 0u};
    ComScoped<IDWriteInlineObject> ellipsis;
    if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(fmt, &ellipsis.ptr)) && ellipsis.ptr) {
        layout->SetTrimming(&trim, ellipsis.ptr);
    } else {
        layout->SetTrimming(&trim, nullptr);
    }
    return layout;
}

} // namespace

TurboView::TurboView() {
    scroll_.SetTuning(48.0f, 16.0f, 160.0f);
    SyncOptionToggleTargets(false);
    RebuildPreformattedStrings();
}

TurboView::~TurboView() {
    ReleaseCachedResources();
}

void TurboView::SetOptions(const TurboOptions& opts) {
    bool anyToggleChanged = false;
    for (int i = 0; i < kFeatureCount; ++i) {
        if (GetOptionField(options_, i) != GetOptionField(opts, i)) {
            anyToggleChanged = true;
            break;
        }
    }
    options_ = opts;
    if (anyToggleChanged) {
        SyncOptionToggleTargets(false);
    }
    RebuildPreformattedStrings();
}

TurboOptions TurboView::GetOptions() const noexcept {
    return options_;
}

void TurboView::SetTurboStatus(const TurboStatus& status) {
    status_ = status;
    if (status.ramFreedMB > 0) {
        lastRamFreedMB_ = status.ramFreedMB;
    }
    if (status.processCount > 0) {
        metrics_.totalProcesses = status.processCount;
    }
    if (status.ramTotalMB > 0) {
        metrics_.ramTotalMB = status.ramTotalMB;
        metrics_.ramUsedMB = status.ramUsedMB;
        metrics_.ramAvailMB = status.ramAvailMB;
        const int pct = (status.ramUsedPercent > 0)
            ? status.ramUsedPercent
            : static_cast<int>(std::llround(
                  (static_cast<double>(status.ramUsedMB) * 100.0) / static_cast<double>(status.ramTotalMB)));
        metrics_.ramUsedPercent = (std::clamp)(pct, 0, 100);
        StartRamSweepAnimation(static_cast<float>(metrics_.ramUsedPercent), ramSweepInitialized_);
    }

    RebuildPreformattedStrings();
}

void TurboView::SetLiveMetrics(const TurboLiveMetrics& metrics) {
    metrics_ = metrics;
    if (metrics_.ramTotalMB > 0) {
        const float targetPct = static_cast<float>((std::clamp)(metrics_.ramUsedPercent, 0, 100));
        StartRamSweepAnimation(targetPct, ramSweepInitialized_);
    }
    RebuildPreformattedStrings();
}

void TurboView::SetLastRamFreedMB(uint64_t freedMB) {
    lastRamFreedMB_ = freedMB;
    RebuildPreformattedStrings();
}

void TurboView::SetBusy(bool busy) {
    busy_ = busy;
    if (busy_) {
        pressed_ = {};
    } else {
        purgingRam_ = false;
    }
}

void TurboView::SetPurgingRam(bool purging) {
    purgingRam_ = purging;
    if (purgingRam_) {
        if (pressed_.kind == HitKind::BtnPurgeRam) {
            pressed_ = {};
        }
        if (hover_.kind == HitKind::BtnPurgeRam) {
            hover_ = {};
        }
    }
}

void TurboView::TriggerDoorOpenAnimation() noexcept {
    // Non-blocking gentle impulse so click feels instantly responsive while exponential smoothing handles ramp/settle
    if (!busy_ && !purgingRam_ && !status_.active) {
        curOuterVelDeg_ = (std::max)(curOuterVelDeg_, 72.0f);
        curInnerVelDeg_ = (std::min)(curInnerVelDeg_, -42.0f);
    }
}

float TurboView::TargetCoreScale() const noexcept {
    if (!busy_ && pressed_.kind == HitKind::GaugeCenterOrb) {
        return 0.97f;
    }
    if (!busy_ && !status_.active && hover_.kind == HitKind::GaugeCenterOrb) {
        return 1.025f;
    }
    return 1.0f;
}

float TurboView::TargetActiveBlend() const noexcept {
    return (status_.active || busy_) ? 1.0f : 0.0f;
}

float TurboView::TargetPlasmaGlow() const noexcept {
    if (status_.active || busy_ || purgingRam_) {
        return 1.0f;
    }
    if (!busy_ && hover_.kind == HitKind::GaugeCenterOrb) {
        return 0.45f;
    }
    return 0.0f;
}

float TurboView::TargetStopHoverBlend() const noexcept {
    return (status_.active && !busy_ && hover_.kind == HitKind::GaugeCenterOrb) ? 1.0f : 0.0f;
}

float TurboView::TargetReadyHoverBlend() const noexcept {
    return (!status_.active && !busy_ && hover_.kind == HitKind::GaugeCenterOrb) ? 1.0f : 0.0f;
}

bool TurboView::HasContinuousRotation() const noexcept {
    return busy_ || purgingRam_ || status_.active;
}

bool TurboView::HasTransientAnimation() const noexcept {
    if (!HasContinuousRotation() &&
        (std::fabs(curOuterVelDeg_) > 0.0f || std::fabs(curInnerVelDeg_) > 0.0f)) {
        return true;
    }
    if (std::fabs(TargetCoreScale() - coreScale_) > kScaleSnapEps ||
        std::fabs(TargetActiveBlend() - activeBlend_) > kBlendSnapEps ||
        std::fabs(TargetPlasmaGlow() - plasmaGlow_) > kBlendSnapEps ||
        std::fabs(TargetStopHoverBlend() - stopHoverBlend_) > kBlendSnapEps ||
        std::fabs(TargetReadyHoverBlend() - readyHoverBlend_) > kBlendSnapEps) {
        return true;
    }
    if (ramSweepAnimating_ || scroll_.IsAnimating()) {
        return true;
    }
    for (const auto& st : toggleAnims_) {
        if (st.animating) {
            return true;
        }
    }
    return false;
}

void TurboView::SetOnActivateTurbo(std::function<void(const TurboOptions&)> cb) {
    onActivateTurbo_ = std::move(cb);
}

void TurboView::SetOnDeactivateTurbo(std::function<void()> cb) {
    onDeactivateTurbo_ = std::move(cb);
}

void TurboView::SetOnPurgeRamNow(std::function<void()> cb) {
    onPurgeRamNow_ = std::move(cb);
}

void TurboView::SetOnRefreshMetrics(std::function<void()> cb) {
    onRefreshMetrics_ = std::move(cb);
}

void TurboView::SetOnOptionsChanged(std::function<void(const TurboOptions&)> cb) {
    onOptionsChanged_ = std::move(cb);
}

void TurboView::SetOnResetDefaultOptions(std::function<void()> cb) {
    onResetDefaultOptions_ = std::move(cb);
}

bool TurboView::IsFeatureCardInteractive(int index) const noexcept {
    if (busy_ || index < 0 || index >= kFeatureCount) {
        return false;
    }
    if (index == 8) {
        // 09 (Auto-Overdrive Game) is ALWAYS toggleable even while Overdrive is ON!
        return true;
    }
    return !status_.active;
}

int TurboView::EffectiveProcessDelta() const noexcept {
    if (!status_.active) {
        return 0;
    }
    const int d = (metrics_.processDelta > 0) ? metrics_.processDelta : status_.processesReduced;
    return (d > 0) ? d : 0;
}

void TurboView::StartRamSweepAnimation(float targetPct, bool animate) noexcept {
    const float clamped = (std::clamp)(targetPct, 0.0f, 100.0f);
    if (!animate || !ramSweepInitialized_) {
        ramSweepStartPct_ = clamped;
        ramSweepTargetPct_ = clamped;
        displayedRamPct_ = clamped;
        ramSweepElapsed_ = kRamSweepSec;
        ramSweepAnimating_ = false;
        ramSweepInitialized_ = true;
        return;
    }
    if (std::fabs(clamped - displayedRamPct_) < 0.2f) {
        ramSweepTargetPct_ = clamped;
        displayedRamPct_ = clamped;
        ramSweepAnimating_ = false;
        return;
    }
    ramSweepStartPct_ = displayedRamPct_;
    ramSweepTargetPct_ = clamped;
    ramSweepElapsed_ = 0.0f;
    ramSweepAnimating_ = true;
}

void TurboView::SyncOptionToggleTargets(bool animate) noexcept {
    for (int i = 0; i < kFeatureCount; ++i) {
        const float target = GetOptionField(options_, i) ? 1.0f : 0.0f;
        ToggleAnimState& st = toggleAnims_[static_cast<size_t>(i)];
        if (!animate) {
            st.pos = target;
            st.startPos = target;
            st.targetPos = target;
            st.elapsed = kToggleAnimSec;
            st.animating = false;
        } else if (std::fabs(st.targetPos - target) > 0.01f) {
            st.startPos = st.pos;
            st.targetPos = target;
            st.elapsed = 0.0f;
            st.animating = true;
        }
    }
}

void TurboView::RebuildPreformattedStrings() {
    // 1. Left Card header RAM GB + 6 o'clock gap "% RAM" label
    if (metrics_.ramTotalMB > 0) {
        ramGbText_ = FormatGbOneDecimal(metrics_.ramUsedMB) + L" / " + FormatGbOneDecimal(metrics_.ramTotalMB) + L" GB";
        ramGapLabelText_ = std::to_wstring((std::clamp)(metrics_.ramUsedPercent, 0, 100)) + L"% RAM";
    } else {
        ramGbText_ = L"-- / -- GB";
        ramGapLabelText_ = L"--% RAM";
    }

    // Dynamic "X/12 bật" pill in Right Column header
    activeCountBadgeText_ = std::to_wstring(options_.EnabledCount()) + L"/12 bật";

    // 2. 2x2 Real Telemetry Grid
    telemLabels_[0] = L"RAM TRỐNG";
    telemValues_[0] = (metrics_.ramTotalMB > 0)
        ? (FormatGbOneDecimal(metrics_.ramAvailMB) + L" GB")
        : L"-- GB";

    telemLabels_[1] = L"ĐỘ TRỄ";
    telemValues_[1] = (metrics_.pingMs >= 0)
        ? (std::to_wstring(metrics_.pingMs) + L" ms")
        : L"-- ms";

    telemLabels_[2] = L"XUNG CPU";
    telemValues_[2] = (metrics_.cpuFreqGHz > 0.05)
        ? (FormatTwoDecimals(metrics_.cpuFreqGHz) + L" GHz")
        : L"-- GHz";

    telemLabels_[3] = L"TIẾN TRÌNH";
    const uint32_t procCnt = (status_.active && status_.processCount > 0)
        ? status_.processCount
        : metrics_.totalProcesses;
    telemValues_[3] = (procCnt > 0) ? std::to_wstring(procCnt) : L"--";
    const int procDelta = EffectiveProcessDelta();
    procDeltaPillText_ = (procDelta > 0)
        ? (L"-" + std::to_wstring(procDelta) + L" tiến trình")
        : std::wstring{};

    // 3. Minimal Bottom LED Status Line (supports graceful 2-line wrap with zero overflow!)
    const uint64_t freed = (status_.ramFreedMB > 0) ? status_.ramFreedMB : lastRamFreedMB_;
    if (status_.active) {
        if (!status_.summary.empty()) {
            ledStatusText_ = status_.summary;
        } else {
            if (freed >= 1024u) {
                ledStatusText_ = L"Đã xả +" + FormatGbOneDecimal(freed) + L" GB RAM";
            } else if (freed > 0u) {
                ledStatusText_ = L"Đã xả +" + std::to_wstring(freed) + L" MB RAM";
            } else {
                ledStatusText_ = L"Đã xả +0.0 GB RAM";
            }
            ledStatusText_ += L" • Tạm ngưng " + std::to_wstring(status_.servicesPaused) + L" dịch vụ";
            ledStatusText_ += L" • Giảm " + std::to_wstring(procDelta) + L" tiến trình";
            if (status_.ultraLightActive) {
                ledStatusText_ += L" • Ctrl+Shift+T";
            }
        }
    } else {
        ledStatusText_ = L"Sẵn sàng • 12 mô-đun tối ưu sâu";
    }

    // 4. Right Column 12 Module Live Metric Pills
    // 01: Xả RAM đa tầng
    if (freed >= 1024u) {
        featPillTexts_[0] = L"+" + FormatGbOneDecimal(freed) + L" GB";
    } else if (freed > 0u) {
        featPillTexts_[0] = L"+" + std::to_wstring(freed) + L" MB";
    } else if (status_.active) {
        featPillTexts_[0] = L"Đã xả RAM";
    } else {
        featPillTexts_[0] = L"Sẵn sàng";
    }

    // 02: Dừng dịch vụ nền thừa
    if (status_.active) {
        featPillTexts_[1] = std::to_wstring(status_.servicesPaused) + L" tác vụ • Ngưng";
    } else {
        featPillTexts_[1] = std::to_wstring((std::max)(0, metrics_.runningTargetServices)) + L" tác vụ";
    }

    // 03: Mở khóa CPU & Điện năng
    if (metrics_.cpuFreqGHz > 0.05) {
        featPillTexts_[2] = FormatTwoDecimals(metrics_.cpuFreqGHz) + L" GHz";
    } else {
        featPillTexts_[2] = L"Hiệu năng cao";
    }

    // 04: Nhịp Timer & Quantum
    featPillTexts_[3] = L"0.5 ms";

    // 05: Cách ly tiến trình & I/O
    featPillTexts_[4] = L"EcoQoS";

    // 06: Tối ưu độ trễ mạng
    featPillTexts_[5] = (metrics_.pingMs >= 0)
        ? (std::to_wstring(metrics_.pingMs) + L" ms")
        : L"-- ms";

    // 07: Giảm tải GPU & Popup
    featPillTexts_[6] = L"DWM Lite";

    // 08: Xả bộ đệm & Ổ đĩa
    if (status_.active && status_.tempCleanedMB > 0u) {
        featPillTexts_[7] = L"+" + std::to_wstring(status_.tempCleanedMB) + L" MB";
    } else {
        featPillTexts_[7] = L"I/O Sạch";
    }

    // 09: Tự động Overdrive Game
    featPillTexts_[8] = options_.autoTurboGames ? L"Đang theo dõi" : L"Tắt";

    // 10: Chế độ Siêu nhẹ
    featPillTexts_[9] = status_.ultraLightActive ? L"Đang bật" : L"Cực hạn";

    // 11: Dọn tiến trình rác nền an toàn
    if (status_.active && procDelta > 0) {
        featPillTexts_[10] = L"-" + std::to_wstring(procDelta) + L" tiến trình";
    } else if (status_.active && options_.deepBloatProcessCut) {
        featPillTexts_[10] = L"Đang dọn";
    } else {
        featPillTexts_[10] = options_.deepBloatProcessCut ? L"An toàn" : L"Tắt";
    }

    // 12: Phân cấp ưu tiên động Game & Giả lập
    if (status_.active && options_.dynamicGamePriority) {
        featPillTexts_[11] = L"Focus High";
    } else {
        featPillTexts_[11] = options_.dynamicGamePriority ? L"WinEvent 0%" : L"Tắt";
    }

    textLayoutsDirty_ = true;
}

void TurboView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (!ui.rt || !ui.factory) {
        return;
    }
    if (!roundStrokeStyle_) {
        const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND);
        ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStrokeStyle_);
    }
    if (!hudDashStrokeStyle_) {
        constexpr float kDashes[2] = {3.0f, 3.0f};
        const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_FLAT,
            D2D1_CAP_STYLE_FLAT,
            D2D1_CAP_STYLE_FLAT,
            D2D1_LINE_JOIN_MITER,
            10.0f,
            D2D1_DASH_STYLE_CUSTOM,
            0.0f);
        ui.factory->CreateStrokeStyle(props, kDashes, 2, &hudDashStrokeStyle_);
    }
    if (!sightTicksGeo_) {
        sightTicksGeo_ = BuildSightTicksGeometry(ui.factory);
    }
    if (!chronoMajorTicksGeo_) {
        chronoMajorTicksGeo_ = BuildChronoTicksGeometry(ui.factory, true);
    }
    if (!chronoMinorTicksGeo_) {
        chronoMinorTicksGeo_ = BuildChronoTicksGeometry(ui.factory, false);
    }
    if (!ramTrackArcGeo_) {
        ramTrackArcGeo_ = BuildArcGeometry(ui.factory, kRamArcRadius, kRamArcStartDeg, kRamArcSweepDeg);
    }
    if (!ramGrooveRimGeo_) {
        ramGrooveRimGeo_ = BuildArcGeometry(ui.factory, kRamGrooveRimRadius, kRamArcStartDeg, kRamArcSweepDeg);
    }
    if (!outerOrbit3ArcGeo_) {
        outerOrbit3ArcGeo_ = BuildMultiArcOrbitGeometry(
            ui.factory, kOuterOrbitRadius, kOuterOrbitStartsDeg.data(), kOuterOrbitStartsDeg.size(), kOuterOrbitSweepDeg);
    }
    if (!innerOrbit3ArcGeo_) {
        innerOrbit3ArcGeo_ = BuildMultiArcOrbitGeometry(
            ui.factory, kInnerOrbitRadius, kInnerOrbitStartsDeg.data(), kInnerOrbitStartsDeg.size(), kInnerOrbitSweepDeg);
    }
    if (!turbineHexFrameGeo_) {
        turbineHexFrameGeo_ = BuildTurbineHexFrameGeometry(ui.factory);
    }
    if (!turbineBladesGeo_) {
        turbineBladesGeo_ = BuildTurbineBladesGeometry(ui.factory);
    }
    if (!powerOffArcGeo_) {
        powerOffArcGeo_ = BuildPowerOffArcGeometry(ui.factory);
    }
    if (!cleanSparkleGeo_) {
        cleanSparkleGeo_ = BuildCleanSparkleGeometry(ui.factory);
    }

    if (ui.dw) {
        if (!fontHeader21Bold_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                21.0f, L"vi-VN", &fontHeader21Bold_);
        }
        if (!fontHeading15Bold_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                15.0f, L"vi-VN", &fontHeading15Bold_);
        }
        if (!fontBtn125Semi_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                12.5f, L"vi-VN", &fontBtn125Semi_);
        }
        if (!fontRamBold_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                13.0f, L"vi-VN", &fontRamBold_);
        }
        if (!fontRamPill105Bold_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                10.5f, L"vi-VN", &fontRamPill105Bold_);
        }
        if (!fontBadge105Semi_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                10.5f, L"vi-VN", &fontBadge105Semi_);
        }
        if (!fontBadge11Bold_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                10.5f, L"vi-VN", &fontBadge11Bold_);
        }
        if (!fontOrbSub95Semi_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                9.5f, L"vi-VN", &fontOrbSub95Semi_);
        }
        if (!fontOrbMain165Bold_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                16.5f, L"vi-VN", &fontOrbMain165Bold_);
        }
        if (!fontOrbMain145Bold_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                14.5f, L"vi-VN", &fontOrbMain145Bold_);
        }
        if (!fontTelemLabel10Semi_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                10.0f, L"vi-VN", &fontTelemLabel10Semi_);
        }
        if (!fontTelemVal155Bold_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                15.5f, L"vi-VN", &fontTelemVal155Bold_);
        }
        if (!fontLedOn115Semi_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                11.5f, L"vi-VN", &fontLedOn115Semi_);
        }
        if (!fontCardTitle125Semi_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                12.5f, L"vi-VN", &fontCardTitle125Semi_);
        }
        if (!fontSmallDesc11_) {
            ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY, nullptr,
                DWRITE_FONT_WEIGHT_REGULAR, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                11.0f, L"vi-VN", &fontSmallDesc11_);
        }
    }

    if (!resourcesReady_) {
        brCardBg_ = CreateLinearBrush(ui.rt, Theme::TURBO_PRO_CARD_TOP, Theme::TURBO_PRO_CARD_BOT);
        brPurgeBtn_ = CreateLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_TOP, Theme::TURBO_PURGE_ICE_BOT);
        brPurgeBtnHover_ = CreateLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_HOVER_TOP, Theme::TURBO_PURGE_ICE_HOVER_BOT);
        brHudHaloOff_ = CreateRadialBrush2(ui.rt, Theme::OD31_HALO_OFF_CENTER, Theme::OD31_HALO_OFF_EDGE);
        brHudHaloOn_ = CreateRadialBrush2(ui.rt, Theme::OD31_HALO_ON_CENTER, Theme::OD31_HALO_ON_EDGE);
        brBezel_ = CreateLinearBrush3(ui.rt, Theme::OD31_BEZEL_S0, Theme::OD31_BEZEL_S1, Theme::OD31_BEZEL_S2);
        brPlasmaOff_ = CreateLinearBrush(ui.rt, Theme::OD31_PLASMA_OFF_S0, Theme::OD31_PLASMA_OFF_S1);
        brPlasmaHover_ = CreateLinearBrush(ui.rt, Theme::OD31_PLASMA_HOV_S0, Theme::OD31_PLASMA_HOV_S1);
        brPlasmaOn_ = CreateLinearBrush(ui.rt, Theme::OD31_PLASMA_ON_S0, Theme::OD31_PLASMA_ON_S1);
        brCoreOff_ = CreateRadialBrush3(ui.rt, Theme::OD31_CORE_OFF_C0, Theme::OD31_CORE_OFF_C1, Theme::OD31_CORE_OFF_C2, kCoreRadius);
        brCoreHover_ = CreateRadialBrush3(ui.rt, Theme::OD31_CORE_HOV_C0, Theme::OD31_CORE_HOV_C1, Theme::OD31_CORE_HOV_C2, kCoreRadius);
        brCoreOn_ = CreateRadialBrush3(ui.rt, Theme::OD31_CORE_ON_C0, Theme::OD31_CORE_ON_C1, Theme::OD31_CORE_ON_C2, kCoreRadius);
        brCoreStop_ = CreateRadialBrush3(ui.rt, Theme::OD31_CORE_STOP_C0, Theme::OD31_CORE_STOP_C1, Theme::OD31_CORE_STOP_C2, kCoreRadius);
        brIconBoxOn_ = CreateLinearBrush(ui.rt, Theme::TURBO_ICONBOX_ON_TOP, Theme::TURBO_ICONBOX_ON_BOT);
        brToggleOn_ = CreateLinearBrush(ui.rt, Theme::TOGGLE_ON_TOP, Theme::TOGGLE_ON_DEEP_BOT);
        brToggleOnHover_ = CreateLinearBrush(ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
        resourcesReady_ = true;
    }

    RebuildTextLayoutsIfNeeded(ui);
}

void TurboView::RebuildTextLayoutsIfNeeded(const UiResources& ui) const noexcept {
    if (!textLayoutsDirty_ || !ui.dw) {
        return;
    }

    SafeRelease(layoutHeaderTitle_);
    SafeRelease(layoutPurgeLabel_);
    SafeRelease(layoutPurgingLabel_);
    SafeRelease(layoutRefreshLabel_);
    SafeRelease(layoutDeepBadge_);
    SafeRelease(layoutActiveCountBadge_);
    SafeRelease(layoutRamGb_);
    SafeRelease(layoutRamGapLabel_);
    SafeRelease(layoutLedStatus_);
    SafeRelease(layoutProcDeltaPill_);
    for (auto*& l : layoutTelemLabels_) {
        SafeRelease(l);
    }
    for (auto*& l : layoutTelemValues_) {
        SafeRelease(l);
    }
    for (auto*& l : layoutFeatTitles_) {
        SafeRelease(l);
    }
    for (auto*& l : layoutFeatDescs_) {
        SafeRelease(l);
    }
    for (auto*& l : layoutFeatPills_) {
        SafeRelease(l);
    }

    layoutHeaderTitle_ = CreateCachedLayout(
        ui.dw, L"Chế độ Overdrive", fontHeader21Bold_ ? fontHeader21Bold_ : ui.fontTitle,
        240.0f, 30.0f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    headerTitleWidth_ = 178.0f;
    if (layoutHeaderTitle_) {
        DWRITE_TEXT_METRICS tm{};
        if (SUCCEEDED(layoutHeaderTitle_->GetMetrics(&tm))) {
            headerTitleWidth_ = (std::clamp)(std::ceil(tm.widthIncludingTrailingWhitespace), 130.0f, 232.0f);
        }
    }

    IDWriteTextFormat* btnFmt = fontBtn125Semi_ ? fontBtn125Semi_ : ui.fontSmall;
    auto buildBtnLabel = [&](std::wstring_view txt, float fallbackW, IDWriteTextLayout*& outLayout, float& outW) {
        outLayout = CreateCachedLayout(
            ui.dw, txt, btnFmt,
            120.0f, 24.0f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        outW = fallbackW;
        if (outLayout) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(outLayout->GetMetrics(&tm))) {
                outW = (std::min)(112.0f, std::ceil(tm.widthIncludingTrailingWhitespace));
            }
        }
    };
    buildBtnLabel(L"Dọn RAM ngay", 88.0f, layoutPurgeLabel_, purgeLabelWidth_);
    buildBtnLabel(L"Đang dọn...", 74.0f, layoutPurgingLabel_, purgingLabelWidth_);
    buildBtnLabel(L"Làm mới", 54.0f, layoutRefreshLabel_, refreshLabelWidth_);

    float deepBadgeW = 104.0f;
    if (ui.fontBadge) {
        IDWriteTextLayout* measureBadge = CreateCachedLayout(
            ui.dw, kDeepBoostBadgeText, ui.fontBadge,
            180.0f, 24.0f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (measureBadge) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(measureBadge->GetMetrics(&tm))) {
                deepBadgeW = (std::clamp)(std::ceil(tm.widthIncludingTrailingWhitespace) + 18.0f, 92.0f, 152.0f);
            }
            measureBadge->Release();
        }
    }
    deepBadgeWidth_ = deepBadgeW;
    layoutDeepBadge_ = CreateCachedLayout(
        ui.dw, kDeepBoostBadgeText, ui.fontBadge,
        deepBadgeW, 24.0f, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    float activeBadgeW = 64.0f;
    if (ui.fontBadge && !activeCountBadgeText_.empty()) {
        IDWriteTextLayout* measureAct = CreateCachedLayout(
            ui.dw, activeCountBadgeText_, ui.fontBadge,
            120.0f, 24.0f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (measureAct) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(measureAct->GetMetrics(&tm))) {
                activeBadgeW = (std::clamp)(std::ceil(tm.widthIncludingTrailingWhitespace) + 18.0f, 56.0f, 96.0f);
            }
            measureAct->Release();
        }
    }
    activeCountBadgeWidth_ = activeBadgeW;
    layoutActiveCountBadge_ = CreateCachedLayout(
        ui.dw, activeCountBadgeText_, ui.fontBadge,
        activeBadgeW, 24.0f, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    layoutRamGb_ = CreateCachedLayout(
        ui.dw, ramGbText_, fontRamBold_ ? fontRamBold_ : ui.fontCardTitle,
        150.0f, 22.0f, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    IDWriteTextFormat* ramPillFmt = fontRamPill105Bold_ ? fontRamPill105Bold_ : ui.fontBadge;
    float ramPillW = 66.0f;
    if (ramPillFmt && !ramGapLabelText_.empty()) {
        IDWriteTextLayout* measureGap = CreateCachedLayout(
            ui.dw, ramGapLabelText_, ramPillFmt,
            100.0f, 20.0f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (measureGap) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(measureGap->GetMetrics(&tm))) {
                ramPillW = (std::clamp)(std::ceil(tm.widthIncludingTrailingWhitespace) + 16.0f, 58.0f, 84.0f);
            }
            measureGap->Release();
        }
    }
    ramGapPillWidth_ = ramPillW;
    layoutRamGapLabel_ = CreateCachedLayout(
        ui.dw, ramGapLabelText_, ramPillFmt,
        ramPillW, 20.0f, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    const float leftW = (std::max)(340.0f, cachedLeftCardW_);
    const float rightW = (std::max)(480.0f, cachedRightCardW_);
    const float ledMaxW = (std::max)(220.0f, leftW - 50.0f);

    IDWriteTextFormat* ledFmt = status_.active
        ? (fontLedOn115Semi_ ? fontLedOn115Semi_ : ui.fontSmall)
        : (fontSmallDesc11_ ? fontSmallDesc11_ : ui.fontSmall);
    layoutLedStatus_ = CreateCachedLayout(
        ui.dw, ledStatusText_, ledFmt,
        ledMaxW, 32.0f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    if (layoutLedStatus_) {
        layoutLedStatus_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    }
    float ledW = 200.0f;
    float ledH = 18.0f;
    if (layoutLedStatus_) {
        DWRITE_TEXT_METRICS tm{};
        if (SUCCEEDED(layoutLedStatus_->GetMetrics(&tm))) {
            ledW = (std::min)(ledMaxW, std::ceil(tm.widthIncludingTrailingWhitespace));
            ledH = (std::min)(32.0f, std::ceil(tm.height));
        }
    }
    ledStatusWidth_ = ledW;
    ledStatusHeight_ = ledH;

    IDWriteTextFormat* telemLblFmt = fontTelemLabel10Semi_ ? fontTelemLabel10Semi_ : ui.fontBadge;
    IDWriteTextFormat* telemValFmt = fontTelemVal155Bold_ ? fontTelemVal155Bold_ : ui.fontHeading;
    const float telemCellW = (leftW - 36.0f) * 0.5f;

    // Optional emerald-green process-delta pill beside TIẾN TRÌNH value when Overdrive is active
    procDeltaPillWidth_ = 0.0f;
    if (!procDeltaPillText_.empty()) {
        IDWriteTextFormat* deltaFmt = fontOrbSub95Semi_ ? fontOrbSub95Semi_ : ui.fontBadge;
        if (deltaFmt) {
            float dW = 72.0f;
            IDWriteTextLayout* measureD = CreateCachedLayout(
                ui.dw, procDeltaPillText_, deltaFmt,
                120.0f, 18.0f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            if (measureD) {
                DWRITE_TEXT_METRICS tm{};
                if (SUCCEEDED(measureD->GetMetrics(&tm))) {
                    dW = (std::clamp)(std::ceil(tm.widthIncludingTrailingWhitespace) + 12.0f, 58.0f, (std::max)(64.0f, telemCellW - 58.0f));
                }
                measureD->Release();
            }
            procDeltaPillWidth_ = dW;
            layoutProcDeltaPill_ = CreateCachedLayout(
                ui.dw, procDeltaPillText_, deltaFmt,
                dW, 18.0f, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }

    procValWidth_ = 36.0f;
    for (size_t i = 0; i < static_cast<size_t>(kTelemCellCount); ++i) {
        layoutTelemLabels_[i] = CreateCachedLayout(
            ui.dw, telemLabels_[i], telemLblFmt,
            telemCellW - 22.0f, 15.0f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        float lblW = 54.0f;
        if (layoutTelemLabels_[i]) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(layoutTelemLabels_[i]->GetMetrics(&tm))) {
                lblW = (std::min)(telemCellW - 22.0f, std::ceil(tm.widthIncludingTrailingWhitespace));
            }
        }
        telemLabelWidths_[i] = lblW;

        if (i == 3u && !procDeltaPillText_.empty() && procDeltaPillWidth_ > 10.0f) {
            const float availNumW = (std::max)(30.0f, telemCellW - procDeltaPillWidth_ - 18.0f);
            layoutTelemValues_[i] = CreateCachedLayout(
                ui.dw, telemValues_[i], telemValFmt,
                availNumW, 22.0f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            if (layoutTelemValues_[i]) {
                DWRITE_TEXT_METRICS tm{};
                if (SUCCEEDED(layoutTelemValues_[i]->GetMetrics(&tm))) {
                    procValWidth_ = (std::min)(availNumW, std::ceil(tm.widthIncludingTrailingWhitespace));
                }
            }
        } else {
            layoutTelemValues_[i] = CreateCachedLayout(
                ui.dw, telemValues_[i], telemValFmt,
                telemCellW - 12.0f, 22.0f, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }

    // 2x6 Right Grid Module Cards (reserves slim scrollbar lane cleanly)
    const float modCardW = (std::max)(210.0f, ((rightW - 32.0f - kScrollbarLaneW) - kGridGapX) * 0.5f);
    const float maxTitleW = (std::max)(80.0f, modCardW - 67.0f - 12.0f - kToggleW - 8.0f);
    const float maxDescW = (std::max)(140.0f, modCardW - 14.0f - 12.0f);
    IDWriteTextFormat* titleFmt = fontCardTitle125Semi_ ? fontCardTitle125Semi_ : ui.fontCardTitle;
    IDWriteTextFormat* descFmt = fontSmallDesc11_ ? fontSmallDesc11_ : ui.fontSmall;
    IDWriteTextFormat* pillFmt = fontBadge105Semi_ ? fontBadge105Semi_ : ui.fontBadge;

    for (size_t i = 0; i < static_cast<size_t>(kFeatureCount); ++i) {
        float pillW = 68.0f;
        if (pillFmt && !featPillTexts_[i].empty()) {
            IDWriteTextLayout* measureL = CreateCachedLayout(
                ui.dw, featPillTexts_[i], pillFmt,
                160.0f, 20.0f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            if (measureL) {
                DWRITE_TEXT_METRICS tm{};
                if (SUCCEEDED(measureL->GetMetrics(&tm))) {
                    pillW = (std::clamp)(std::ceil(tm.widthIncludingTrailingWhitespace) + 16.0f, 52.0f, 148.0f);
                }
                measureL->Release();
            }
        }
        featPillWidths_[i] = pillW;

        layoutFeatPills_[i] = CreateCachedLayout(
            ui.dw, featPillTexts_[i], pillFmt,
            pillW, 20.0f, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        layoutFeatTitles_[i] = CreateCachedLayout(
            ui.dw, kModuleTitles[i], titleFmt,
            maxTitleW, 20.0f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        layoutFeatDescs_[i] = CreateCachedLayout(
            ui.dw, kModuleDescs[i], descFmt,
            maxDescW, 17.0f, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    textLayoutsDirty_ = false;
}

void TurboView::ReleaseTextLayouts() noexcept {
    SafeRelease(layoutHeaderTitle_);
    SafeRelease(layoutPurgeLabel_);
    SafeRelease(layoutPurgingLabel_);
    SafeRelease(layoutRefreshLabel_);
    SafeRelease(layoutDeepBadge_);
    SafeRelease(layoutActiveCountBadge_);
    SafeRelease(layoutRamGb_);
    SafeRelease(layoutRamGapLabel_);
    SafeRelease(layoutLedStatus_);
    SafeRelease(layoutProcDeltaPill_);
    for (auto*& l : layoutTelemLabels_) {
        SafeRelease(l);
    }
    for (auto*& l : layoutTelemValues_) {
        SafeRelease(l);
    }
    for (auto*& l : layoutFeatTitles_) {
        SafeRelease(l);
    }
    for (auto*& l : layoutFeatDescs_) {
        SafeRelease(l);
    }
    for (auto*& l : layoutFeatPills_) {
        SafeRelease(l);
    }
    textLayoutsDirty_ = true;
}

void TurboView::ReleaseCachedResources() noexcept {
    ReleaseTextLayouts();
    SafeRelease(roundStrokeStyle_);
    SafeRelease(hudDashStrokeStyle_);
    SafeRelease(sightTicksGeo_);
    SafeRelease(chronoMajorTicksGeo_);
    SafeRelease(chronoMinorTicksGeo_);
    SafeRelease(ramTrackArcGeo_);
    SafeRelease(ramGrooveRimGeo_);
    SafeRelease(outerOrbit3ArcGeo_);
    SafeRelease(innerOrbit3ArcGeo_);
    SafeRelease(turbineHexFrameGeo_);
    SafeRelease(turbineBladesGeo_);
    SafeRelease(powerOffArcGeo_);
    SafeRelease(cleanSparkleGeo_);

    SafeRelease(fontHeader21Bold_);
    SafeRelease(fontHeading15Bold_);
    SafeRelease(fontBtn125Semi_);
    SafeRelease(fontRamBold_);
    SafeRelease(fontRamPill105Bold_);
    SafeRelease(fontBadge105Semi_);
    SafeRelease(fontBadge11Bold_);
    SafeRelease(fontOrbSub95Semi_);
    SafeRelease(fontOrbMain165Bold_);
    SafeRelease(fontOrbMain145Bold_);
    SafeRelease(fontTelemLabel10Semi_);
    SafeRelease(fontTelemVal155Bold_);
    SafeRelease(fontLedOn115Semi_);
    SafeRelease(fontCardTitle125Semi_);
    SafeRelease(fontSmallDesc11_);

    SafeRelease(brCardBg_);
    SafeRelease(brPurgeBtn_);
    SafeRelease(brPurgeBtnHover_);
    SafeRelease(brHudHaloOff_);
    SafeRelease(brHudHaloOn_);
    SafeRelease(brBezel_);
    SafeRelease(brPlasmaOff_);
    SafeRelease(brPlasmaHover_);
    SafeRelease(brPlasmaOn_);
    SafeRelease(brCoreOff_);
    SafeRelease(brCoreHover_);
    SafeRelease(brCoreOn_);
    SafeRelease(brCoreStop_);
    SafeRelease(brIconBoxOn_);
    SafeRelease(brToggleOn_);
    SafeRelease(brToggleOnHover_);
    resourcesReady_ = false;
}

TurboView::LayoutMetrics TurboView::ComputeLayout(const D2D1_RECT_F& bounds) const noexcept {
    LayoutMetrics m{};
    const float extraPadX = (bounds.left < kMarginX) ? (kMarginX - bounds.left) : 0.0f;
    const float x0 = bounds.left + extraPadX;
    const float x1 = (std::max)(x0 + 660.0f, bounds.right - extraPadX);
    const float innerW = x1 - x0;
    const float y0 = bounds.top;

    // 1. Top Header Row
    m.headerRect = D2D1::RectF(x0, y0, x1, y0 + kHeaderHeight);
    {
        const float btnH = 36.0f;
        const float btnTop = y0 + (kHeaderHeight - btnH) * 0.5f;
        const float refreshW = 104.0f;
        const float purgeW = 142.0f;
        m.refreshBtn = D2D1::RectF(x1 - refreshW, btnTop, x1, btnTop + btnH);
        m.purgeRamBtn = D2D1::RectF(m.refreshBtn.left - 10.0f - purgeW, btnTop, m.refreshBtn.left - 10.0f, btnTop + btnH);
    }

    // 2. Dynamic 2-Column Body (clears raised 8-tab BottomDock cleanly at 780px and smaller screens)
    const float bodyTop = m.headerRect.bottom + kBodyTopGap;
    const float bodyBottom = (std::max)(bodyTop + 380.0f, bounds.bottom - kViewportBottomMargin);

    // Left Column (w = 408px at 1260px, clamped [360..420]): Lõi Overdrive
    const float leftW = (std::clamp)(std::floor(innerW * kLeftColRatio), kLeftColMinW, kLeftColMaxW);
    const float lx0 = x0;
    const float lx1 = (std::min)(x1 - 300.0f, lx0 + leftW);
    m.leftCard = D2D1::RectF(lx0, bodyTop, lx1, bodyBottom);
    m.leftDividerY = m.leftCard.top + kCardHeaderH;

    // Bottom 2x2 Real Telemetry Grid (h = 96px) + Minimal Bottom Status LED Line (2-line safe)
    {
        const float sx0 = m.leftCard.left + 18.0f;
        const float sx1 = m.leftCard.right - 18.0f;
        const float ledBottom = m.leftCard.bottom - 12.0f;
        const float ledTop = ledBottom - 32.0f;
        const float gridBottom = ledTop - 8.0f;
        const float gridH = (bodyBottom - bodyTop >= 520.0f) ? 96.0f : 86.0f;
        const float gridTop = gridBottom - gridH;
        m.telemGrid = D2D1::RectF(sx0, gridTop, sx1, gridBottom);
        m.ledStatusRect = D2D1::RectF(sx0, ledTop, sx1, ledBottom);

        // Obsidian-Chrome Reactor Core centered cleanly between header divider and 2x2 LED telemetry grid
        const float chamberH = (std::max)(180.0f, gridTop - m.leftDividerY);
        const float chamberW = (std::max)(220.0f, (m.leftCard.right - m.leftCard.left) - 24.0f);
        const float fitDim = (std::min)(chamberH - 10.0f, chamberW);
        m.gaugeScale = (std::clamp)(fitDim / 278.0f, 0.74f, 1.0f);
        m.gaugeCenter = D2D1::Point2F(
            (m.leftCard.left + m.leftCard.right) * 0.5f,
            (m.leftDividerY + gridTop) * 0.5f);
    }

    // Right Column (w = innerW - leftW - 14px): Mô-đun Tối ưu Sâu (2x6 Scrollable Grid)
    const float rx0 = lx1 + kColGap;
    const float rx1 = (std::max)(rx0 + 300.0f, x1);
    m.rightCard = D2D1::RectF(rx0, bodyTop, rx1, bodyBottom);
    m.rightDividerY = m.rightCard.top + kCardHeaderH;

    const float rHdrCy = (m.rightCard.top + m.rightDividerY) * 0.5f;
    m.resetDefaultsBtn = D2D1::RectF(
        m.rightCard.right - 16.0f - kResetBtnW,
        rHdrCy - 12.0f,
        m.rightCard.right - 16.0f,
        rHdrCy + 12.0f);

    // 2 Columns x 6 Rows Scrollable Module Grid (stops strictly above Floating Bottom Dock!)
    {
        m.rightScrollViewport = D2D1::RectF(
            m.rightCard.left + 1.0f,
            m.rightDividerY + 1.0f,
            m.rightCard.right - 1.0f,
            m.rightCard.bottom - 1.0f);

        const float padLeft = 16.0f;
        const float padRight = 16.0f + kScrollbarLaneW;
        const float padTop = 12.0f;
        const float padBottom = 16.0f;
        const float gx0 = m.rightCard.left + padLeft;
        const float gx1 = (std::max)(gx0 + 260.0f, m.rightCard.right - padRight);
        const float cardW = ((gx1 - gx0) - kGridGapX) * 0.5f;

        const float viewportH = (std::max)(180.0f, m.rightScrollViewport.bottom - m.rightScrollViewport.top);
        constexpr int kRows = 6;
        const float fitH = std::floor(
            (viewportH - padTop - padBottom - static_cast<float>(kRows - 1) * kGridGapY) / static_cast<float>(kRows));
        const float cardH = (std::clamp)(fitH, 82.0f, 94.0f);
        const float totalGridH = static_cast<float>(kRows) * cardH + static_cast<float>(kRows - 1) * kGridGapY;
        m.rightContentH = padTop + totalGridH + padBottom;
        m.rightMaxScroll = (std::max)(0.0f, m.rightContentH - viewportH);

        const float scrollY = (std::clamp)(scroll_.CurrentY(), 0.0f, m.rightMaxScroll);
        const float gridTop = (m.rightMaxScroll <= 0.5f)
            ? (m.rightScrollViewport.top + (viewportH - totalGridH) * 0.5f)
            : (m.rightScrollViewport.top + padTop - scrollY);

        for (int i = 0; i < kFeatureCount; ++i) {
            const int row = i / 2;
            const int col = i % 2;
            const float left = gx0 + static_cast<float>(col) * (cardW + kGridGapX);
            const float top = gridTop + static_cast<float>(row) * (cardH + kGridGapY);
            const D2D1_RECT_F fc = D2D1::RectF(left, top, left + cardW, top + cardH);
            m.featureCards[static_cast<size_t>(i)] = fc;

            const float row1Top = fc.top + ((cardH >= 82.0f) ? 9.0f : 6.0f);
            const float icoSize = (cardH >= 82.0f) ? 26.0f : 24.0f;
            const float row1Cy = row1Top + icoSize * 0.5f;
            m.featureToggles[static_cast<size_t>(i)] = D2D1::RectF(
                fc.right - 12.0f - kToggleW,
                row1Cy - kToggleH * 0.5f,
                fc.right - 12.0f,
                row1Cy + kToggleH * 0.5f);
        }

        // Ultra-slim scrollbar lane on right inner edge of RightCard when scrollable
        if (m.rightMaxScroll > 0.5f) {
            const float trackTop = m.rightScrollViewport.top + 8.0f;
            const float trackBot = (std::max)(trackTop + 40.0f, m.rightScrollViewport.bottom - 10.0f);
            const float trackRight = m.rightCard.right - 6.0f;
            const float trackLeft = trackRight - kScrollbarWidth;
            m.scrollTrackRect = D2D1::RectF(trackLeft, trackTop, trackRight, trackBot);

            const float trackH = trackBot - trackTop;
            const float visibleRatio = (std::clamp)(viewportH / (std::max)(1.0f, m.rightContentH), 0.18f, 1.0f);
            const float thumbH = (std::max)(34.0f, trackH * visibleRatio);
            const float scrollRatio = (std::clamp)(scrollY / m.rightMaxScroll, 0.0f, 1.0f);
            const float thumbTop = trackTop + (trackH - thumbH) * scrollRatio;
            m.scrollThumbRect = D2D1::RectF(trackLeft, thumbTop, trackRight, thumbTop + thumbH);
        }
    }

    return m;
}

TurboView::HitResult TurboView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (!busy_) {
        if (!purgingRam_ && draw::PointInRect(x, y, m.purgeRamBtn)) {
            return {HitKind::BtnPurgeRam, 0};
        }
        if (draw::PointInRect(x, y, m.refreshBtn)) {
            return {HitKind::BtnRefreshMetrics, 0};
        }
        if (!status_.active && draw::PointInRect(x, y, m.resetDefaultsBtn)) {
            return {HitKind::BtnResetDefaults, 0};
        }

        // Euclidean circular hit-test on Machined Circular Core Button (scaled with m.gaugeScale)
        const float dx = x - m.gaugeCenter.x;
        const float dy = y - m.gaugeCenter.y;
        const float hitR = kCoreHitRadius * m.gaugeScale;
        if ((dx * dx + dy * dy) <= (hitR * hitR)) {
            return {HitKind::GaugeCenterOrb, 0};
        }
    }

    if (m.rightMaxScroll > 0.5f) {
        const D2D1_RECT_F hitThumb = D2D1::RectF(
            m.scrollThumbRect.left - 5.0f,
            m.scrollThumbRect.top,
            m.scrollThumbRect.right + 4.0f,
            m.scrollThumbRect.bottom);
        if (draw::PointInRect(x, y, hitThumb)) {
            return {HitKind::ScrollbarThumb, 0};
        }
        const D2D1_RECT_F hitTrack = D2D1::RectF(
            m.scrollTrackRect.left - 5.0f,
            m.scrollTrackRect.top,
            m.scrollTrackRect.right + 4.0f,
            m.scrollTrackRect.bottom);
        if (draw::PointInRect(x, y, hitTrack)) {
            return {HitKind::ScrollbarTrack, 0};
        }
    }

    if (draw::PointInRect(x, y, m.rightScrollViewport)) {
        for (int i = 0; i < kFeatureCount; ++i) {
            if (IsFeatureCardInteractive(i) && draw::PointInRect(x, y, m.featureCards[static_cast<size_t>(i)])) {
                return {HitKind::FeatureCard, i};
            }
        }
    }

    return {};
}

void TurboView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    const LayoutMetrics preM = ComputeLayout(bounds);
    scroll_.SetMaxScroll(preM.rightMaxScroll);
    const LayoutMetrics m = ComputeLayout(bounds);

    const float leftW = m.leftCard.right - m.leftCard.left;
    const float rightW = m.rightCard.right - m.rightCard.left;
    if (std::fabs(leftW - cachedLeftCardW_) > 0.5f || std::fabs(rightW - cachedRightCardW_) > 0.5f) {
        cachedLeftCardW_ = leftW;
        cachedRightCardW_ = rightW;
        textLayoutsDirty_ = true;
    }

    EnsureCachedResources(ui);

    ui.rt->PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_ALIASED);

    RenderHeader(ui, m);
    RenderLeftCard(ui, m);
    RenderRightCard(ui, m);

    ui.rt->PopAxisAlignedClip();
}

void TurboView::RenderHeader(const UiResources& ui, const LayoutMetrics& m) const {
    const float x0 = m.headerRect.left;
    const float y0 = m.headerRect.top;
    const float leftMax = (std::max)(x0 + 220.0f, m.purgeRamBtn.left - 16.0f);

    // Bold 21px Title (cached layout)
    const D2D1_COLOR_F titleCol = draw::ApplyContentAlpha(ui, Theme::TITLE_GENZ);
    if (layoutHeaderTitle_ && titleCol.a > 0.001f) {
        ui.brush->SetColor(titleCol);
        ui.rt->DrawTextLayout(D2D1::Point2F(x0, y0 - 2.0f), layoutHeaderTitle_, ui.brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    // Status pill right beside title ("Sẵn sàng" / "Đang bật" / "Đang xử lý...")
    const bool isOn = status_.active;
    const std::wstring_view pillLbl = busy_
        ? L"Đang xử lý..."
        : (isOn ? L"Đang bật" : L"Sẵn sàng");
    const float pillW = busy_ ? 106.0f : (isOn ? 88.0f : 86.0f);
    const float pillX = x0 + headerTitleWidth_ + 12.0f;
    if (pillX + pillW <= leftMax) {
        const D2D1_RECT_F pillR = D2D1::RectF(pillX, y0 + 2.0f, pillX + pillW, y0 + 26.0f);
        const D2D1_COLOR_F pillBg = busy_ ? Theme::HEADER_PILL_BG : Theme::TURBO_ON_PILL_BG;
        const D2D1_COLOR_F pillBd = busy_ ? Theme::TURBO_HEADER_PILL_BORDER : Theme::TURBO_BANNER_BORDER;
        const D2D1_COLOR_F dotHalo = busy_ ? Theme::WithAlpha(Theme::OD31_RAM_OFF_S0, 0.20f) : Theme::TURBO_DOT_HALO;
        const D2D1_COLOR_F dotCol = busy_
            ? Theme::OD31_RAM_OFF_S0
            : (isOn ? Theme::TURBO_DOT_ACTIVE : Theme::TURBO_DOT_READY);
        const D2D1_COLOR_F pillFg = busy_ ? Theme::HEADER_PILL_TEXT : Theme::STATUS_OK;

        draw::FillRoundRect(ui, pillR, 12.0f, pillBg);
        draw::DrawRoundRect(ui, pillR, 12.0f, pillBd, 1.0f);
        const float dcx = pillR.left + 13.0f;
        const float dcy = (pillR.top + pillR.bottom) * 0.5f;
        draw::FillCircle(ui, dcx, dcy, 5.5f, dotHalo);
        draw::FillCircle(ui, dcx, dcy, 3.2f, dotCol);
        draw::DrawTextClipped(
            ui, pillLbl, ui.fontBadge,
            D2D1::RectF(pillR.left + 21.0f, pillR.top, pillR.right - 6.0f, pillR.bottom),
            pillFg,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Concise subtitle
    const std::wstring_view sub = busy_
        ? L"Đang kích hoạt lõi Overdrive và tối ưu sâu 12 mô-đun hệ thống..."
        : (isOn
            ? L"Hệ thống đang vận hành ở chế độ Overdrive cực đại, sẵn sàng chiến game và giả lập."
            : L"Giải phóng RAM, tạm dừng dịch vụ nền thừa và đẩy hiệu năng hệ thống lên mức cực đại.");
    draw::DrawTextClipped(
        ui, sub, ui.fontSmall,
        D2D1::RectF(x0, y0 + 29.0f, leftMax, m.headerRect.bottom + 2.0f),
        Theme::HEADER_SUBTITLE,
        DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Right Button 1: Dọn RAM ngay (Tactile Ice-Blue + cached 15x15 Clean Sparkle, ZERO lightning!)
    {
        const D2D1_RECT_F& r = m.purgeRamBtn;
        const bool hov = !busy_ && !purgingRam_ && (hover_.kind == HitKind::BtnPurgeRam);
        const bool prs = !busy_ && !purgingRam_ && (pressed_.kind == HitKind::BtnPurgeRam);

        D2D1_COLOR_F iconCol = Theme::TURBO_PURGE_ICE_ICON;
        D2D1_COLOR_F textCol = Theme::TURBO_PURGE_ICE_TEXT;

        if (purgingRam_) {
            FillRoundRectVertCached(ui, brPurgeBtn_, r, 11.0f, Theme::TURBO_PURGE_ICE_TOP);
            draw::DrawRoundRect(ui, r, 11.0f, Theme::TURBO_PURGE_ICE_BORDER, 1.2f);
            draw::DrawLine(ui, r.left + 11.0f, r.top + 1.0f, r.right - 11.0f, r.top + 1.0f, Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
            iconCol = Theme::WithAlpha(Theme::TURBO_PURGE_ICE_ICON, 0.68f);
            textCol = Theme::WithAlpha(Theme::TURBO_PURGE_ICE_TEXT, 0.68f);
        } else if (busy_) {
            draw::FillRoundRect(ui, r, 11.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, r, 11.0f, Theme::BORDER_DEFAULT, 1.2f);
            iconCol = Theme::TEXT_MUTED;
            textCol = Theme::TEXT_MUTED;
        } else if (prs) {
            draw::FillRoundRect(ui, r, 11.0f, Theme::TURBO_PURGE_ICE_PRESSED_BG);
            draw::DrawRoundRect(ui, r, 11.0f, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.2f);
            iconCol = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
            textCol = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
        } else if (hov) {
            FillRoundRectVertCached(ui, brPurgeBtnHover_, r, 11.0f, Theme::TURBO_PURGE_ICE_HOVER_TOP);
            draw::DrawRoundRect(ui, r, 11.0f, Theme::TURBO_PURGE_ICE_HOVER_BORDER, 1.2f);
            draw::DrawLine(ui, r.left + 11.0f, r.top + 1.0f, r.right - 11.0f, r.top + 1.0f, Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
            iconCol = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
            textCol = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
        } else {
            FillRoundRectVertCached(ui, brPurgeBtn_, r, 11.0f, Theme::TURBO_PURGE_ICE_TOP);
            draw::DrawRoundRect(ui, r, 11.0f, Theme::TURBO_PURGE_ICE_BORDER, 1.2f);
            draw::DrawLine(ui, r.left + 11.0f, r.top + 1.0f, r.right - 11.0f, r.top + 1.0f, Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
        }

        const float lblW = purgingRam_ ? purgingLabelWidth_ : purgeLabelWidth_;
        IDWriteTextLayout* lblLayout = purgingRam_ ? layoutPurgingLabel_ : layoutPurgeLabel_;
        const float contentW = 15.0f + 6.0f + lblW;
        const float startX = (std::max)(r.left + 10.0f, (r.left + r.right - contentW) * 0.5f);
        const float cy = (r.top + r.bottom) * 0.5f;

        if (cleanSparkleGeo_) {
            const D2D1_COLOR_F effIco = draw::ApplyContentAlpha(ui, iconCol);
            if (effIco.a > 0.001f) {
                D2D1_MATRIX_3X2_F savedXf{};
                ui.rt->GetTransform(&savedXf);
                ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(startX + 7.5f, cy) * savedXf);
                ui.brush->SetColor(effIco);
                ui.rt->DrawGeometry(cleanSparkleGeo_, ui.brush, 1.6f, roundStrokeStyle_);
                ui.rt->SetTransform(savedXf);
            }
        }
        const D2D1_COLOR_F effTxt = draw::ApplyContentAlpha(ui, textCol);
        if (lblLayout && effTxt.a > 0.001f) {
            ui.brush->SetColor(effTxt);
            ui.rt->DrawTextLayout(
                D2D1::Point2F(startX + 21.0f, cy - 12.0f),
                lblLayout,
                ui.brush,
                D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    }

    // Right Button 2: Làm mới
    {
        const D2D1_RECT_F& r = m.refreshBtn;
        const bool hov = !busy_ && (hover_.kind == HitKind::BtnRefreshMetrics);
        const bool prs = !busy_ && (pressed_.kind == HitKind::BtnRefreshMetrics);
        const D2D1_COLOR_F bg = (busy_ || prs)
            ? Theme::BG_SURFACE_SUBTLE
            : (hov ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD);
        const D2D1_COLOR_F bd = (hov || prs) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT;
        const D2D1_COLOR_F fg = busy_ ? Theme::TEXT_MUTED : Theme::TURBO_REFRESH_TEXT;
        draw::FillRoundRect(ui, r, 11.0f, bg);
        draw::DrawRoundRect(ui, r, 11.0f, bd, 1.2f);

        const float contentW = 14.0f + 6.0f + refreshLabelWidth_;
        const float startX = (std::max)(r.left + 10.0f, (r.left + r.right - contentW) * 0.5f);
        const float cy = (r.top + r.bottom) * 0.5f;
        const D2D1_RECT_F icoR = D2D1::RectF(startX, cy - 7.0f, startX + 14.0f, cy + 7.0f);
        DrawRefreshArrowMini(ui, icoR, fg, roundStrokeStyle_);

        const D2D1_COLOR_F effFg = draw::ApplyContentAlpha(ui, fg);
        if (layoutRefreshLabel_ && effFg.a > 0.001f) {
            ui.brush->SetColor(effFg);
            ui.rt->DrawTextLayout(
                D2D1::Point2F(startX + 20.0f, cy - 12.0f),
                layoutRefreshLabel_,
                ui.brush,
                D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    }
}

void TurboView::RenderLeftCard(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& card = m.leftCard;
    const bool isOn = status_.active;
    DrawSoftElevatedCardShadow(ui, card, kCardRadius);
    FillRoundRectVertCached(ui, brCardBg_, card, kCardRadius, Theme::TURBO_PRO_CARD_TOP);
    draw::DrawRoundRect(
        ui, card, kCardRadius,
        isOn ? Theme::TURBO_CARD_ACTIVE_BORDER : Theme::BORDER_DEFAULT,
        isOn ? 1.2f : 1.0f);
    DrawCardTopHighlight(ui, card, kCardRadius);

    // Clean Single-Row Card Header: Left "Lõi Overdrive" | Right "X.X / Y.Y GB"
    const float hdrCy = (card.top + m.leftDividerY) * 0.5f;
    IDWriteTextFormat* hdrFmt = fontHeading15Bold_ ? fontHeading15Bold_ : ui.fontHeading;
    draw::DrawTextClipped(
        ui, L"Lõi Overdrive", hdrFmt,
        D2D1::RectF(card.left + kCardPad, card.top, card.right - kCardPad - 130.0f, m.leftDividerY),
        Theme::TITLE_GENZ,
        DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    const D2D1_COLOR_F ramGbCol = draw::ApplyContentAlpha(ui, Theme::TITLE_GENZ);
    if (layoutRamGb_ && ramGbCol.a > 0.001f) {
        ui.brush->SetColor(ramGbCol);
        ui.rt->DrawTextLayout(
            D2D1::Point2F(card.right - kCardPad - 150.0f, hdrCy - 11.0f),
            layoutRamGb_,
            ui.brush,
            D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    draw::DrawLine(
        ui, card.left + 1.0f, m.leftDividerY, card.right - 1.0f, m.leftDividerY,
        Theme::TURBO_DIVIDER, 1.0f);

    // 6-Layer Concentric Obsidian-Chrome Reactor Core
    RenderGauge(ui, m);

    // 2x2 Real LED Telemetry Grid (RAM TRỐNG | ĐỘ TRỄ / XUNG CPU | TIẾN TRÌNH)
    {
        const D2D1_RECT_F& gr = m.telemGrid;
        draw::FillRoundRect(ui, gr, 12.0f, Theme::OD31_TELEM_BG);
        draw::DrawRoundRect(ui, gr, 12.0f, Theme::OD31_TELEM_BORDER, 1.0f);

        const float midX = (gr.left + gr.right) * 0.5f;
        const float midY = (gr.top + gr.bottom) * 0.5f;
        draw::DrawLine(ui, midX, gr.top + 8.0f, midX, gr.bottom - 8.0f, Theme::TURBO_STRIP_DIVIDER, 1.0f);
        draw::DrawLine(ui, gr.left + 10.0f, midY, gr.right - 10.0f, midY, Theme::TURBO_STRIP_DIVIDER, 1.0f);

        const D2D1_COLOR_F lblCol = draw::ApplyContentAlpha(ui, Theme::TURBO_TELEM_LABEL);
        const std::array<D2D1_COLOR_F, kTelemCellCount> ledCols = {
            Theme::OD31_LED_RAM,
            Theme::OD31_LED_PING,
            Theme::OD31_LED_CPU,
            Theme::OD31_LED_PROC
        };
        const std::array<D2D1_COLOR_F, kTelemCellCount> valCols = {
            Theme::TURBO_STRIP_VAL_RAM,
            Theme::TURBO_STRIP_VAL_PING,
            Theme::TURBO_STRIP_VAL_CORE,
            Theme::TITLE_GENZ
        };

        const float cellW = (gr.right - gr.left) * 0.5f;
        const float cellH = (gr.bottom - gr.top) * 0.5f;
        for (int i = 0; i < kTelemCellCount; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const int row = i / 2;
            const int col = i % 2;
            const float cLeft = gr.left + static_cast<float>(col) * cellW;
            const float cTop = gr.top + static_cast<float>(row) * cellH;
            const float cCx = cLeft + cellW * 0.5f;
            const float cCy = cTop + cellH * 0.5f;

            // Inline r=2.5px colored LED dot + 5px gap + label, centered cleanly as a group
            const float lblW = (telemLabelWidths_[idx] > 10.0f) ? telemLabelWidths_[idx] : 54.0f;
            const float groupW = 5.0f + 5.0f + lblW;
            const float startX = (std::max)(cLeft + 6.0f, cCx - groupW * 0.5f);
            const float lblTop = cCy - 18.0f;

            draw::FillCircle(ui, startX + 2.5f, lblTop + 7.5f, 2.5f, ledCols[idx]);
            if (layoutTelemLabels_[idx] && lblCol.a > 0.001f) {
                ui.brush->SetColor(lblCol);
                ui.rt->DrawTextLayout(
                    D2D1::Point2F(startX + 10.0f, lblTop),
                    layoutTelemLabels_[idx],
                    ui.brush,
                    D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            const D2D1_COLOR_F vCol = draw::ApplyContentAlpha(ui, valCols[idx]);
            if (i == 3 && !procDeltaPillText_.empty() && layoutProcDeltaPill_ && procDeltaPillWidth_ > 10.0f) {
                const float valW = (procValWidth_ > 12.0f) ? procValWidth_ : 30.0f;
                const float gap = 6.0f;
                const float totalInlineW = valW + gap + procDeltaPillWidth_;
                const float gx = (std::max)(cLeft + 6.0f, cCx - totalInlineW * 0.5f);
                if (layoutTelemValues_[idx] && vCol.a > 0.001f) {
                    ui.brush->SetColor(vCol);
                    ui.rt->DrawTextLayout(
                        D2D1::Point2F(gx, cCy - 2.0f),
                        layoutTelemValues_[idx],
                        ui.brush,
                        D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
                const float pillL = gx + valW + gap;
                const float pillR = (std::min)(cLeft + cellW - 6.0f, pillL + procDeltaPillWidth_);
                if (pillR > pillL + 24.0f) {
                    const D2D1_RECT_F dRect = D2D1::RectF(pillL, cCy, pillR, cCy + 18.0f);
                    draw::FillRoundRect(ui, dRect, 6.0f, Theme::STATUS_OK_BG);
                    draw::DrawRoundRect(ui, dRect, 6.0f, Theme::TURBO_BANNER_BORDER, 1.0f);
                    const D2D1_COLOR_F okCol = draw::ApplyContentAlpha(ui, Theme::STATUS_OK);
                    if (okCol.a > 0.001f) {
                        ui.brush->SetColor(okCol);
                        ui.rt->DrawTextLayout(
                            D2D1::Point2F(dRect.left, dRect.top),
                            layoutProcDeltaPill_,
                            ui.brush,
                            D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    }
                }
            } else if (layoutTelemValues_[idx] && vCol.a > 0.001f) {
                ui.brush->SetColor(vCol);
                ui.rt->DrawTextLayout(
                    D2D1::Point2F(cLeft + 6.0f, cCy - 2.0f),
                    layoutTelemValues_[idx],
                    ui.brush,
                    D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }
    }

    // Minimal Bottom Status Line ([r=3.5px LED + 7px gap + up to 2 wrapped lines with zero overflow])
    {
        const D2D1_RECT_F& lr = m.ledStatusRect;
        const float lCx = (lr.left + lr.right) * 0.5f;
        const float lCy = (lr.top + lr.bottom) * 0.5f;
        const float textW = (ledStatusWidth_ > 20.0f) ? ledStatusWidth_ : 200.0f;
        const float totalW = 7.0f + 7.0f + textW;
        const float startX = (std::max)(lr.left, lCx - totalW * 0.5f);

        const D2D1_COLOR_F dotCol = isOn ? Theme::TURBO_LED_ON_DOT : Theme::TURBO_LED_OFF_DOT;
        const float dotCy = (ledStatusHeight_ > 22.0f) ? (lr.top + 9.0f) : lCy;
        draw::FillCircle(ui, startX + 3.5f, dotCy, 3.5f, dotCol);

        const D2D1_COLOR_F txtCol = draw::ApplyContentAlpha(
            ui, isOn ? Theme::TURBO_LED_ON_TEXT : Theme::TURBO_LED_OFF_TEXT);
        if (layoutLedStatus_ && txtCol.a > 0.001f) {
            ui.brush->SetColor(txtCol);
            ui.rt->DrawTextLayout(
                D2D1::Point2F(startX + 14.0f, lr.top),
                layoutLedStatus_,
                ui.brush,
                D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    }
}

void TurboView::RenderGauge(const UiResources& ui, const LayoutMetrics& m) const {
    const float cx = m.gaugeCenter.x;
    const float cy = m.gaugeCenter.y;
    const float alpha = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (alpha <= 0.002f) {
        return;
    }

    const bool isOn = status_.active;
    const float actB = (std::clamp)(activeBlend_, 0.0f, 1.0f);
    const float glowB = (std::clamp)(plasmaGlow_, 0.0f, 1.0f);
    const float stopB = (std::clamp)(stopHoverBlend_, 0.0f, 1.0f);
    const float readyHovB = (std::clamp)(readyHoverBlend_, 0.0f, 1.0f);

    D2D1_MATRIX_3X2_F savedTransform{};
    ui.rt->GetTransform(&savedTransform);

    const D2D1_MATRIX_3X2_F gaugeBaseXform = (std::fabs(m.gaugeScale - 1.0f) > 0.001f)
        ? (D2D1::Matrix3x2F::Scale(m.gaugeScale, m.gaugeScale, D2D1::Point2F(cx, cy)) * savedTransform)
        : savedTransform;

    ui.rt->SetTransform(gaugeBaseXform);

    // -------------------------------------------------------------------------
    // Layer 1: Blueprint HUD Backplate (r = 136px smoothly cross-faded halo + r = 128px axis ring + 4 twin sight ticks)
    // -------------------------------------------------------------------------
    if (brHudHaloOff_ && actB < 0.998f) {
        brHudHaloOff_->SetCenter(D2D1::Point2F(cx, cy));
        brHudHaloOff_->SetGradientOriginOffset(D2D1::Point2F(0.0f, 0.0f));
        brHudHaloOff_->SetRadiusX(kHaloRadius);
        brHudHaloOff_->SetRadiusY(kHaloRadius);
        brHudHaloOff_->SetOpacity(alpha * (1.0f - actB));
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), kHaloRadius, kHaloRadius), brHudHaloOff_);
    }
    if (brHudHaloOn_ && actB > 0.002f) {
        brHudHaloOn_->SetCenter(D2D1::Point2F(cx, cy));
        brHudHaloOn_->SetGradientOriginOffset(D2D1::Point2F(0.0f, 0.0f));
        brHudHaloOn_->SetRadiusX(kHaloRadius);
        brHudHaloOn_->SetRadiusY(kHaloRadius);
        brHudHaloOn_->SetOpacity(alpha * actB);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), kHaloRadius, kHaloRadius), brHudHaloOn_);
    }
    draw::DrawCircle(ui, cx, cy, kAxisRingRadius, Theme::OD31_AXIS_RING, 1.0f);
    if (sightTicksGeo_) {
        const D2D1_MATRIX_3X2_F localXform = D2D1::Matrix3x2F::Translation(cx, cy) * gaugeBaseXform;
        ui.rt->SetTransform(localXform);
        const D2D1_COLOR_F sightCol = draw::ApplyContentAlpha(ui, Theme::OD31_SIGHT_TICK);
        if (sightCol.a > 0.001f) {
            ui.brush->SetColor(sightCol);
            ui.rt->DrawGeometry(sightTicksGeo_, ui.brush, 1.5f, roundStrokeStyle_);
        }
        ui.rt->SetTransform(gaugeBaseXform);
    }

    // -------------------------------------------------------------------------
    // Layer 2: Fixed 60-Tick Chronograph Scale (12 major + 48 minor ticks, 2 DrawGeometry calls!)
    // -------------------------------------------------------------------------
    if (chronoMinorTicksGeo_ || chronoMajorTicksGeo_) {
        const D2D1_MATRIX_3X2_F localXform = D2D1::Matrix3x2F::Translation(cx, cy) * gaugeBaseXform;
        ui.rt->SetTransform(localXform);
        if (chronoMinorTicksGeo_) {
            const D2D1_COLOR_F minorCol = draw::ApplyContentAlpha(ui, Theme::OD31_TICK_MINOR);
            if (minorCol.a > 0.001f) {
                ui.brush->SetColor(minorCol);
                ui.rt->DrawGeometry(chronoMinorTicksGeo_, ui.brush, 1.0f, roundStrokeStyle_);
            }
        }
        if (chronoMajorTicksGeo_) {
            const D2D1_COLOR_F majorCol = draw::ApplyContentAlpha(
                ui, Theme::LerpColor(Theme::OD31_TICK_MAJOR_OFF, Theme::OD31_TICK_MAJOR_ON, actB));
            if (majorCol.a > 0.001f) {
                ui.brush->SetColor(majorCol);
                ui.rt->DrawGeometry(chronoMajorTicksGeo_, ui.brush, 1.6f, roundStrokeStyle_);
            }
        }
        ui.rt->SetTransform(gaugeBaseXform);
    }

    // -------------------------------------------------------------------------
    // Layer 4 (Outer): Counter-Rotating Outer Turbine Ring (r = 110px CW, 3x 38-deg arcs)
    // -------------------------------------------------------------------------
    if (outerOrbit3ArcGeo_) {
        const D2D1_MATRIX_3X2_F xform =
            D2D1::Matrix3x2F::Rotation(outerAngleDeg_) *
            D2D1::Matrix3x2F::Translation(cx, cy) *
            gaugeBaseXform;
        ui.rt->SetTransform(xform);
        const D2D1_COLOR_F outCol = draw::ApplyContentAlpha(
            ui, Theme::LerpColor(Theme::OD31_ORBIT_OUT_OFF, Theme::OD31_ORBIT_OUT_ON, glowB));
        if (outCol.a > 0.001f) {
            ui.brush->SetColor(outCol);
            ui.rt->DrawGeometry(outerOrbit3ArcGeo_, ui.brush, 2.2f, roundStrokeStyle_);
        }
        ui.rt->SetTransform(gaugeBaseXform);
    }

    // -------------------------------------------------------------------------
    // Layer 3: Crisp Plasma RAM Ring (r = 101px, 7.5px stroke, 288-deg 126..414 deg, 3-stop gradient + glow tip)
    // -------------------------------------------------------------------------
    if (ramTrackArcGeo_ || ramGrooveRimGeo_) {
        const D2D1_MATRIX_3X2_F localXform = D2D1::Matrix3x2F::Translation(cx, cy) * gaugeBaseXform;
        ui.rt->SetTransform(localXform);
        if (ramTrackArcGeo_) {
            const D2D1_COLOR_F grooveCol = draw::ApplyContentAlpha(ui, Theme::OD31_RAM_GROOVE);
            if (grooveCol.a > 0.001f) {
                ui.brush->SetColor(grooveCol);
                ui.rt->DrawGeometry(ramTrackArcGeo_, ui.brush, kRamArcStroke, roundStrokeStyle_);
            }
        }
        if (ramGrooveRimGeo_) {
            const D2D1_COLOR_F rimCol = draw::ApplyContentAlpha(ui, Theme::OD31_RAM_GROOVE_RIM);
            if (rimCol.a > 0.001f) {
                ui.brush->SetColor(rimCol);
                ui.rt->DrawGeometry(ramGrooveRimGeo_, ui.brush, 1.0f, roundStrokeStyle_);
            }
        }
        ui.rt->SetTransform(gaugeBaseXform);
    }

    {
        static const std::array<D2D1_POINT_2F, kRamArcSamples + 1> kRamArcDirs = []() noexcept {
            std::array<D2D1_POINT_2F, kRamArcSamples + 1> dirs{};
            for (int i = 0; i <= kRamArcSamples; ++i) {
                const float deg = kRamArcStartDeg +
                    (static_cast<float>(i) / static_cast<float>(kRamArcSamples)) * kRamArcSweepDeg;
                const float rad = deg * kDegToRad;
                dirs[static_cast<size_t>(i)] = D2D1::Point2F(std::cos(rad), std::sin(rad));
            }
            return dirs;
        }();

        const float frac = (std::clamp)(displayedRamPct_ / 100.0f, 0.0f, 1.0f);
        if (frac > 0.003f) {
            const float fSteps = frac * static_cast<float>(kRamArcSamples);
            const int fullSteps = (std::min)(kRamArcSamples, static_cast<int>(std::floor(fSteps)));
            const D2D1_COLOR_F s0 = Theme::LerpColor(Theme::OD31_RAM_OFF_S0, Theme::OD31_RAM_ON_S0, actB);
            const D2D1_COLOR_F s1 = Theme::LerpColor(Theme::OD31_RAM_OFF_S1, Theme::OD31_RAM_ON_S1, actB);
            const D2D1_COLOR_F s2 = Theme::LerpColor(Theme::OD31_RAM_OFF_S2, Theme::OD31_RAM_ON_S2, actB);

            for (int i = 0; i < fullSteps; ++i) {
                const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(kRamArcSamples);
                const D2D1_COLOR_F segCol = draw::ApplyContentAlpha(ui, LerpColor3(s0, s1, s2, t));
                if (segCol.a > 0.001f) {
                    const D2D1_POINT_2F& d0 = kRamArcDirs[static_cast<size_t>(i)];
                    const D2D1_POINT_2F& d1 = kRamArcDirs[static_cast<size_t>(i + 1)];
                    ui.brush->SetColor(segCol);
                    ui.rt->DrawLine(
                        D2D1::Point2F(cx + d0.x * kRamArcRadius, cy + d0.y * kRamArcRadius),
                        D2D1::Point2F(cx + d1.x * kRamArcRadius, cy + d1.y * kRamArcRadius),
                        ui.brush,
                        kRamArcStroke,
                        roundStrokeStyle_);
                }
            }

            const float tipDeg = kRamArcStartDeg + frac * kRamArcSweepDeg;
            const D2D1_POINT_2F tipPt = CirclePt(cx, cy, kRamArcRadius, tipDeg);
            const D2D1_COLOR_F tipCol = LerpColor3(s0, s1, s2, frac);

            if (fullSteps < kRamArcSamples && (fSteps - static_cast<float>(fullSteps)) > 0.02f) {
                const D2D1_POINT_2F& dPrev = kRamArcDirs[static_cast<size_t>(fullSteps)];
                const D2D1_COLOR_F effCol = draw::ApplyContentAlpha(ui, tipCol);
                if (effCol.a > 0.001f) {
                    ui.brush->SetColor(effCol);
                    ui.rt->DrawLine(
                        D2D1::Point2F(cx + dPrev.x * kRamArcRadius, cy + dPrev.y * kRamArcRadius),
                        tipPt,
                        ui.brush,
                        kRamArcStroke,
                        roundStrokeStyle_);
                }
            }

            // Glow Tip at leading arc endpoint (r = 7.5px halo + r = 3.2px white core + 1.5px ring)
            draw::FillCircle(
                ui, tipPt.x, tipPt.y, 7.5f,
                Theme::LerpColor(Theme::OD31_RAM_TIP_HALO_OFF, Theme::OD31_RAM_TIP_HALO_ON, actB));
            draw::FillCircle(ui, tipPt.x, tipPt.y, 3.2f, Theme::OD31_CORE_MAIN_WHITE);
            draw::DrawCircle(ui, tipPt.x, tipPt.y, 3.2f, Theme::OD31_RAM_TIP_RING, 1.5f);
        }
    }

    // Dark Obsidian 6 o'clock Mini Pill ("XX% RAM") centered at (cx, cy + 99px)
    {
        const float pillW = (ramGapPillWidth_ > 40.0f) ? ramGapPillWidth_ : 66.0f;
        const D2D1_RECT_F pillR = D2D1::RectF(
            cx - pillW * 0.5f,
            cy + 99.0f - 10.0f,
            cx + pillW * 0.5f,
            cy + 99.0f + 10.0f);
        const bool highRam85 = (metrics_.ramUsedPercent >= 85);
        draw::FillRoundRect(ui, pillR, 6.0f, Theme::OD31_RAM_PILL_BG);
        draw::DrawRoundRect(
            ui, pillR, 6.0f,
            highRam85 ? Theme::OD31_RAM_PILL_WARN_BD : Theme::WithAlpha(Theme::OD31_BEZEL_BORDER, 0.35f),
            highRam85 ? 1.3f : 1.0f);
        const D2D1_COLOR_F pillTxtCol = draw::ApplyContentAlpha(ui, Theme::OD31_RAM_PILL_TEXT);
        if (layoutRamGapLabel_ && pillTxtCol.a > 0.001f) {
            ui.brush->SetColor(pillTxtCol);
            ui.rt->DrawTextLayout(
                D2D1::Point2F(pillR.left, pillR.top),
                layoutRamGapLabel_,
                ui.brush,
                D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    }

    // -------------------------------------------------------------------------
    // Layer 4 (Inner): Counter-Rotating Inner Turbine Ring (r = 88px CCW, 3x 50-deg arcs + 3 leading dots)
    // -------------------------------------------------------------------------
    if (innerOrbit3ArcGeo_) {
        static const std::array<D2D1_POINT_2F, 3> kInnerLeadingDots = {
            CirclePt(0.0f, 0.0f, kInnerOrbitRadius, kInnerOrbitStartsDeg[0]),
            CirclePt(0.0f, 0.0f, kInnerOrbitRadius, kInnerOrbitStartsDeg[1]),
            CirclePt(0.0f, 0.0f, kInnerOrbitRadius, kInnerOrbitStartsDeg[2])
        };

        const D2D1_MATRIX_3X2_F xform =
            D2D1::Matrix3x2F::Rotation(innerAngleDeg_) *
            D2D1::Matrix3x2F::Translation(cx, cy) *
            gaugeBaseXform;
        ui.rt->SetTransform(xform);

        const D2D1_COLOR_F inArcCol = draw::ApplyContentAlpha(ui, Theme::OD31_ORBIT_IN_ARC);
        if (inArcCol.a > 0.001f) {
            ui.brush->SetColor(inArcCol);
            ui.rt->DrawGeometry(innerOrbit3ArcGeo_, ui.brush, 1.5f, roundStrokeStyle_);
        }
        const D2D1_COLOR_F inDotCol = draw::ApplyContentAlpha(ui, Theme::OD31_ORBIT_IN_DOT);
        if (inDotCol.a > 0.001f) {
            ui.brush->SetColor(inDotCol);
            for (const D2D1_POINT_2F& pt : kInnerLeadingDots) {
                ui.rt->FillEllipse(D2D1::Ellipse(pt, 2.0f, 2.0f), ui.brush);
            }
        }
        ui.rt->SetTransform(gaugeBaseXform);
    }

    // -------------------------------------------------------------------------
    // Layer 5: Machined Dual Titanium Bezel (r = 77px 135-deg CNC bevel + r = 70.5px smoothly blended plasma ring)
    // -------------------------------------------------------------------------
    if (brBezel_) {
        const float diag = kBezelRadius * 0.70710678f;
        brBezel_->SetStartPoint(D2D1::Point2F(cx - diag, cy - diag));
        brBezel_->SetEndPoint(D2D1::Point2F(cx + diag, cy + diag));
        brBezel_->SetOpacity(alpha);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), kBezelRadius, kBezelRadius), brBezel_);
    } else {
        draw::FillCircle(ui, cx, cy, kBezelRadius, Theme::OD31_BEZEL_S0);
    }
    draw::DrawCircle(ui, cx, cy, kBezelRadius, Theme::OD31_BEZEL_BORDER, 1.0f);

    // Smoothly Blended Plasma Luminous Gap Ring (r = 70.5px, strokeWidth = 2.2f, ZERO PushLayer!)
    {
        const float diagP = kPlasmaRingRadius * 0.70710678f;
        const float onOuterHaloWeight = glowB * actB * (1.0f - stopB);
        if (onOuterHaloWeight > 0.002f) {
            const D2D1_COLOR_F haloCol = Theme::WithAlpha(
                Theme::OD31_PLASMA_ON_HALO, Theme::OD31_PLASMA_ON_HALO.a * onOuterHaloWeight);
            draw::DrawCircle(ui, cx, cy, 73.0f, haloCol, 3.5f);
        }
        const float readyGlowWeight = readyHovB * (1.0f - actB);
        if (readyGlowWeight > 0.002f) {
            draw::DrawCircle(ui, cx, cy, 72.0f, Theme::WithAlpha(Theme::OD31_PLASMA_HOV_S1, 0.18f * readyGlowWeight), 2.6f);
        }

        const float offBaseWeight = (1.0f - actB) * (1.0f - stopB);
        if (offBaseWeight > 0.002f) {
            if (brPlasmaOff_) {
                brPlasmaOff_->SetStartPoint(D2D1::Point2F(cx - diagP, cy - diagP));
                brPlasmaOff_->SetEndPoint(D2D1::Point2F(cx + diagP, cy + diagP));
                brPlasmaOff_->SetOpacity(alpha * offBaseWeight);
                ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), kPlasmaRingRadius, kPlasmaRingRadius), brPlasmaOff_, 2.2f);
            } else {
                draw::DrawCircle(ui, cx, cy, kPlasmaRingRadius, Theme::WithAlpha(Theme::OD31_PLASMA_OFF_S0, offBaseWeight), 2.2f);
            }
            if (readyHovB > 0.002f && brPlasmaHover_) {
                brPlasmaHover_->SetStartPoint(D2D1::Point2F(cx - diagP, cy - diagP));
                brPlasmaHover_->SetEndPoint(D2D1::Point2F(cx + diagP, cy + diagP));
                brPlasmaHover_->SetOpacity(alpha * offBaseWeight * readyHovB);
                ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), kPlasmaRingRadius, kPlasmaRingRadius), brPlasmaHover_, 2.2f);
            }
        }
        const float onPlasmaWeight = actB * (1.0f - stopB);
        if (onPlasmaWeight > 0.002f) {
            if (brPlasmaOn_) {
                brPlasmaOn_->SetStartPoint(D2D1::Point2F(cx - diagP, cy - diagP));
                brPlasmaOn_->SetEndPoint(D2D1::Point2F(cx + diagP, cy + diagP));
                brPlasmaOn_->SetOpacity(alpha * onPlasmaWeight);
                ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), kPlasmaRingRadius, kPlasmaRingRadius), brPlasmaOn_, 2.2f);
            } else {
                draw::DrawCircle(ui, cx, cy, kPlasmaRingRadius, Theme::WithAlpha(Theme::OD31_PLASMA_ON_S0, onPlasmaWeight), 2.2f);
            }
        }
        if (stopB > 0.002f) {
            draw::DrawCircle(ui, cx, cy, kPlasmaRingRadius, Theme::WithAlpha(Theme::OD31_PLASMA_STOP, stopB), 2.2f);
        }
    }

    // -------------------------------------------------------------------------
    // Layer 6: Obsidian Titanium Reactor Core Button (r = 67px, smoothed coreScale_ + smooth brush opacity blends)
    // -------------------------------------------------------------------------
    const float smoothScale = (std::clamp)(coreScale_, 0.90f, 1.08f);
    const D2D1_MATRIX_3X2_F coreLocalXform =
        D2D1::Matrix3x2F::Scale(smoothScale, smoothScale) *
        D2D1::Matrix3x2F::Translation(cx, cy) *
        gaugeBaseXform;
    ui.rt->SetTransform(coreLocalXform);

    auto fillCoreRadial = [&](ID2D1RadialGradientBrush* br, float op, const D2D1_COLOR_F& fallback) {
        if (op <= 0.002f) {
            return;
        }
        if (br) {
            br->SetCenter(D2D1::Point2F(0.0f, 0.0f));
            br->SetGradientOriginOffset(D2D1::Point2F(-16.0f, -20.0f));
            br->SetRadiusX(kCoreRadius);
            br->SetRadiusY(kCoreRadius);
            br->SetOpacity(alpha * op);
            ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), kCoreRadius, kCoreRadius), br);
        } else {
            draw::FillCircle(ui, 0.0f, 0.0f, kCoreRadius, Theme::WithAlpha(fallback, op));
        }
    };

    // Opaque obsidian base -> smooth hover overlay -> smooth active overlay -> smooth coral stop overlay
    fillCoreRadial(brCoreOff_, 1.0f, Theme::OD31_CORE_OFF_C1);
    if (readyHovB > 0.002f && actB < 0.998f) {
        fillCoreRadial(brCoreHover_, readyHovB * (1.0f - actB), Theme::OD31_CORE_HOV_C1);
    }
    if (actB > 0.002f) {
        fillCoreRadial(brCoreOn_, actB, Theme::OD31_CORE_ON_C1);
    }
    if (stopB > 0.002f) {
        fillCoreRadial(brCoreStop_, stopB, Theme::OD31_CORE_STOP_C1);
    }

    // Subtle internal HUD detail rings (r = 56px solid + r = 48px dashed {3, 3})
    draw::DrawCircle(ui, 0.0f, 0.0f, kCoreHudSolidRadius, Theme::OD31_CORE_HUD_SOLID, 1.0f);
    {
        const D2D1_COLOR_F dashCol = draw::ApplyContentAlpha(ui, Theme::OD31_CORE_HUD_DASH);
        if (dashCol.a > 0.001f) {
            ui.brush->SetColor(dashCol);
            ui.rt->DrawEllipse(
                D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), kCoreHudDashRadius, kCoreHudDashRadius),
                ui.brush, 1.0f, hudDashStrokeStyle_);
        }
    }

    // Centered Axis Icon (26px at (0, -21)): smooth cross-fade between Hex Core & Power Off on ON+Hover
    {
        const D2D1_MATRIX_3X2_F iconXform =
            D2D1::Matrix3x2F::Translation(0.0f, -21.0f) * coreLocalXform;

        const float hexVis = 1.0f - stopB;
        if (hexVis > 0.005f) {
            ui.rt->SetTransform(iconXform);
            const D2D1_COLOR_F baseHexCol = Theme::LerpColor(Theme::OD31_CORE_HEX_OFF, Theme::OD31_CORE_HEX_ON, actB);
            const D2D1_COLOR_F hexCol = draw::ApplyContentAlpha(ui, Theme::WithAlpha(baseHexCol, baseHexCol.a * hexVis));
            if (hexCol.a > 0.001f) {
                ui.brush->SetColor(hexCol);
                if (turbineHexFrameGeo_) {
                    ui.rt->DrawGeometry(turbineHexFrameGeo_, ui.brush, 2.0f, roundStrokeStyle_);
                }
                ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 3.0f, 3.0f), ui.brush, 1.8f);
                if (turbineBladesGeo_) {
                    const D2D1_MATRIX_3X2_F bladeXform =
                        D2D1::Matrix3x2F::Rotation(outerAngleDeg_) * iconXform;
                    ui.rt->SetTransform(bladeXform);
                    ui.rt->DrawGeometry(turbineBladesGeo_, ui.brush, 1.9f, roundStrokeStyle_);
                }
            }
        }
        if (stopB > 0.005f && powerOffArcGeo_) {
            ui.rt->SetTransform(iconXform);
            const D2D1_COLOR_F stopCol = draw::ApplyContentAlpha(
                ui, Theme::WithAlpha(Theme::OD31_CORE_POWER_STOP, Theme::OD31_CORE_POWER_STOP.a * stopB));
            if (stopCol.a > 0.001f) {
                ui.brush->SetColor(stopCol);
                ui.rt->DrawGeometry(powerOffArcGeo_, ui.brush, 2.0f, roundStrokeStyle_);
            }
        }
    }

    // Centered Axis 2-Line Typography inside Obsidian Core
    const D2D1_MATRIX_3X2_F coreScreenXform = (std::fabs(smoothScale - 1.0f) > 0.001f)
        ? (D2D1::Matrix3x2F::Scale(smoothScale, smoothScale, D2D1::Point2F(cx, cy)) * gaugeBaseXform)
        : gaugeBaseXform;
    ui.rt->SetTransform(coreScreenXform);

    IDWriteTextFormat* subFmt = fontOrbSub95Semi_ ? fontOrbSub95Semi_ : ui.fontBadge;
    IDWriteTextFormat* mainStdFmt = fontOrbMain165Bold_ ? fontOrbMain165Bold_ : ui.fontHeading;
    IDWriteTextFormat* mainFitFmt = fontOrbMain145Bold_ ? fontOrbMain145Bold_ : ui.fontHeading;

    std::wstring_view line1 = L"KÍCH HOẠT";
    std::wstring_view line2 = L"OVERDRIVE";
    IDWriteTextFormat* line2Fmt = mainStdFmt;
    const D2D1_COLOR_F baseSubCol = Theme::LerpColor(Theme::OD31_CORE_SUB_OFF, Theme::OD31_CORE_SUB_ON, actB);
    const D2D1_COLOR_F line1Col = Theme::LerpColor(baseSubCol, Theme::OD31_CORE_POWER_STOP, stopB);

    if (busy_) {
        line1 = L"ĐANG";
        line2 = L"XỬ LÝ...";
        line2Fmt = mainFitFmt;
    } else if (isOn) {
        if (stopB >= 0.5f) {
            line1 = L"DỪNG &";
            line2 = L"KHÔI PHỤC";
            line2Fmt = mainFitFmt;
        } else {
            line1 = L"OVERDRIVE";
            line2 = L"ĐANG BẬT";
            line2Fmt = mainStdFmt;
        }
    }

    draw::DrawTextClipped(
        ui, line1, subFmt,
        D2D1::RectF(cx - 54.0f, cy - 1.0f, cx + 54.0f, cy + 12.0f),
        line1Col,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextClipped(
        ui, line2, line2Fmt,
        D2D1::RectF(cx - 56.0f, cy + 11.0f, cx + 56.0f, cy + 34.0f),
        Theme::OD31_CORE_MAIN_WHITE,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    ui.rt->SetTransform(savedTransform);
}

void TurboView::RenderRightCard(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& card = m.rightCard;
    const bool isOn = status_.active;
    DrawSoftElevatedCardShadow(ui, card, kCardRadius);
    FillRoundRectVertCached(ui, brCardBg_, card, kCardRadius, Theme::TURBO_PRO_CARD_TOP);
    draw::DrawRoundRect(
        ui, card, kCardRadius,
        isOn ? Theme::TURBO_CARD_ACTIVE_BORDER : Theme::BORDER_DEFAULT,
        isOn ? 1.2f : 1.0f);
    DrawCardTopHighlight(ui, card, kCardRadius);

    // Single-Row Header: Left "Mô-đun Tối ưu Sâu" | Right [X/10 bật] + [16 cơ chế sâu] + [Mặc định]
    const float deepW = (deepBadgeWidth_ > 40.0f) ? deepBadgeWidth_ : 104.0f;
    const float actW = (activeCountBadgeWidth_ > 24.0f) ? activeCountBadgeWidth_ : 64.0f;
    const float hdrCy = (card.top + m.rightDividerY) * 0.5f;

    const D2D1_RECT_F& resetR = m.resetDefaultsBtn;
    const D2D1_RECT_F deepBadgeR = D2D1::RectF(
        resetR.left - 6.0f - deepW,
        hdrCy - 12.0f,
        resetR.left - 6.0f,
        hdrCy + 12.0f);
    const D2D1_RECT_F actBadgeR = D2D1::RectF(
        deepBadgeR.left - 6.0f - actW,
        hdrCy - 12.0f,
        deepBadgeR.left - 6.0f,
        hdrCy + 12.0f);

    const float titleMaxX = (std::max)(card.left + 16.0f + 140.0f, actBadgeR.left - 10.0f);
    IDWriteTextFormat* hdrFmt = fontHeading15Bold_ ? fontHeading15Bold_ : ui.fontHeading;
    draw::DrawTextClipped(
        ui, L"Mô-đun Tối ưu Sâu", hdrFmt,
        D2D1::RectF(card.left + 16.0f, card.top, titleMaxX, m.rightDividerY),
        Theme::TITLE_GENZ,
        DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Pill 1: X/10 bật
    const int enabledCount = options_.EnabledCount();
    const D2D1_COLOR_F actBg = isOn
        ? Theme::TURBO_RAM_PILL_ON_BG
        : ((enabledCount > 0) ? Theme::HEADER_PILL_BG : Theme::TURBO_PILL_NEUTRAL_BG);
    const D2D1_COLOR_F actBd = isOn
        ? Theme::TURBO_BANNER_BORDER
        : ((enabledCount > 0) ? Theme::TURBO_HEADER_PILL_BORDER : Theme::BORDER_DEFAULT);
    const D2D1_COLOR_F actFg = isOn
        ? Theme::TURBO_RAM_PILL_ON_TEXT
        : ((enabledCount > 0) ? Theme::HEADER_PILL_TEXT : Theme::TURBO_PILL_NEUTRAL_TEXT);
    draw::FillRoundRect(ui, actBadgeR, 8.0f, actBg);
    draw::DrawRoundRect(ui, actBadgeR, 8.0f, actBd, 1.0f);
    const D2D1_COLOR_F actTxtCol = draw::ApplyContentAlpha(ui, actFg);
    if (layoutActiveCountBadge_ && actTxtCol.a > 0.001f) {
        ui.brush->SetColor(actTxtCol);
        ui.rt->DrawTextLayout(
            D2D1::Point2F(actBadgeR.left, actBadgeR.top),
            layoutActiveCountBadge_,
            ui.brush,
            D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    // Pill 2: 16 cơ chế sâu
    draw::FillRoundRect(ui, deepBadgeR, 8.0f, Theme::HEADER_PILL_BG);
    draw::DrawRoundRect(ui, deepBadgeR, 8.0f, Theme::TURBO_HEADER_PILL_BORDER, 1.0f);
    const D2D1_COLOR_F badgeTxtCol = draw::ApplyContentAlpha(ui, Theme::HEADER_PILL_TEXT);
    if (layoutDeepBadge_ && badgeTxtCol.a > 0.001f) {
        ui.brush->SetColor(badgeTxtCol);
        ui.rt->DrawTextLayout(
            D2D1::Point2F(deepBadgeR.left, deepBadgeR.top),
            layoutDeepBadge_,
            ui.brush,
            D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    // Compact Tactile Button: Mặc định
    {
        const bool canReset = !busy_ && !status_.active;
        const bool hov = canReset && (hover_.kind == HitKind::BtnResetDefaults);
        const bool prs = canReset && (pressed_.kind == HitKind::BtnResetDefaults);
        const D2D1_COLOR_F bg = (!canReset || prs)
            ? Theme::BG_SURFACE_SUBTLE
            : (hov ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD);
        const D2D1_COLOR_F bd = (hov || prs) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT;
        const D2D1_COLOR_F fg = canReset ? Theme::TURBO_REFRESH_TEXT : Theme::TEXT_MUTED;
        draw::FillRoundRect(ui, resetR, 7.0f, bg);
        draw::DrawRoundRect(ui, resetR, 7.0f, bd, 1.0f);
        draw::DrawTextClipped(
            ui, L"Mặc định", ui.fontBadge, resetR, fg,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    draw::DrawLine(
        ui, card.left + 1.0f, m.rightDividerY, card.right - 1.0f, m.rightDividerY,
        Theme::TURBO_DIVIDER, 1.0f);

    // 2x6 Scrollable Module Cards Grid (12 Deep Mechanisms — clipped cleanly inside rightScrollViewport!)
    ui.rt->PushAxisAlignedClip(m.rightScrollViewport, D2D1_ANTIALIAS_MODE_ALIASED);

    // Disable vertical glyph pixel-snapping inside the scrolling grid so grayscale text glides in lockstep with cards (zero jitter at 125%/150% DPI)
    const D2D1_DRAW_TEXT_OPTIONS kScrollTextOpts =
        D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_NO_SNAP;

    const uint64_t freed = (status_.ramFreedMB > 0) ? status_.ramFreedMB : lastRamFreedMB_;
    IDWriteTextFormat* numFmt = fontBadge11Bold_ ? fontBadge11Bold_ : ui.fontBadge;

    for (int i = 0; i < kFeatureCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& fc = m.featureCards[idx];
        if (fc.bottom < m.rightScrollViewport.top - 4.0f || fc.top > m.rightScrollViewport.bottom + 4.0f) {
            continue;
        }
        const D2D1_RECT_F& tog = m.featureToggles[idx];
        const bool optOn = GetOptionField(options_, i);
        const bool interactive = IsFeatureCardInteractive(i);
        const bool hovered = interactive && (hover_.kind == HitKind::FeatureCard && hover_.index == i);

        const float cardH = fc.bottom - fc.top;
        const float cy = (fc.top + fc.bottom) * 0.5f;

        draw::FillRoundRect(
            ui, fc, kModCardRadius,
            hovered ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD);
        draw::DrawRoundRect(
            ui, fc, kModCardRadius,
            hovered ? Theme::TURBO_CARD20_HOVER_BORDER : Theme::TURBO_CARD20_BORDER,
            1.0f);

        // Left 3px vertical indicator bar (bright TURBO_RAIL20_ON when ON, soft OD29_CAL_RING when OFF)
        const float railHalfH = (std::min)(18.0f, cardH * 0.24f);
        const D2D1_RECT_F railR = D2D1::RectF(fc.left + 5.0f, cy - railHalfH, fc.left + 8.0f, cy + railHalfH);
        draw::FillRoundRect(ui, railR, 1.5f, optOn ? Theme::TURBO_RAIL20_ON : Theme::OD29_CAL_RING);

        // Row 1: Compact 26x26 (or 24x24) Icon Box + "01..10" + Bold Title + Toggle Switch
        const bool spacious = (cardH >= 82.0f);
        const float row1Top = fc.top + (spacious ? 9.0f : 6.0f);
        const float icoSize = spacious ? 26.0f : 24.0f;
        const float row1Cy = row1Top + icoSize * 0.5f;

        const D2D1_RECT_F icoBox = D2D1::RectF(fc.left + 14.0f, row1Top, fc.left + 14.0f + icoSize, row1Top + icoSize);
        if (optOn) {
            FillRoundRectVertCached(ui, brIconBoxOn_, icoBox, 7.0f, Theme::TURBO_ICONBOX_ON_TOP);
            draw::DrawRoundRect(ui, icoBox, 7.0f, Theme::TURBO_ICONBOX_ON_BORDER, 1.0f);
        } else {
            draw::FillRoundRect(ui, icoBox, 7.0f, Theme::TURBO_ICONBOX_OFF_BG);
            draw::DrawRoundRect(ui, icoBox, 7.0f, Theme::TURBO_ICONBOX_OFF_BORDER, 1.0f);
        }
        const D2D1_COLOR_F icoStroke = optOn
            ? (interactive ? Theme::ICON_STROKE : Theme::WithAlpha(Theme::ICON_STROKE, 0.72f))
            : Theme::CARD_OFF_ICON_STROKE;
        DrawModuleIcon(
            ui, i,
            D2D1::RectF(icoBox.left + 4.0f, icoBox.top + 4.0f, icoBox.right - 4.0f, icoBox.bottom - 4.0f),
            icoStroke,
            roundStrokeStyle_);

        // Module Index "01..12" (drawn with NO_SNAP so it moves in lockstep with title & icon box)
        const float numX = icoBox.right + 7.0f;
        if (numFmt) {
            const D2D1_COLOR_F numCol = draw::ApplyContentAlpha(
                ui, interactive ? Theme::MODULE_NUM_TEXT : Theme::TEXT_MUTED);
            if (numCol.a > 0.001f) {
                const DWRITE_TEXT_ALIGNMENT prevH = numFmt->GetTextAlignment();
                const DWRITE_PARAGRAPH_ALIGNMENT prevV = numFmt->GetParagraphAlignment();
                const DWRITE_WORD_WRAPPING prevWrap = numFmt->GetWordWrapping();
                numFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                numFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                numFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                ui.brush->SetColor(numCol);
                ui.rt->DrawText(
                    kModuleNums[idx].data(),
                    static_cast<UINT32>(kModuleNums[idx].size()),
                    numFmt,
                    D2D1::RectF(numX, row1Cy - 9.0f, numX + 18.0f, row1Cy + 9.0f),
                    ui.brush,
                    kScrollTextOpts);
                numFmt->SetTextAlignment(prevH);
                numFmt->SetParagraphAlignment(prevV);
                numFmt->SetWordWrapping(prevWrap);
            }
        }

        // Bold Title (ellipsis-clipped strictly before toggle)
        const D2D1_COLOR_F titleCol = draw::ApplyContentAlpha(
            ui, interactive ? Theme::CARD_BENTO_TITLE : Theme::TEXT_SECONDARY);
        if (layoutFeatTitles_[idx] && titleCol.a > 0.001f) {
            ui.brush->SetColor(titleCol);
            ui.rt->DrawTextLayout(
                D2D1::Point2F(numX + 20.0f, row1Cy - 10.0f),
                layoutFeatTitles_[idx],
                ui.brush,
                kScrollTextOpts);
        }

        // Tactile 34x19 Toggle Switch
        DrawTactileToggle(ui, tog, toggleAnims_[idx].pos, hovered, interactive, brToggleOn_, brToggleOnHover_);

        // Row 2: Crisp 1-line Description (ellipsis-clipped)
        const float descY = row1Top + icoSize + (spacious ? 4.0f : 1.0f);
        const D2D1_COLOR_F descCol = draw::ApplyContentAlpha(
            ui, interactive ? Theme::CARD_BENTO_DESC : Theme::TEXT_MUTED);
        if (layoutFeatDescs_[idx] && descCol.a > 0.001f) {
            ui.brush->SetColor(descCol);
            ui.rt->DrawTextLayout(
                D2D1::Point2F(fc.left + 14.0f, descY),
                layoutFeatDescs_[idx],
                ui.brush,
                kScrollTextOpts);
        }

        // Row 3: Compact Live Metric Pill (bottom-left cleanly clear of desc & bottom border)
        D2D1_COLOR_F pillBg = Theme::HEADER_PILL_BG;
        D2D1_COLOR_F pillFg = Theme::PILL_HW_TEXT;
        if (i == 0) {
            if (freed > 0u || status_.active) {
                pillBg = Theme::STATUS_OK_BG;
                pillFg = Theme::STATUS_OK;
            }
        } else if (i == 1 || i == 2 || i == 3 || i == 4 || i == 5 || i == 6 || i == 7) {
            if (status_.active && optOn) {
                pillBg = Theme::STATUS_OK_BG;
                pillFg = Theme::STATUS_OK;
            } else if (!optOn) {
                pillBg = Theme::TURBO_PILL_NEUTRAL_BG;
                pillFg = Theme::TURBO_PILL_NEUTRAL_TEXT;
            }
        } else if (i == 8) {
            if (options_.autoTurboGames) {
                pillBg = Theme::HEADER_PILL_BG;
                pillFg = Theme::PILL_HW_TEXT;
            } else {
                pillBg = Theme::TURBO_PILL_NEUTRAL_BG;
                pillFg = Theme::TURBO_PILL_NEUTRAL_TEXT;
            }
        } else if (i == 9) {
            if (status_.ultraLightActive) {
                pillBg = Theme::STATUS_OK_BG;
                pillFg = Theme::STATUS_OK;
            } else {
                pillBg = Theme::OD29_WARN_PILL_BG;
                pillFg = Theme::OD29_WARN_PILL_TEXT;
            }
        } else if (i == 10 || i == 11) {
            if (status_.active && optOn) {
                pillBg = Theme::STATUS_OK_BG;
                pillFg = Theme::STATUS_OK;
            } else if (!optOn) {
                pillBg = Theme::TURBO_PILL_NEUTRAL_BG;
                pillFg = Theme::TURBO_PILL_NEUTRAL_TEXT;
            }
        }

        const float pillH = spacious ? 20.0f : 18.0f;
        const float pillBot = fc.bottom - (spacious ? 8.0f : 5.0f);
        const float pillW = (featPillWidths_[idx] > 20.0f) ? featPillWidths_[idx] : 70.0f;
        const D2D1_RECT_F pillR = D2D1::RectF(fc.left + 14.0f, pillBot - pillH, fc.left + 14.0f + pillW, pillBot);
        draw::FillRoundRect(ui, pillR, 6.0f, pillBg);
        const D2D1_COLOR_F pTxtCol = draw::ApplyContentAlpha(ui, pillFg);
        if (layoutFeatPills_[idx] && pTxtCol.a > 0.001f) {
            ui.brush->SetColor(pTxtCol);
            ui.rt->DrawTextLayout(
                D2D1::Point2F(pillR.left, pillR.top + (pillH - 20.0f) * 0.5f),
                layoutFeatPills_[idx],
                ui.brush,
                kScrollTextOpts);
        }
    }

    ui.rt->PopAxisAlignedClip();

    // Ultra-slim scrollbar inside RightCard when 2x6 grid scrolls
    if (m.rightMaxScroll > 0.5f) {
        const bool thumbActive = draggingScrollbar_ ||
            hover_.kind == HitKind::ScrollbarThumb ||
            hover_.kind == HitKind::ScrollbarTrack;
        const float curW = thumbActive ? kScrollbarWidthHover : kScrollbarWidth;
        const float rightEdge = m.scrollThumbRect.right;
        const D2D1_RECT_F trkR = D2D1::RectF(
            rightEdge - kScrollbarWidth,
            m.scrollTrackRect.top,
            rightEdge,
            m.scrollTrackRect.bottom);
        draw::FillRoundRect(ui, trkR, kScrollbarWidth * 0.5f, Theme::WithAlpha(Theme::BG_SURFACE_SUBTLE, 0.70f));

        const D2D1_RECT_F thmR = D2D1::RectF(
            rightEdge - curW,
            m.scrollThumbRect.top,
            rightEdge,
            m.scrollThumbRect.bottom);
        draw::FillRoundRect(
            ui, thmR, curW * 0.5f,
            thumbActive ? Theme::ACCENT_PRIMARY : Theme::BORDER_ACTIVE);
    }
}

bool TurboView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);

    if (draggingScrollbar_ && m.rightMaxScroll > 0.5f) {
        const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float travel = (std::max)(1.0f, trackH - thumbH);
        const float newThumbTop = (std::clamp)(y - scrollDragOffsetY_, m.scrollTrackRect.top, m.scrollTrackRect.bottom - thumbH);
        const float ratio = (newThumbTop - m.scrollTrackRect.top) / travel;
        scroll_.SetMaxScroll(m.rightMaxScroll);
        scroll_.SetDragTarget(ratio * m.rightMaxScroll);
        hover_ = {HitKind::ScrollbarThumb, 0};
        return true;
    }

    const HitResult prev = hover_;
    if (draw::PointInRect(x, y, bounds)) {
        hover_ = HitTest(x, y, m);
    } else {
        hover_ = {};
    }
    return (hover_.kind != prev.kind) || (hover_.index != prev.index);
}

bool TurboView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    pressed_ = {};
    draggingScrollbar_ = false;
    if (!draw::PointInRect(x, y, bounds)) {
        return false;
    }
    const LayoutMetrics m = ComputeLayout(bounds);
    scroll_.SetMaxScroll(m.rightMaxScroll);
    const HitResult h = HitTest(x, y, m);

    if (h.kind == HitKind::ScrollbarThumb && m.rightMaxScroll > 0.5f) {
        draggingScrollbar_ = true;
        scrollDragOffsetY_ = y - m.scrollThumbRect.top;
        pressed_ = h;
        hover_ = h;
        return true;
    }
    if (h.kind == HitKind::ScrollbarTrack && m.rightMaxScroll > 0.5f) {
        const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float travel = (std::max)(1.0f, trackH - thumbH);
        const float targetTop = (std::clamp)(y - thumbH * 0.5f, m.scrollTrackRect.top, m.scrollTrackRect.bottom - thumbH);
        const float ratio = (targetTop - m.scrollTrackRect.top) / travel;
        scroll_.SetDragTarget(ratio * m.rightMaxScroll);
        draggingScrollbar_ = true;
        scrollDragOffsetY_ = thumbH * 0.5f;
        pressed_ = {HitKind::ScrollbarThumb, 0};
        hover_ = pressed_;
        return true;
    }

    if (h.kind != HitKind::None) {
        pressed_ = h;
        hover_ = h;
        return true;
    }
    return false;
}

bool TurboView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    if (draggingScrollbar_) {
        draggingScrollbar_ = false;
        pressed_ = {};
        return true;
    }
    const HitResult wasPressed = pressed_;
    pressed_ = {};
    if (wasPressed.kind == HitKind::None) {
        return false;
    }
    if (!draw::PointInRect(x, y, bounds)) {
        return true;
    }
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitResult nowHit = HitTest(x, y, m);
    if (nowHit.kind != wasPressed.kind || nowHit.index != wasPressed.index) {
        return true;
    }

    switch (wasPressed.kind) {
        case HitKind::BtnPurgeRam:
            if (!busy_ && !purgingRam_ && onPurgeRamNow_) {
                onPurgeRamNow_();
            }
            break;

        case HitKind::BtnRefreshMetrics:
            if (!busy_ && onRefreshMetrics_) {
                onRefreshMetrics_();
            }
            break;

        case HitKind::BtnResetDefaults:
            if (!busy_ && !status_.active) {
                options_ = TurboOptions::Defaults();
                SyncOptionToggleTargets(true);
                RebuildPreformattedStrings();
                if (onResetDefaultOptions_) {
                    onResetDefaultOptions_();
                } else if (onOptionsChanged_) {
                    onOptionsChanged_(options_);
                }
            }
            break;

        case HitKind::GaugeCenterOrb:
            if (!busy_) {
                TriggerDoorOpenAnimation();
                if (status_.active) {
                    if (onDeactivateTurbo_) {
                        onDeactivateTurbo_();
                    }
                } else {
                    if (onActivateTurbo_) {
                        onActivateTurbo_(options_);
                    }
                }
            }
            break;

        case HitKind::FeatureCard:
            if (IsFeatureCardInteractive(wasPressed.index)) {
                ToggleOptionField(options_, wasPressed.index);
                SyncOptionToggleTargets(true);
                RebuildPreformattedStrings();
                if (onOptionsChanged_) {
                    onOptionsChanged_(options_);
                }
            }
            break;

        default:
            break;
    }

    return true;
}

bool TurboView::OnMouseWheel(float delta, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);
    scroll_.SetMaxScroll(m.rightMaxScroll);
    if (m.rightMaxScroll <= 0.5f) {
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

void TurboView::OnDeactivate() {
    // Preserve outerAngleDeg_ & innerAngleDeg_ while settling all transient animations so off-tab/idle CPU is exact 0.0000%!
    hover_ = {};
    pressed_ = {};
    draggingScrollbar_ = false;
    scroll_.JumpTo(scroll_.CurrentY());
    coreScale_ = 1.0f;
    stopHoverBlend_ = 0.0f;
    readyHoverBlend_ = 0.0f;
    if (ramSweepAnimating_) {
        displayedRamPct_ = ramSweepTargetPct_;
        ramSweepElapsed_ = kRamSweepSec;
        ramSweepAnimating_ = false;
    }
    SyncOptionToggleTargets(false);
    if (!HasContinuousRotation()) {
        curOuterVelDeg_ = 0.0f;
        curInnerVelDeg_ = 0.0f;
        activeBlend_ = 0.0f;
        plasmaGlow_ = 0.0f;
    }
}

void TurboView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

bool TurboView::WantsHandCursor() const noexcept {
    if (draggingScrollbar_) {
        return true;
    }
    switch (hover_.kind) {
        case HitKind::BtnPurgeRam:
        case HitKind::BtnRefreshMetrics:
        case HitKind::BtnResetDefaults:
        case HitKind::GaugeCenterOrb:
        case HitKind::FeatureCard:
        case HitKind::ScrollbarThumb:
        case HitKind::ScrollbarTrack:
            return true;
        default:
            return false;
    }
}

bool TurboView::UpdateAnimation(float dtSeconds) {
    const float dt = (std::clamp)(dtSeconds, 0.001f, 0.033f);
    const float alphaState = 1.0f - std::exp(-kExpStateRate * dt);
    const float alphaScale = 1.0f - std::exp(-kExpScaleRate * dt);
    bool anyActive = false;

    auto stepExp = [](float& val, float target, float k, float eps) noexcept -> bool {
        if (std::fabs(target - val) <= eps) {
            val = target;
            return false;
        }
        val += (target - val) * k;
        if (std::fabs(target - val) <= eps) {
            val = target;
        }
        return true;
    };

    // 1. Silky dt-independent exponential angular velocities for dual counter-rotating rings
    const bool spinning = HasContinuousRotation();
    float targetOuterVel = 0.0f;
    float targetInnerVel = 0.0f;
    if (busy_ || purgingRam_) {
        targetOuterVel = kBusyOuterVelDeg;
        targetInnerVel = kBusyInnerVelDeg;
    } else if (status_.active) {
        targetOuterVel = kActiveOuterVelDeg;
        targetInnerVel = kActiveInnerVelDeg;
    }

    if (spinning) {
        curOuterVelDeg_ += (targetOuterVel - curOuterVelDeg_) * alphaState;
        curInnerVelDeg_ += (targetInnerVel - curInnerVelDeg_) * alphaState;
        if (std::fabs(targetOuterVel - curOuterVelDeg_) < 0.1f) {
            curOuterVelDeg_ = targetOuterVel;
        }
        if (std::fabs(targetInnerVel - curInnerVelDeg_) < 0.1f) {
            curInnerVelDeg_ = targetInnerVel;
        }
        outerAngleDeg_ = std::fmod(outerAngleDeg_ + curOuterVelDeg_ * dt, 360.0f);
        innerAngleDeg_ = std::fmod(innerAngleDeg_ + curInnerVelDeg_ * dt, 360.0f);
        anyActive = true;
    } else if (std::fabs(curOuterVelDeg_) > 0.0f || std::fabs(curInnerVelDeg_) > 0.0f) {
        curOuterVelDeg_ += (0.0f - curOuterVelDeg_) * alphaState;
        curInnerVelDeg_ += (0.0f - curInnerVelDeg_) * alphaState;
        outerAngleDeg_ = std::fmod(outerAngleDeg_ + curOuterVelDeg_ * dt, 360.0f);
        innerAngleDeg_ = std::fmod(innerAngleDeg_ + curInnerVelDeg_ * dt, 360.0f);
        if (std::fabs(curOuterVelDeg_) < kVelSnapEps && std::fabs(curInnerVelDeg_) < kVelSnapEps) {
            curOuterVelDeg_ = 0.0f;
            curInnerVelDeg_ = 0.0f;
        }
        anyActive = true;
    }

    // 2. Smooth exponential Core scale (1.025f hover / 0.97f press / 1.0f idle) & state/plasma glow blends
    if (stepExp(coreScale_, TargetCoreScale(), alphaScale, kScaleSnapEps)) {
        anyActive = true;
    }
    if (stepExp(activeBlend_, TargetActiveBlend(), alphaState, kBlendSnapEps)) {
        anyActive = true;
    }
    if (stepExp(plasmaGlow_, TargetPlasmaGlow(), alphaState, kBlendSnapEps)) {
        anyActive = true;
    }
    if (stepExp(stopHoverBlend_, TargetStopHoverBlend(), alphaState, kBlendSnapEps)) {
        anyActive = true;
    }
    if (stepExp(readyHoverBlend_, TargetReadyHoverBlend(), alphaState, kBlendSnapEps)) {
        anyActive = true;
    }

    // 3. Smooth right-column scroll, RAM arc sweep & 12-module tactile toggles
    if (scroll_.Update(dt)) {
        anyActive = true;
    }
    if (ramSweepAnimating_) {
        ramSweepElapsed_ += dt;
        const float t = ramSweepElapsed_ / kRamSweepSec;
        if (t >= 1.0f) {
            displayedRamPct_ = ramSweepTargetPct_;
            ramSweepAnimating_ = false;
            anyActive = true;
        } else {
            const float k = EaseOutCubic(t);
            displayedRamPct_ = ramSweepStartPct_ + (ramSweepTargetPct_ - ramSweepStartPct_) * k;
            anyActive = true;
        }
    }

    for (auto& st : toggleAnims_) {
        if (!st.animating) {
            continue;
        }
        st.elapsed += dt;
        const float t = st.elapsed / kToggleAnimSec;
        if (t >= 1.0f) {
            st.pos = st.targetPos;
            st.animating = false;
            anyActive = true;
        } else {
            const float k = EaseOutCubic(t);
            st.pos = st.startPos + (st.targetPos - st.startPos) * k;
            anyActive = true;
        }
    }

    return anyActive;
}

bool TurboView::NeedsAnimation() const noexcept {
    return HasContinuousRotation() || HasTransientAnimation();
}

} // namespace volt
