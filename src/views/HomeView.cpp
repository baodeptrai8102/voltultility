#include "views/HomeView.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <utility>

#include "core/AppBrand.h"
#include "ui/BrandAssets.h"
#include "ui/IconRenderer.h"

namespace volt {
namespace {

constexpr float kMarginX = 22.0f;
constexpr float kColGap = 14.0f;
constexpr float kRowGap = 12.0f;
constexpr float kLeftColRatio = 0.602f;
constexpr float kCardRadius = 15.0f;
constexpr float kViewportBottomMargin = 100.0f; // >= 100px clearance above raised 8-tab Floating Bottom Dock

constexpr std::array<std::wstring_view, 4> kMetricTabLabels = {
    L"CPU", L"GPU", L"RAM", L"PING"
};

constexpr std::array<std::wstring_view, 4> kQuickActionLabels = {
    L"Dọn file rác",
    L"Xóa cache DNS",
    L"Khởi động lại Explorer",
    L"Giải phóng RAM"
};

constexpr std::array<std::wstring_view, 4> kPowerPlanLabels = {
    L"Tiết kiệm điện",
    L"Cân bằng",
    L"Hiệu năng cao",
    L"Hiệu năng tối đa"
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

ID2D1LinearGradientBrush* CreateVertBrush(ID2D1RenderTarget* rt,
                                          const D2D1_COLOR_F& c0,
                                          const D2D1_COLOR_F& c1) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {{0.0f, c0}, {1.0f, c1}};
    ComScoped<ID2D1GradientStopCollection> sc;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &sc.ptr)) || !sc.ptr) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const auto props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, 1.0f));
    if (FAILED(rt->CreateLinearGradientBrush(props, sc.ptr, &br))) {
        return nullptr;
    }
    return br;
}

void FillRoundRectCached(const UiResources& ui,
                         ID2D1LinearGradientBrush* br,
                         const D2D1_RECT_F& rect,
                         float radius,
                         const D2D1_COLOR_F& fallbackCol,
                         bool diagonal = false) noexcept {
    if (!ui.rt || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }
    if (br) {
        br->SetStartPoint(D2D1::Point2F(rect.left, rect.top));
        br->SetEndPoint(diagonal
            ? D2D1::Point2F(rect.right, rect.bottom)
            : D2D1::Point2F(rect.left, rect.bottom));
        br->SetOpacity(op);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), br);
    } else {
        draw::FillRoundRect(ui, rect, radius, fallbackCol);
    }
}

// Soft 2-layer elevation stroke (pure Direct2D, ZERO PushLayer!)
void DrawCardShadowAndSurface(const UiResources& ui,
                              ID2D1LinearGradientBrush* brCardBg,
                              const D2D1_RECT_F& rect,
                              float radius = kCardRadius) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const D2D1_COLOR_F s2 = draw::ApplyContentAlpha(ui, Theme::TURBO_ELEV_SHADOW_2);
    if (s2.a > 0.0005f) {
        ui.brush->SetColor(s2);
        const D2D1_RECT_F r2 = D2D1::RectF(rect.left, rect.top + 2.0f, rect.right, rect.bottom + 2.0f);
        ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(r2, radius, radius), ui.brush, 2.0f);
    }
    const D2D1_COLOR_F s1 = draw::ApplyContentAlpha(ui, Theme::TURBO_ELEV_SHADOW_1);
    if (s1.a > 0.0005f) {
        ui.brush->SetColor(s1);
        const D2D1_RECT_F r1 = D2D1::RectF(rect.left, rect.top + 1.0f, rect.right, rect.bottom + 1.0f);
        ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(r1, radius, radius), ui.brush, 1.5f);
    }
    FillRoundRectCached(ui, brCardBg, rect, radius, Theme::TURBO_PRO_CARD_TOP);
    draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
    if (rect.right - rect.left > radius * 2.0f) {
        draw::DrawLine(ui, rect.left + radius, rect.top + 1.0f, rect.right - radius, rect.top + 1.0f,
            Theme::TURBO_CARD_TOP_HIGHLIGHT, 1.0f);
    }
}

std::wstring FormatGb(uint64_t bytes) {
    const double gb = static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0);
    const long long tenths = std::llround((std::max)(0.0, gb) * 10.0);
    return std::to_wstring(tenths / 10) + L"." + std::to_wstring(tenths % 10);
}

std::wstring FormatOneDecimal(double val) {
    if (!std::isfinite(val) || val < 0.0) {
        val = 0.0;
    }
    const long long tenths = std::llround(val * 10.0);
    return std::to_wstring(tenths / 10) + L"." + std::to_wstring(tenths % 10);
}

std::wstring FormatTwoDecimals(double val) {
    if (!std::isfinite(val) || val < 0.0) {
        val = 0.0;
    }
    const long long hundredths = std::llround(val * 100.0);
    const long long whole = hundredths / 100;
    const long long frac = hundredths % 100;
    return std::to_wstring(whole) + L"." + (frac < 10 ? L"0" : L"") + std::to_wstring(frac);
}

std::wstring FormatRelativeCleanTime(uint64_t epochSec) {
    if (epochSec == 0u) {
        return L"Chưa dọn";
    }
    const std::time_t nowSec = std::time(nullptr);
    if (nowSec <= 0 || static_cast<uint64_t>(nowSec) <= epochSec) {
        return L"Vừa xong";
    }
    const uint64_t diff = static_cast<uint64_t>(nowSec) - epochSec;
    if (diff < 90u) {
        return L"Vừa xong";
    }
    if (diff < 3600u) {
        return std::to_wstring(diff / 60u) + L" phút trước";
    }
    if (diff < 86400u) {
        return std::to_wstring(diff / 3600u) + L" giờ trước";
    }
    return std::to_wstring(diff / 86400u) + L" ngày trước";
}

std::wstring ShortenOsBadge(const std::wstring& osName) {
    if (osName.empty()) {
        return L"Win 64-bit";
    }
    std::wstring s = osName;
    const std::wstring prefix = L"Windows ";
    if (s.rfind(prefix, 0) == 0) {
        s = L"Win " + s.substr(prefix.size());
    }
    if (s.size() > 16u) {
        s.resize(16u);
    }
    return s;
}

// Authentic Discord Clyde vector silhouette normalized in 16x13px centered at (0,0)
ID2D1PathGeometry* BuildDiscordClydeGeometry(ID2D1Factory* factory) noexcept {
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

    // Smooth symmetric Clyde controller/mascot silhouette (x in [-8, +8], y in [-6.5, +6.5])
    sink.ptr->BeginFigure(D2D1::Point2F(-2.9f, -5.7f), D2D1_FIGURE_BEGIN_FILLED);
    // Top center bridge
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-1.1f, -6.1f),
        D2D1::Point2F(1.1f, -6.1f),
        D2D1::Point2F(2.9f, -5.7f)));
    // Right ear bump -> right shoulder
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(4.4f, -5.6f),
        D2D1::Point2F(5.8f, -5.1f),
        D2D1::Point2F(6.5f, -4.3f)));
    // Right side cheek sweep down to bottom-right lobe
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(7.6f, -2.0f),
        D2D1::Point2F(8.0f, 1.0f),
        D2D1::Point2F(7.6f, 3.8f)));
    // Bottom-right lobe curving inward
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(6.4f, 5.1f),
        D2D1::Point2F(4.8f, 5.9f),
        D2D1::Point2F(3.5f, 6.0f)));
    // Right chin tuck
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(3.0f, 5.3f),
        D2D1::Point2F(2.6f, 4.7f),
        D2D1::Point2F(2.3f, 4.2f)));
    // Lower jaw arch right -> left
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(0.9f, 4.6f),
        D2D1::Point2F(-0.9f, 4.6f),
        D2D1::Point2F(-2.3f, 4.2f)));
    // Left chin tuck
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-2.6f, 4.7f),
        D2D1::Point2F(-3.0f, 5.3f),
        D2D1::Point2F(-3.5f, 6.0f)));
    // Bottom-left lobe curving outward
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-4.8f, 5.9f),
        D2D1::Point2F(-6.4f, 5.1f),
        D2D1::Point2F(-7.6f, 3.8f)));
    // Left side cheek sweep up to left shoulder
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-8.0f, 1.0f),
        D2D1::Point2F(-7.6f, -2.0f),
        D2D1::Point2F(-6.5f, -4.3f)));
    // Left shoulder -> left ear bump back to start
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-5.8f, -5.1f),
        D2D1::Point2F(-4.4f, -5.6f),
        D2D1::Point2F(-2.9f, -5.7f)));
    sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Crisp zero-allocation vector icons (1.6f stroke, ZERO lightning bolts!)
void DrawActivityIcon(const UiResources& ui, const D2D1_RECT_F& r, const D2D1_COLOR_F& col, ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(c);
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    const std::array<D2D1_POINT_2F, 6> pts = {{
        D2D1::Point2F(cx - 7.0f, cy),
        D2D1::Point2F(cx - 3.6f, cy),
        D2D1::Point2F(cx - 1.6f, cy - 5.6f),
        D2D1::Point2F(cx + 1.6f, cy + 5.2f),
        D2D1::Point2F(cx + 3.8f, cy),
        D2D1::Point2F(cx + 7.0f, cy)
    }};
    for (size_t i = 0; i + 1u < pts.size(); ++i) {
        ui.rt->DrawLine(pts[i], pts[i + 1u], ui.brush, 1.6f, ss);
    }
}

void DrawWindowsFourPaneIcon(const UiResources& ui, const D2D1_RECT_F& r, const D2D1_COLOR_F& col) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(c);
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    constexpr float g = 1.2f;
    constexpr float sz = 5.4f;
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - g - sz, cy - g - sz, cx - g, cy - g), 1.2f, 1.2f), ui.brush, 1.4f);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx + g, cy - g - sz, cx + g + sz, cy - g), 1.2f, 1.2f), ui.brush, 1.4f);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - g - sz, cy + g, cx - g, cy + g + sz), 1.2f, 1.2f), ui.brush, 1.4f);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx + g, cy + g, cx + g + sz, cy + g + sz), 1.2f, 1.2f), ui.brush, 1.4f);
}

void DrawRefreshMini(const UiResources& ui, const D2D1_RECT_F& r, const D2D1_COLOR_F& col, ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(c);
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    const float rad = (std::min)(r.right - r.left, r.bottom - r.top) * 0.44f;
    constexpr int kSegs = 10;
    constexpr float kA0 = 0.55f;
    constexpr float kA1 = 5.35f;
    D2D1_POINT_2F prev = D2D1::Point2F(cx + rad * std::cos(kA0), cy + rad * std::sin(kA0));
    for (int i = 1; i <= kSegs; ++i) {
        const float a = kA0 + (kA1 - kA0) * (static_cast<float>(i) / static_cast<float>(kSegs));
        const D2D1_POINT_2F cur = D2D1::Point2F(cx + rad * std::cos(a), cy + rad * std::sin(a));
        ui.rt->DrawLine(prev, cur, ui.brush, 1.55f, ss);
        prev = cur;
    }
    ui.rt->DrawLine(prev, D2D1::Point2F(prev.x - 3.2f, prev.y - 0.5f), ui.brush, 1.55f, ss);
    ui.rt->DrawLine(prev, D2D1::Point2F(prev.x + 0.4f, prev.y - 3.3f), ui.brush, 1.55f, ss);
}

void DrawPowerPresetIcon(const UiResources& ui, int idx, const D2D1_RECT_F& r, const D2D1_COLOR_F& col, ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    ui.brush->SetColor(c);

    switch (idx) {
        case 0: {
            // Leaf (Power Saver)
            ui.rt->DrawLine(D2D1::Point2F(cx - 5.5f, cy + 5.5f), D2D1::Point2F(cx + 5.5f, cy - 5.5f), ui.brush, 1.55f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx - 3.5f, cy + 3.5f), D2D1::Point2F(cx - 5.0f, cy - 2.0f), ui.brush, 1.55f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx - 5.0f, cy - 2.0f), D2D1::Point2F(cx + 0.5f, cy - 5.8f), ui.brush, 1.55f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx + 0.5f, cy - 5.8f), D2D1::Point2F(cx + 5.5f, cy - 5.5f), ui.brush, 1.55f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx + 5.5f, cy - 5.5f), D2D1::Point2F(cx + 4.8f, cy + 0.4f), ui.brush, 1.55f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx + 4.8f, cy + 0.4f), D2D1::Point2F(cx + 0.6f, cy + 4.2f), ui.brush, 1.55f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx + 0.6f, cy + 4.2f), D2D1::Point2F(cx - 3.5f, cy + 3.5f), ui.brush, 1.55f, ss);
            break;
        }
        case 1: {
            // Balance Scale (Balanced)
            ui.rt->DrawLine(D2D1::Point2F(cx, cy - 6.0f), D2D1::Point2F(cx, cy + 6.0f), ui.brush, 1.55f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx - 4.0f, cy + 6.0f), D2D1::Point2F(cx + 4.0f, cy + 6.0f), ui.brush, 1.55f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx - 6.2f, cy - 3.4f), D2D1::Point2F(cx + 6.2f, cy - 3.4f), ui.brush, 1.55f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx - 6.2f, cy - 3.4f), D2D1::Point2F(cx - 7.6f, cy + 1.4f), ui.brush, 1.4f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx - 6.2f, cy - 3.4f), D2D1::Point2F(cx - 4.4f, cy + 1.4f), ui.brush, 1.4f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx - 7.6f, cy + 1.4f), D2D1::Point2F(cx - 4.4f, cy + 1.4f), ui.brush, 1.4f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx + 6.2f, cy - 3.4f), D2D1::Point2F(cx + 4.4f, cy + 1.4f), ui.brush, 1.4f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx + 6.2f, cy - 3.4f), D2D1::Point2F(cx + 7.6f, cy + 1.4f), ui.brush, 1.4f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx + 4.4f, cy + 1.4f), D2D1::Point2F(cx + 7.6f, cy + 1.4f), ui.brush, 1.4f, ss);
            break;
        }
        case 2: {
            // Up-right Trend Arrow (High Performance)
            ui.rt->DrawLine(D2D1::Point2F(cx - 6.2f, cy + 4.6f), D2D1::Point2F(cx - 1.4f, cy - 0.2f), ui.brush, 1.6f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx - 1.4f, cy - 0.2f), D2D1::Point2F(cx + 1.2f, cy + 2.2f), ui.brush, 1.6f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx + 1.2f, cy + 2.2f), D2D1::Point2F(cx + 6.2f, cy - 4.4f), ui.brush, 1.6f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx + 2.2f, cy - 4.4f), D2D1::Point2F(cx + 6.2f, cy - 4.4f), ui.brush, 1.6f, ss);
            ui.rt->DrawLine(D2D1::Point2F(cx + 6.2f, cy - 4.4f), D2D1::Point2F(cx + 6.2f, cy - 0.4f), ui.brush, 1.6f, ss);
            break;
        }
        case 3:
        default: {
            // Speedometer / Gauge (Ultimate Performance)
            icons::DrawTweakIcon(ui, IconType::Gauge, r, col, 1.6f);
            break;
        }
    }
}

void DrawTactileIceBtn(const UiResources& ui,
                       ID2D1LinearGradientBrush* brIce,
                       ID2D1LinearGradientBrush* brIceHover,
                       const D2D1_RECT_F& r,
                       float radius,
                       bool hovered,
                       bool pressed,
                       bool disabled) noexcept {
    if (disabled) {
        draw::FillRoundRect(ui, r, radius, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, r, radius, Theme::BORDER_DEFAULT, 1.0f);
        return;
    }
    if (pressed) {
        draw::FillRoundRect(ui, r, radius, Theme::TURBO_PURGE_ICE_PRESSED_BG);
        draw::DrawRoundRect(ui, r, radius, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.1f);
        return;
    }
    if (hovered) {
        FillRoundRectCached(ui, brIceHover, r, radius, Theme::TURBO_PURGE_ICE_HOVER_TOP);
        draw::DrawRoundRect(ui, r, radius, Theme::TURBO_PURGE_ICE_HOVER_BORDER, 1.1f);
    } else {
        FillRoundRectCached(ui, brIce, r, radius, Theme::TURBO_PURGE_ICE_TOP);
        draw::DrawRoundRect(ui, r, radius, Theme::TURBO_PURGE_ICE_BORDER, 1.1f);
    }
    if (r.right - r.left > radius * 2.0f) {
        draw::DrawLine(ui, r.left + radius, r.top + 1.0f, r.right - radius, r.top + 1.0f, Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
    }
}

} // namespace

HomeView::HomeView()
    : osShortBadge_(L"Win 64-bit"),
      osNameDisplay_(L"Windows 64-bit"),
      osBuildDisplay_(L"64-bit") {
    powerState_.activePreset = PowerPlanPreset::Balanced;
    powerState_.activeFriendlyName = L"Cân bằng";
    RebuildHeaderStrings();
}

HomeView::~HomeView() {
    ReleaseCachedResources();
}

void HomeView::SetCallbacks(HomeViewCallbacks cbs) {
    cbs_ = std::move(cbs);
}

void HomeView::SetSnapshot(const HardwareSnapshot& snap) {
    snap_ = snap;
    if (snap_.totalTweaksCount > 0) {
        enabledTweaks_ = snap_.activeTweaksCount;
        totalTweaks_ = snap_.totalTweaksCount;
    }
    if (snap_.restorePointCount > 0) {
        restorePointCount_ = snap_.restorePointCount;
    }
    if (!snap_.windowsVersionLabel.empty() && osNameDisplay_ == L"Windows 64-bit") {
        osNameDisplay_ = snap_.windowsVersionLabel;
        osShortBadge_ = ShortenOsBadge(osNameDisplay_);
    }
    RebuildHeaderStrings();
}

void HomeView::SetOsAndStatus(const std::wstring& osName,
                              const std::wstring& osBuild,
                              int enabledTweaks,
                              int totalTweaks,
                              int restorePointCount,
                              bool turboActive) {
    if (!osName.empty()) {
        osNameDisplay_ = osName;
        osShortBadge_ = ShortenOsBadge(osName);
    }
    if (!osBuild.empty()) {
        osBuildDisplay_ = osBuild;
    }
    enabledTweaks_ = (std::max)(0, enabledTweaks);
    if (totalTweaks > 0) {
        totalTweaks_ = totalTweaks;
    }
    restorePointCount_ = (std::max)(0, restorePointCount);
    turboActive_ = turboActive;
}

void HomeView::SetTurboActive(bool active) {
    turboActive_ = active;
}

void HomeView::SetTweakCounts(int activeCount, int totalCount) {
    enabledTweaks_ = (std::max)(0, activeCount);
    if (totalCount > 0) {
        totalTweaks_ = totalCount;
    }
}

void HomeView::SetRestorePointCount(int count) {
    restorePointCount_ = (std::max)(0, count);
}

void HomeView::SetLiveRamStats(double usedGB, double totalGB, uint32_t totalProcs) {
    if (totalGB > 0.0) {
        snap_.ramUsedGB = usedGB;
        snap_.ramTotalGB = totalGB;
    }
    if (totalProcs > 0u) {
        snap_.totalProcesses = totalProcs;
    }
    RebuildHeaderStrings();
}

void HomeView::SetLiveEnabled(bool enabled) {
    liveEnabled_ = enabled;
}

void HomeView::SetSelectedMetric(HomeMetricKind kind) {
    if (selectedMetric_ != kind) {
        selectedMetric_ = kind;
        splineDirty_ = true;
    }
}

void HomeView::SetMetricSnapshot(const HomeLiveSample& sample, const MetricRingStats& ring) {
    latestSample_ = sample;
    ringStats_ = ring;
    splineDirty_ = true;
}

void HomeView::SetPowerPlanState(const PowerPlanState& state) {
    powerState_ = state;
}

void HomeView::SetFixedDrives(const std::vector<wchar_t>& drives, wchar_t selectedDrive) {
    if (!drives.empty()) {
        fixedDrives_ = drives;
    } else if (fixedDrives_.empty()) {
        fixedDrives_.push_back(L'C');
    }
    selectedDrive_ = selectedDrive ? selectedDrive : fixedDrives_.front();
}

void HomeView::SetDiskBreakdown(const DiskBreakdownResult& breakdown, bool scanning) {
    diskBreakdown_ = breakdown;
    diskScanning_ = scanning;
}

void HomeView::SetLastCleanedEpoch(uint64_t epochSec) {
    lastCleanedEpochSec_ = epochSec;
}

void HomeView::SetCleanReminderDue(bool due) noexcept {
    cleanReminderDue_ = due;
}

void HomeView::SetBusyAction(const std::wstring& busyLabel) {
    busyActionLabel_ = busyLabel;
}

void HomeView::SetShutdownBadge(bool active, const std::wstring& shortLabel) {
    shutdownActive_ = active;
    if (!shortLabel.empty()) {
        shutdownShortLabel_ = shortLabel;
    } else {
        shutdownShortLabel_ = active ? L"Đang hẹn" : L"Chưa hẹn";
    }
}

void HomeView::SetPerfDiagnosis(const PerfDiagnosisReport& report, bool auditing) {
    perfAuditing_ = auditing;
    if (auditing) {
        perfPanelOpen_ = true;
    } else if (!report.primaryCauseVi.empty()) {
        perfReport_ = report;
        hasPerfReport_ = true;
        perfPanelOpen_ = true;
    }
}

void HomeView::RebuildHeaderStrings() {
    std::wstring cpu = snap_.cpuName.empty() ? L"Đang nhận diện CPU" : snap_.cpuName;
    std::wstring gpu = snap_.gpuName.empty() ? L"Đồ họa hệ thống" : snap_.gpuName;
    std::wstring ram = (snap_.ramTotalGB > 0.1)
        ? (FormatOneDecimal(snap_.ramTotalGB) + L" GB RAM")
        : L"-- GB RAM";
    hwSummaryLine_ = cpu + L"  •  " + gpu + L"  •  " + ram;
}

void HomeView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (!ui.rt || !ui.factory) {
        return;
    }
    if (!roundStrokeStyle_) {
        const auto props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
        ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStrokeStyle_);
    }
    if (!discordClydeGeo_) {
        discordClydeGeo_ = BuildDiscordClydeGeometry(ui.factory);
    }
    if (ui.dw) {
        if (!fontHeader20Bold_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_BOLD,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 20.5f, L"vi-VN", &fontHeader20Bold_);
        }
        if (!fontCardHead145Bold_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_BOLD,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.0f, L"vi-VN", &fontCardHead145Bold_);
        }
        if (!fontMetric26Bold_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_BOLD,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 25.0f, L"vi-VN", &fontMetric26Bold_);
        }
        if (!fontMetric22Bold_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_BOLD,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 21.0f, L"vi-VN", &fontMetric22Bold_);
        }
        if (!fontBtn12Semi_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"vi-VN", &fontBtn12Semi_);
        }
        if (fontBtn12Semi_) {
            const float measured = draw::MeasureTextWidth(ui, L"Tham gia Discord", fontBtn12Semi_, 160.0f);
            if (measured > 20.0f) {
                discordLabelWidth_ = measured;
            }
        }
        if (!fontMicro105_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_MEDIUM,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 10.5f, L"vi-VN", &fontMicro105_);
        }
    }
    if (!brushesReady_) {
        brCardBg_ = CreateVertBrush(ui.rt, Theme::TURBO_PRO_CARD_TOP, Theme::TURBO_PRO_CARD_BOT);
        brCardOn_ = CreateVertBrush(ui.rt, Theme::CARD_BENTO_ON_TOP, Theme::CARD_BENTO_ON_BOT);
        brIceBtn_ = CreateVertBrush(ui.rt, Theme::TURBO_PURGE_ICE_TOP, Theme::TURBO_PURGE_ICE_BOT);
        brIceBtnHover_ = CreateVertBrush(ui.rt, Theme::TURBO_PURGE_ICE_HOVER_TOP, Theme::TURBO_PURGE_ICE_HOVER_BOT);
        brGraphFill_ = CreateVertBrush(ui.rt, Theme::HOME_GRAPH_FILL_TOP, Theme::HOME_GRAPH_FILL_BOT);
        brushesReady_ = true;
    }
}

void HomeView::RebuildSplineGeometryIfNeeded(ID2D1Factory* factory, const D2D1_RECT_F& plotRect) const noexcept {
    if (!factory) {
        return;
    }
    const bool rectChanged =
        std::fabs(cachedSplinePlotRect_.left - plotRect.left) > 0.5f ||
        std::fabs(cachedSplinePlotRect_.top - plotRect.top) > 0.5f ||
        std::fabs(cachedSplinePlotRect_.right - plotRect.right) > 0.5f ||
        std::fabs(cachedSplinePlotRect_.bottom - plotRect.bottom) > 0.5f;
    if (!splineDirty_ && !rectChanged) {
        return;
    }

    SafeRelease(splineLineGeo_);
    SafeRelease(splineAreaGeo_);
    cachedSplinePlotRect_ = plotRect;
    hasSplineEndPt_ = false;
    splineDirty_ = false;

    const float pw = (std::max)(1.0f, plotRect.right - plotRect.left);
    const float ph = (std::max)(1.0f, plotRect.bottom - plotRect.top);

    float yMax = 100.0f;
    if (selectedMetric_ == HomeMetricKind::Ping) {
        const float peak = (std::max)(ringStats_.maxVal, ringStats_.current);
        if (peak <= 40.0f) yMax = 50.0f;
        else if (peak <= 80.0f) yMax = 100.0f;
        else if (peak <= 160.0f) yMax = 200.0f;
        else yMax = std::ceil(peak / 50.0f) * 50.0f;
    }
    cachedSplineYMax_ = yMax;

    const int n = (std::clamp)(ringStats_.count, 0, 60);
    if (n <= 0) {
        return;
    }

    // Build chronological points right-aligned across 60 slots (index 59 = 0s right edge)
    std::array<D2D1_POINT_2F, 60> pts{};
    for (int i = 0; i < n; ++i) {
        const int slot = (60 - n) + i;
        const float tx = static_cast<float>(slot) / 59.0f;
        const float val = (std::clamp)(ringStats_.values[static_cast<size_t>(i)], 0.0f, yMax);
        const float ty = val / yMax;
        pts[static_cast<size_t>(i)] = D2D1::Point2F(
            plotRect.left + tx * pw,
            plotRect.bottom - ty * ph);
    }

    cachedSplineEndPt_ = pts[static_cast<size_t>(n - 1)];
    hasSplineEndPt_ = true;

    if (n == 1) {
        return;
    }

    auto buildBezierSegments = [&](ID2D1GeometrySink* sink) {
        for (int i = 0; i < n - 1; ++i) {
            const D2D1_POINT_2F& p0 = pts[static_cast<size_t>((std::max)(0, i - 1))];
            const D2D1_POINT_2F& p1 = pts[static_cast<size_t>(i)];
            const D2D1_POINT_2F& p2 = pts[static_cast<size_t>(i + 1)];
            const D2D1_POINT_2F& p3 = pts[static_cast<size_t>((std::min)(n - 1, i + 2))];

            // Catmull-Rom to cubic Bezier with vertical clamping so spline never overshoots [0, yMax]
            D2D1_POINT_2F c1 = D2D1::Point2F(
                p1.x + (p2.x - p0.x) / 6.0f,
                (std::clamp)(p1.y + (p2.y - p0.y) / 6.0f, plotRect.top, plotRect.bottom));
            D2D1_POINT_2F c2 = D2D1::Point2F(
                p2.x - (p3.x - p1.x) / 6.0f,
                (std::clamp)(p2.y - (p3.y - p1.y) / 6.0f, plotRect.top, plotRect.bottom));
            sink->AddBezier(D2D1::BezierSegment(c1, c2, p2));
        }
    };

    // Open stroke path
    if (SUCCEEDED(factory->CreatePathGeometry(&splineLineGeo_)) && splineLineGeo_) {
        ComScoped<ID2D1GeometrySink> sink;
        if (SUCCEEDED(splineLineGeo_->Open(&sink.ptr)) && sink.ptr) {
            sink.ptr->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_HOLLOW);
            buildBezierSegments(sink.ptr);
            sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
            if (FAILED(sink.ptr->Close())) {
                SafeRelease(splineLineGeo_);
            }
        } else {
            SafeRelease(splineLineGeo_);
        }
    }

    // Closed area fill path
    if (SUCCEEDED(factory->CreatePathGeometry(&splineAreaGeo_)) && splineAreaGeo_) {
        ComScoped<ID2D1GeometrySink> sink;
        if (SUCCEEDED(splineAreaGeo_->Open(&sink.ptr)) && sink.ptr) {
            sink.ptr->BeginFigure(D2D1::Point2F(pts[0].x, plotRect.bottom), D2D1_FIGURE_BEGIN_FILLED);
            sink.ptr->AddLine(pts[0]);
            buildBezierSegments(sink.ptr);
            sink.ptr->AddLine(D2D1::Point2F(pts[static_cast<size_t>(n - 1)].x, plotRect.bottom));
            sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);
            if (FAILED(sink.ptr->Close())) {
                SafeRelease(splineAreaGeo_);
            }
        } else {
            SafeRelease(splineAreaGeo_);
        }
    }
}

void HomeView::ReleaseCachedResources() noexcept {
    SafeRelease(roundStrokeStyle_);
    SafeRelease(splineLineGeo_);
    SafeRelease(splineAreaGeo_);
    SafeRelease(discordClydeGeo_);
    SafeRelease(fontHeader20Bold_);
    SafeRelease(fontCardHead145Bold_);
    SafeRelease(fontMetric26Bold_);
    SafeRelease(fontMetric22Bold_);
    SafeRelease(fontBtn12Semi_);
    SafeRelease(fontMicro105_);
    SafeRelease(brCardBg_);
    SafeRelease(brCardOn_);
    SafeRelease(brIceBtn_);
    SafeRelease(brIceBtnHover_);
    SafeRelease(brGraphFill_);
    brushesReady_ = false;
    splineDirty_ = true;
}

HomeView::LayoutMetrics HomeView::ComputeLayout(const D2D1_RECT_F& bounds) const noexcept {
    LayoutMetrics m{};
    // Guarantee clean 22px horizontal window edge margin without double-padding GetContentBounds()
    const float extraPadX = (bounds.left < kMarginX) ? (kMarginX - bounds.left) : 0.0f;
    const float x0 = bounds.left + extraPadX;
    const float x1 = (std::max)(x0 + 420.0f, bounds.right - extraPadX);
    const float innerW = x1 - x0;
    const float y0 = bounds.top;
    const float bodyBottom = (std::max)(y0 + 380.0f, bounds.bottom - kViewportBottomMargin);

    // 1. Compact Header (h = 38px)
    m.headerRect = D2D1::RectF(x0, y0, x1, y0 + 38.0f);
    {
        const float pillH = 26.0f;
        const float pTop = y0 + (38.0f - pillH) * 0.5f;
        const float turboW = 144.0f;
        const float osW = 94.0f;
        m.headerTurboPill = D2D1::RectF(x1 - turboW, pTop, x1, pTop + pillH);
        m.headerOsPill = D2D1::RectF(m.headerTurboPill.left - 8.0f - osW, pTop, m.headerTurboPill.left - 8.0f, pTop + pillH);
    }

    // 2. 100% Dynamic 2-Column Balanced Bento Body (scales cleanly from 1260x780 down to clamped screens!)
    const float bodyTop = m.headerRect.bottom + 8.0f;
    const float availH = (std::max)(360.0f, bodyBottom - bodyTop);
    const float usableRowH = (std::max)(320.0f, availH - kRowGap * 2.0f);
    float row1H = std::floor(usableRowH * 0.472f);
    float row2H = std::floor(usableRowH * 0.256f);
    float row3H = usableRowH - row1H - row2H;
    // Enforce clean minimums on short workAreas while keeping exact sum == usableRowH
    if (row2H < 114.0f) {
        const float need = 114.0f - row2H;
        row2H = 114.0f;
        row1H = (std::max)(176.0f, row1H - need);
    }
    if (row3H < 116.0f) {
        const float need = 116.0f - row3H;
        row3H = 116.0f;
        row1H = (std::max)(176.0f, row1H - need);
    }

    const float leftW = std::floor((innerW - kColGap) * kLeftColRatio);
    const float lx0 = x0;
    const float lx1 = (std::min)(x1 - 300.0f, lx0 + leftW);
    const float rx0 = lx1 + kColGap;
    const float rx1 = x1;

    const float r1Top = bodyTop;
    const float r2Top = r1Top + row1H + kRowGap;
    const float r3Top = r2Top + row2H + kRowGap;

    // Left Column Cards
    m.l1Card = D2D1::RectF(lx0, r1Top, lx1, r1Top + row1H);
    m.l2Card = D2D1::RectF(lx0, r2Top, lx1, r2Top + row2H);
    m.l3Card = D2D1::RectF(lx0, r3Top, lx1, r3Top + row3H);

    // L1 internal controls (chart expands both horizontally & vertically on 1260x780)
    {
        const float padX = 16.0f;
        const float topBarY = m.l1Card.top + 12.0f;
        const float pillH = 26.0f;
        const float liveW = 92.0f;
        m.liveToggleRect = D2D1::RectF(m.l1Card.right - padX - liveW, topBarY, m.l1Card.right - padX, topBarY + pillH);

        const float segW = 48.0f;
        const float segRight = m.liveToggleRect.left - 8.0f;
        const float segLeft = segRight - segW * 4.0f;
        for (int i = 0; i < 4; ++i) {
            const float l = segLeft + static_cast<float>(i) * segW;
            m.metricTabRects[static_cast<size_t>(i)] = D2D1::RectF(l, topBarY, l + segW, topBarY + pillH);
        }

        // "Chẩn đoán độ giật" pill right-aligned on the readout strip
        const float auditW = 136.0f;
        const float auditH = 24.0f;
        m.perfAuditBtn = D2D1::RectF(
            m.l1Card.right - padX - auditW,
            m.l1Card.top + 45.0f,
            m.l1Card.right - padX,
            m.l1Card.top + 45.0f + auditH);

        // Chart plotting canvas (room for readout above, X-labels + stats below)
        m.chartPlotRect = D2D1::RectF(
            m.l1Card.left + padX + 34.0f,
            m.l1Card.top + 78.0f,
            m.l1Card.right - padX - 6.0f,
            (std::max)(m.l1Card.top + 124.0f, m.l1Card.bottom - 38.0f));

        // Inline diagnosis overlay card inside L1 chart zone (zero vertical bloat)
        m.perfOverlayRect = D2D1::RectF(
            m.l1Card.left + padX,
            m.l1Card.top + 74.0f,
            m.l1Card.right - padX,
            (std::max)(m.l1Card.top + 168.0f, m.l1Card.bottom - 10.0f));
        m.perfCloseBtn = D2D1::RectF(
            m.perfOverlayRect.right - 28.0f,
            m.perfOverlayRect.top + 7.0f,
            m.perfOverlayRect.right - 8.0f,
            m.perfOverlayRect.top + 27.0f);
        const float ovBtnH = 26.0f;
        const float ovBtnY = m.perfOverlayRect.bottom - 9.0f - ovBtnH;
        m.perfRerunBtn = D2D1::RectF(
            m.perfOverlayRect.right - 10.0f - 68.0f,
            ovBtnY,
            m.perfOverlayRect.right - 10.0f,
            ovBtnY + ovBtnH);
        const float maxActW = (std::max)(96.0f, (m.perfRerunBtn.left - 8.0f) - (m.perfOverlayRect.left + 10.0f));
        const float actW = (std::min)(192.0f, maxActW);
        m.perfActionBtn = D2D1::RectF(
            m.perfOverlayRect.left + 10.0f,
            ovBtnY,
            m.perfOverlayRect.left + 10.0f + actW,
            ovBtnY + ovBtnH);
    }

    // L2 2x2 Quick Actions (dynamic button height fills L2 cleanly at any height)
    {
        const float padX = 16.0f;
        const float padBot = 12.0f;
        const float gapX = 10.0f;
        const float gapY = 8.0f;
        const float btnW = (m.l2Card.right - m.l2Card.left - padX * 2.0f - gapX) * 0.5f;
        const float startY = m.l2Card.top + 38.0f;
        const float availBtnH = (std::max)(60.0f, m.l2Card.bottom - padBot - startY - gapY);
        const float btnH = (std::clamp)(std::floor(availBtnH * 0.5f), 29.0f, 44.0f);
        const float totalGridH = btnH * 2.0f + gapY;
        const float gridTop = startY + (std::max)(0.0f, ((m.l2Card.bottom - padBot) - startY - totalGridH) * 0.5f);
        for (int i = 0; i < 4; ++i) {
            const int r = i / 2;
            const int c = i % 2;
            const float l = m.l2Card.left + padX + static_cast<float>(c) * (btnW + gapX);
            const float t = gridTop + static_cast<float>(r) * (btnH + gapY);
            m.quickActionRects[static_cast<size_t>(i)] = D2D1::RectF(l, t, l + btnW, t + btnH);
        }
    }

    // L3 2x2 Power Plans (dynamic button height fills L3 cleanly at any height)
    {
        const float padX = 16.0f;
        const float padBot = 12.0f;
        const float gapX = 10.0f;
        const float gapY = 8.0f;
        const float btnW = (m.l3Card.right - m.l3Card.left - padX * 2.0f - gapX) * 0.5f;
        const float startY = m.l3Card.top + 38.0f;
        const float availBtnH = (std::max)(64.0f, m.l3Card.bottom - padBot - startY - gapY);
        const float btnH = (std::clamp)(std::floor(availBtnH * 0.5f), 30.0f, 46.0f);
        const float totalGridH = btnH * 2.0f + gapY;
        const float gridTop = startY + (std::max)(0.0f, ((m.l3Card.bottom - padBot) - startY - totalGridH) * 0.5f);
        for (int i = 0; i < 4; ++i) {
            const int r = i / 2;
            const int c = i % 2;
            const float l = m.l3Card.left + padX + static_cast<float>(c) * (btnW + gapX);
            const float t = gridTop + static_cast<float>(r) * (btnH + gapY);
            m.powerPlanRects[static_cast<size_t>(i)] = D2D1::RectF(l, t, l + btnW, t + btnH);
        }
    }

    // Right Column Cards
    m.r1Card = D2D1::RectF(rx0, r1Top, rx1, r1Top + row1H);
    m.r2Card = D2D1::RectF(rx0, r2Top, rx1, r2Top + row2H);
    m.r3Card = D2D1::RectF(rx0, r3Top, rx1, r3Top + row3H);

    // R1 Disk Breakdown controls (scales bar, legend spacing & bottom strip gracefully with row1H)
    {
        const float padX = 16.0f;
        const float hdrY = m.r1Card.top + 12.0f;
        const float extraH = (std::max)(0.0f, row1H - 232.0f);
        m.diskCleanBtn = D2D1::RectF(m.r1Card.right - padX - 70.0f, hdrY, m.r1Card.right - padX, hdrY + 26.0f);

        m.drivePillCount = (std::min)(kMaxDrivePills, static_cast<int>(fixedDrives_.size()));
        float dx = m.r1Card.left + padX + 68.0f;
        for (int i = 0; i < m.drivePillCount; ++i) {
            if (dx + 34.0f > m.diskCleanBtn.left - 8.0f) {
                m.drivePillCount = i;
                break;
            }
            m.drivePillRects[static_cast<size_t>(i)] = D2D1::RectF(dx, hdrY + 1.0f, dx + 34.0f, hdrY + 25.0f);
            dx += 34.0f + 5.0f;
        }

        const float barTop = m.r1Card.top + 80.0f + std::floor(extraH * 0.22f);
        const float barH = 14.0f + (std::min)(4.0f, std::floor(extraH * 0.12f));
        m.diskBarRect = D2D1::RectF(m.r1Card.left + padX, barTop, m.r1Card.right - padX, barTop + barH);

        // Bottom strip: Free box + Last cleaned box + Partitions shortcut button
        const float stripH = (std::clamp)(44.0f + std::floor(extraH * 0.18f), 40.0f, 50.0f);
        const float stripTop = m.r1Card.bottom - 14.0f - stripH;
        const float gap = 8.0f;
        const float partBtnW = (std::clamp)(std::floor((rx1 - rx0) * 0.225f), 96.0f, 114.0f);
        const float boxesW = (m.r1Card.right - m.r1Card.left) - padX * 2.0f - partBtnW - gap * 2.0f;
        const float boxW = boxesW * 0.5f;
        m.diskInfoFreeBox = D2D1::RectF(m.r1Card.left + padX, stripTop, m.r1Card.left + padX + boxW, stripTop + stripH);
        m.diskInfoCleanBox = D2D1::RectF(m.diskInfoFreeBox.right + gap, stripTop, m.diskInfoFreeBox.right + gap + boxW, stripTop + stripH);
        m.diskPartitionsBtn = D2D1::RectF(m.diskInfoCleanBox.right + gap, stripTop, m.r1Card.right - padX, stripTop + stripH);
    }

    // R2 OS & Status 3 clickable chips (Tối ưu | Khôi phục | Hẹn giờ)
    {
        const float padX = 16.0f;
        const float gap = 8.0f;
        const float chipH = (std::clamp)(std::floor(row2H - 80.0f), 36.0f, 48.0f);
        const float chipTop = m.r2Card.bottom - 13.0f - chipH;
        const float chipW = (m.r2Card.right - m.r2Card.left - padX * 2.0f - gap * 2.0f) / 3.0f;
        m.statusTweaksChip = D2D1::RectF(m.r2Card.left + padX, chipTop, m.r2Card.left + padX + chipW, chipTop + chipH);
        m.statusRestoreChip = D2D1::RectF(m.statusTweaksChip.right + gap, chipTop, m.statusTweaksChip.right + gap + chipW, chipTop + chipH);
        m.statusShutdownChip = D2D1::RectF(m.statusRestoreChip.right + gap, chipTop, m.r2Card.right - padX, chipTop + chipH);
    }

    // R3 Updates & Community buttons (scales cleanly with row3H)
    {
        const float padX = 16.0f;
        const float gap = 10.0f;
        const float btnH = (std::clamp)(std::floor(row3H - 94.0f), 32.0f, 38.0f);
        const float btnTop = m.r3Card.bottom - 14.0f - btnH;
        const float btnW = (m.r3Card.right - m.r3Card.left - padX * 2.0f - gap) * 0.5f;
        m.checkUpdatesBtn = D2D1::RectF(m.r3Card.left + padX, btnTop, m.r3Card.left + padX + btnW, btnTop + btnH);
        m.openDiscordBtn = D2D1::RectF(m.checkUpdatesBtn.right + gap, btnTop, m.r3Card.right - padX, btnTop + btnH);

        // Compact inline "Điều khoản & Chính sách" pill right-aligned on subtitle row 2 (clamped above buttons)
        const float legalW = 138.0f;
        const float legalH = 21.0f;
        const float legalBot = (std::min)(btnTop - 5.0f, m.r3Card.top + 75.0f);
        const float legalTop = (std::max)(m.r3Card.top + 48.0f, legalBot - legalH);
        m.openLegalBtn = D2D1::RectF(m.r3Card.right - padX - legalW, legalTop, m.r3Card.right - padX, legalBot);
    }

    return m;
}

HomeView::HitResult HomeView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (draw::PointInRect(x, y, m.headerTurboPill)) {
        return {HitKind::HeaderTurboPill, 0};
    }
    for (int i = 0; i < 4; ++i) {
        if (draw::PointInRect(x, y, m.metricTabRects[static_cast<size_t>(i)])) {
            return {HitKind::MetricTab, i};
        }
    }
    if (draw::PointInRect(x, y, m.liveToggleRect)) {
        return {HitKind::LiveTogglePill, 0};
    }
    if (draw::PointInRect(x, y, m.perfAuditBtn)) {
        return {HitKind::PerfAuditBtn, 0};
    }
    if (perfPanelOpen_) {
        if (draw::PointInRect(x, y, m.perfCloseBtn)) {
            return {HitKind::PerfCloseBtn, 0};
        }
        if (!perfAuditing_) {
            if (draw::PointInRect(x, y, m.perfRerunBtn)) {
                return {HitKind::PerfRerunBtn, 0};
            }
            if (hasPerfReport_ &&
                !perfReport_.recommendedActionId.empty() &&
                perfReport_.recommendedActionId != "ok" &&
                draw::PointInRect(x, y, m.perfActionBtn)) {
                return {HitKind::PerfActionBtn, 0};
            }
        }
    }
    if (busyActionLabel_.empty()) {
        for (int i = 0; i < 4; ++i) {
            if (draw::PointInRect(x, y, m.quickActionRects[static_cast<size_t>(i)])) {
                return {HitKind::QuickAction, i};
            }
        }
        for (int i = 0; i < 4; ++i) {
            if (draw::PointInRect(x, y, m.powerPlanRects[static_cast<size_t>(i)])) {
                return {HitKind::PowerPlanCard, i};
            }
        }
        if (draw::PointInRect(x, y, m.diskCleanBtn)) {
            return {HitKind::DiskCleanBtn, 0};
        }
    }
    for (int i = 0; i < m.drivePillCount; ++i) {
        if (draw::PointInRect(x, y, m.drivePillRects[static_cast<size_t>(i)])) {
            return {HitKind::DrivePill, i};
        }
    }
    if (draw::PointInRect(x, y, m.diskPartitionsBtn)) {
        return {HitKind::OpenPartitionsBtn, 0};
    }
    if (draw::PointInRect(x, y, m.statusTweaksChip)) {
        return {HitKind::StatusTweaksChip, 0};
    }
    if (draw::PointInRect(x, y, m.statusRestoreChip)) {
        return {HitKind::StatusRestoreChip, 0};
    }
    if (draw::PointInRect(x, y, m.statusShutdownChip)) {
        return {HitKind::StatusShutdownChip, 0};
    }
    if (draw::PointInRect(x, y, m.openLegalBtn)) {
        return {HitKind::OpenLegalBtn, 0};
    }
    if (draw::PointInRect(x, y, m.checkUpdatesBtn)) {
        return {HitKind::CheckUpdatesBtn, 0};
    }
    if (draw::PointInRect(x, y, m.openDiscordBtn)) {
        return {HitKind::OpenDiscordBtn, 0};
    }
    return {};
}

void HomeView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }
    EnsureCachedResources(ui);
    const LayoutMetrics m = ComputeLayout(bounds);
    RebuildSplineGeometryIfNeeded(ui.factory, m.chartPlotRect);

    ui.rt->PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_ALIASED);
    RenderHeader(ui, m);
    RenderL1Performance(ui, m);
    RenderL2QuickActions(ui, m);
    RenderL3PowerPlans(ui, m);
    RenderR1Disk(ui, m);
    RenderR2OsStatus(ui, m);
    RenderR3Updates(ui, m);
    ui.rt->PopAxisAlignedClip();
}

void HomeView::RenderHeader(const UiResources& ui, const LayoutMetrics& m) const {
    const float leftMax = (std::max)(m.headerRect.left + 200.0f, m.headerOsPill.left - 12.0f);
    IDWriteTextFormat* hdrFmt = fontHeader20Bold_ ? fontHeader20Bold_ : ui.fontTitle;
    draw::DrawTextClipped(
        ui, L"Tổng quan hệ thống", hdrFmt,
        D2D1::RectF(m.headerRect.left, m.headerRect.top - 2.0f, leftMax, m.headerRect.top + 22.0f),
        Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextEllipsis(
        ui, hwSummaryLine_, ui.fontSmall,
        D2D1::RectF(m.headerRect.left, m.headerRect.top + 22.0f, leftMax, m.headerRect.bottom + 2.0f),
        Theme::HEADER_SUBTITLE, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // OS Short Pill (ellipsis-trimmed to prevent overflow at any DPI)
    draw::FillRoundRect(ui, m.headerOsPill, 13.0f, Theme::HEADER_PILL_BG);
    draw::DrawRoundRect(ui, m.headerOsPill, 13.0f, Theme::PILL_HW_BORDER, 1.0f);
    draw::DrawTextEllipsis(
        ui, osShortBadge_, ui.fontBadge,
        D2D1::RectF(m.headerOsPill.left + 6.0f, m.headerOsPill.top, m.headerOsPill.right - 6.0f, m.headerOsPill.bottom),
        Theme::PILL_HW_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Clickable Turbo Status Pill
    const bool tHov = (hover_.kind == HitKind::HeaderTurboPill);
    const D2D1_COLOR_F tBg = turboActive_
        ? Theme::RISK_SAFE_BG
        : (tHov ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD);
    const D2D1_COLOR_F tBd = turboActive_
        ? Theme::TURBO_BANNER_BORDER
        : (tHov ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);
    const D2D1_COLOR_F tFg = turboActive_ ? Theme::RISK_SAFE_TEXT : Theme::TEXT_SECONDARY;
    draw::FillRoundRect(ui, m.headerTurboPill, 13.0f, tBg);
    draw::DrawRoundRect(ui, m.headerTurboPill, 13.0f, tBd, 1.0f);
    const float tcy = (m.headerTurboPill.top + m.headerTurboPill.bottom) * 0.5f;
    draw::FillCircle(ui, m.headerTurboPill.left + 13.0f, tcy, 3.2f,
        turboActive_ ? Theme::TURBO_DOT_ACTIVE : Theme::TEXT_MUTED);
    draw::DrawTextClipped(
        ui, turboActive_ ? L"Overdrive: Đang bật" : L"Overdrive: Đang tắt", ui.fontBadge,
        D2D1::RectF(m.headerTurboPill.left + 21.0f, m.headerTurboPill.top, m.headerTurboPill.right - 8.0f, m.headerTurboPill.bottom),
        tFg, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void HomeView::RenderL1Performance(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& c = m.l1Card;
    DrawCardShadowAndSurface(ui, brCardBg_, c);

    const float padX = 16.0f;
    const float hdrCy = c.top + 25.0f;
    DrawActivityIcon(ui, D2D1::RectF(c.left + padX, hdrCy - 8.0f, c.left + padX + 16.0f, hdrCy + 8.0f),
        Theme::ICON_STROKE, roundStrokeStyle_);
    draw::DrawTextClipped(
        ui, L"Hiệu năng thời gian thực", fontCardHead145Bold_ ? fontCardHead145Bold_ : ui.fontHeading,
        D2D1::RectF(c.left + padX + 22.0f, c.top + 12.0f, m.metricTabRects[0].left - 8.0f, c.top + 38.0f),
        Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // 4 Segmented Metric Pills (CPU | GPU | RAM | PING)
    const D2D1_RECT_F segWrap = D2D1::RectF(
        m.metricTabRects[0].left - 2.0f, m.metricTabRects[0].top - 2.0f,
        m.metricTabRects[3].right + 2.0f, m.metricTabRects[3].bottom + 2.0f);
    draw::FillRoundRect(ui, segWrap, 9.0f, Theme::SEG_WRAP_BG);
    for (int i = 0; i < 4; ++i) {
        const D2D1_RECT_F& tr = m.metricTabRects[static_cast<size_t>(i)];
        const bool active = (static_cast<int>(selectedMetric_) == i);
        const bool hov = (!active && hover_.kind == HitKind::MetricTab && hover_.index == i);
        if (active) {
            draw::FillRoundRect(ui, tr, 7.0f, Theme::BG_CARD);
            draw::DrawRoundRect(ui, tr, 7.0f, Theme::SEG_ACTIVE_BORDER, 1.0f);
        } else if (hov) {
            draw::FillRoundRect(ui, tr, 7.0f, Theme::WithAlpha(Theme::BG_CARD, 0.55f));
        }
        draw::DrawTextClipped(
            ui, kMetricTabLabels[static_cast<size_t>(i)], ui.fontBadge, tr,
            active ? Theme::SIDEBAR_ACTIVE_TEXT : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Live Toggle Pill
    {
        const D2D1_RECT_F& lr = m.liveToggleRect;
        const bool hov = (hover_.kind == HitKind::LiveTogglePill);
        draw::FillRoundRect(ui, lr, 13.0f, liveEnabled_ ? Theme::RISK_SAFE_BG : Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, lr, 13.0f,
            liveEnabled_ ? Theme::TURBO_BANNER_BORDER : (hov ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT), 1.0f);
        const float lcy = (lr.top + lr.bottom) * 0.5f;
        if (liveEnabled_) {
            draw::FillCircle(ui, lr.left + 12.0f, lcy, 3.2f, Theme::TURBO_DOT_ACTIVE);
        } else {
            draw::DrawCircle(ui, lr.left + 12.0f, lcy, 3.0f, Theme::TEXT_MUTED, 1.3f);
        }
        draw::DrawTextClipped(
            ui, liveEnabled_ ? L"Trực tiếp" : L"Tạm dừng", ui.fontBadge,
            D2D1::RectF(lr.left + 18.0f, lr.top, lr.right - 6.0f, lr.bottom),
            liveEnabled_ ? Theme::RISK_SAFE_TEXT : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Large Current Metric Readout + Concise Secondary Note
    std::wstring bigReadout;
    std::wstring subNote;
    std::wstring statsLine;
    const auto fmtVal = [&](float v) -> std::wstring {
        if (selectedMetric_ == HomeMetricKind::Ping) {
            return std::to_wstring(static_cast<int>(std::llround((std::max)(0.0f, v)))) + L" ms";
        }
        return std::to_wstring(static_cast<int>(std::llround((std::clamp)(v, 0.0f, 100.0f)))) + L"%";
    };

    switch (selectedMetric_) {
        case HomeMetricKind::Cpu: {
            if (ringStats_.count <= 0) {
                bigReadout = L"--%";
            } else {
                const float dispCpu = latestSample_.cpuValid ? latestSample_.cpuPct : ringStats_.current;
                bigReadout = std::to_wstring(static_cast<int>(std::llround((std::clamp)(dispCpu, 0.0f, 100.0f)))) + L"%";
            }
            if (latestSample_.cpuTempC > 1.0f && latestSample_.cpuFreqGHz > 0.05) {
                subNote = std::to_wstring(static_cast<int>(std::llround(latestSample_.cpuTempC))) + L"°C  •  " +
                    FormatTwoDecimals(latestSample_.cpuFreqGHz) + L" GHz";
            } else if (latestSample_.cpuFreqGHz > 0.05) {
                subNote = L"Xung nhịp: " + FormatTwoDecimals(latestSample_.cpuFreqGHz) + L" GHz";
            } else {
                subNote = L"Tải bộ xử lý trung tâm";
            }
            break;
        }
        case HomeMetricKind::Gpu: {
            bigReadout = (ringStats_.count > 0)
                ? (std::to_wstring(static_cast<int>(std::llround((std::clamp)(latestSample_.gpuPct, 0.0f, 100.0f)))) + L"%")
                : L"--%";
            subNote = snap_.gpuName.empty() ? L"Tải bộ xử lý đồ họa (PDH)" : snap_.gpuName;
            break;
        }
        case HomeMetricKind::Ram: {
            bigReadout = (ringStats_.count > 0)
                ? (std::to_wstring(static_cast<int>(std::llround((std::clamp)(latestSample_.ramPct, 0.0f, 100.0f)))) + L"%")
                : L"--%";
            if (snap_.ramTotalGB > 0.1) {
                subNote = FormatOneDecimal(snap_.ramUsedGB) + L" / " + FormatOneDecimal(snap_.ramTotalGB) + L" GB đang sử dụng";
            } else {
                subNote = L"Bộ nhớ vật lý đang dùng";
            }
            break;
        }
        case HomeMetricKind::Ping: {
            bigReadout = (latestSample_.pingMs >= 0)
                ? (std::to_wstring(latestSample_.pingMs) + L" ms")
                : L"-- ms";
            subNote = L"Độ trễ mạng phản hồi trực tiếp";
            break;
        }
    }

    draw::DrawTextClipped(
        ui, bigReadout, fontMetric26Bold_ ? fontMetric26Bold_ : ui.fontBigMetric,
        D2D1::RectF(c.left + padX, c.top + 42.0f, c.left + padX + 106.0f, c.top + 72.0f),
        Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextEllipsis(
        ui, subNote, ui.fontSmall,
        D2D1::RectF(c.left + padX + 108.0f, c.top + 47.0f, m.perfAuditBtn.left - 10.0f, c.top + 70.0f),
        Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // "Chẩn đoán độ giật" pill button
    {
        const D2D1_RECT_F& ab = m.perfAuditBtn;
        const bool hov = (hover_.kind == HitKind::PerfAuditBtn);
        const bool prs = (pressed_.kind == HitKind::PerfAuditBtn);
        const bool active = perfPanelOpen_ || perfAuditing_;
        const D2D1_COLOR_F bg = prs
            ? Theme::ACCENT_SOFT_BG
            : (active ? Theme::HEADER_PILL_BG : (hov ? Theme::BTN_SEC_HOVER_BG : Theme::BTN_SEC_BG));
        const D2D1_COLOR_F bd = (active || hov || prs) ? Theme::BORDER_ACTIVE : Theme::BTN_SEC_BORDER;
        const D2D1_COLOR_F fg = perfAuditing_ ? Theme::TEXT_SECONDARY : Theme::BTN_SEC_TEXT;
        draw::FillRoundRect(ui, ab, 12.0f, bg);
        draw::DrawRoundRect(ui, ab, 12.0f, bd, 1.0f);
        draw::DrawTextEllipsis(
            ui,
            perfAuditing_ ? L"Đang đo..." : L"Chẩn đoán độ giật",
            ui.fontBadge,
            D2D1::RectF(ab.left + 8.0f, ab.top, ab.right - 8.0f, ab.bottom),
            fg,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    if (perfPanelOpen_) {
        const D2D1_RECT_F& ov = m.perfOverlayRect;
        draw::FillRoundRect(ui, ov, 11.0f, Theme::W54_REPORT_CARD_BG);
        draw::DrawRoundRect(ui, ov, 11.0f, Theme::W54_REPORT_CARD_BORDER, 1.0f);

        // Close "×" button
        {
            const bool chov = (hover_.kind == HitKind::PerfCloseBtn);
            if (chov) {
                draw::FillRoundRect(ui, m.perfCloseBtn, 6.0f, Theme::ROW_HOVER);
            }
            const float cx = (m.perfCloseBtn.left + m.perfCloseBtn.right) * 0.5f;
            const float cy = (m.perfCloseBtn.top + m.perfCloseBtn.bottom) * 0.5f;
            const D2D1_COLOR_F xCol = chov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY;
            draw::DrawLine(ui, cx - 4.0f, cy - 4.0f, cx + 4.0f, cy + 4.0f, xCol, 1.5f);
            draw::DrawLine(ui, cx + 4.0f, cy - 4.0f, cx - 4.0f, cy + 4.0f, xCol, 1.5f);
        }

        const float oxL = ov.left + 12.0f;
        const float oxR = ov.right - 12.0f;
        IDWriteTextFormat* microFmt = fontMicro105_ ? fontMicro105_ : ui.fontBadge;

        if (perfAuditing_) {
            draw::DrawTextEllipsis(
                ui, L"Đang chẩn đoán nguyên nhân giật lag...",
                fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontCardTitle,
                D2D1::RectF(oxL, ov.top + 12.0f, m.perfCloseBtn.left - 8.0f, ov.top + 32.0f),
                Theme::ACCENT_TEXT, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            draw::DrawTextEllipsis(
                ui, L"Đang lấy mẫu DPC/Interrupt, RAM Commit, Page Reads, xung nhịp CPU, bộ nhớ GPU dùng chung và hàng đợi ổ đĩa (~2 giây).",
                ui.fontSmall,
                D2D1::RectF(oxL, ov.top + 36.0f, oxR, ov.bottom - 14.0f),
                Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
        } else if (hasPerfReport_) {
            const bool isOk = (perfReport_.recommendedActionId.empty() || perfReport_.recommendedActionId == "ok");
            const D2D1_COLOR_F dotCol = isOk
                ? Theme::STATUS_OK
                : (perfReport_.thermalOrPowerThrottled ? Theme::SD33_DANGER_SOFT_TEXT : Theme::SD33_WARN_TEXT);

            const float headCy = ov.top + 18.0f;
            draw::FillCircle(ui, oxL + 4.0f, headCy, 4.0f, dotCol);
            draw::DrawTextEllipsis(
                ui, perfReport_.primaryCauseVi,
                fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontCardTitle,
                D2D1::RectF(oxL + 14.0f, ov.top + 8.0f, m.perfCloseBtn.left - 8.0f, ov.top + 28.0f),
                Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            // Evidence metrics strip
            wchar_t metricBuf[160]{};
            std::swprintf(metricBuf, 160,
                L"DPC %.1f%%  •  RAM Commit %.0f%%  •  Disk Q %.2f  •  CPU %u MHz",
                perfReport_.dpcTimePct,
                perfReport_.committedPct,
                perfReport_.diskQueueLength,
                static_cast<unsigned int>(perfReport_.cpuCurrentMHz));
            draw::DrawTextEllipsis(
                ui, metricBuf, microFmt,
                D2D1::RectF(oxL, ov.top + 29.0f, oxR, ov.top + 45.0f),
                Theme::ACCENT_TEXT, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            // Plain-Vietnamese detail
            draw::DrawTextEllipsis(
                ui, perfReport_.detailVi, ui.fontSmall,
                D2D1::RectF(oxL, ov.top + 46.0f, oxR, m.perfActionBtn.top - 6.0f),
                Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);

            // 1-click recommended action or OK badge
            if (!isOk) {
                const bool aHov = (hover_.kind == HitKind::PerfActionBtn);
                const bool aPrs = (pressed_.kind == HitKind::PerfActionBtn);
                DrawTactileIceBtn(ui, brIceBtn_, brIceBtnHover_, m.perfActionBtn, 8.0f, aHov, aPrs, false);
                const std::wstring actLabel = perfReport_.recommendedActionLabelVi.empty()
                    ? L"Khắc phục ngay"
                    : perfReport_.recommendedActionLabelVi;
                draw::DrawTextEllipsis(
                    ui, actLabel, fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontBadge,
                    D2D1::RectF(m.perfActionBtn.left + 8.0f, m.perfActionBtn.top, m.perfActionBtn.right - 8.0f, m.perfActionBtn.bottom),
                    (aHov || aPrs) ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            } else {
                draw::DrawPastelBadge(
                    ui,
                    D2D1::RectF(m.perfActionBtn.left, m.perfActionBtn.top + 1.0f, m.perfActionBtn.left + 122.0f, m.perfActionBtn.bottom - 1.0f),
                    L"Hệ thống ổn định",
                    Theme::STATUS_OK_BG, Theme::BTN_OK_BORDER, Theme::STATUS_OK, 8.0f);
            }

            // Re-run audit button
            draw::DrawSecondaryButton(
                ui, m.perfRerunBtn, L"Đo lại",
                hover_.kind == HitKind::PerfRerunBtn,
                pressed_.kind == HitKind::PerfRerunBtn, 8.0f);
        } else {
            draw::DrawTextEllipsis(
                ui, L"Chưa có kết quả chẩn đoán",
                fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontCardTitle,
                D2D1::RectF(oxL, ov.top + 12.0f, m.perfCloseBtn.left - 8.0f, ov.top + 32.0f),
                Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            draw::DrawTextEllipsis(
                ui, L"Nhấn \"Đo lại\" để quét DPC, RAM Commit, CPU Clock, GPU Shared và hàng đợi ổ đĩa.",
                ui.fontSmall,
                D2D1::RectF(oxL, ov.top + 36.0f, oxR, m.perfRerunBtn.top - 8.0f),
                Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
            draw::DrawSecondaryButton(
                ui, m.perfRerunBtn, L"Đo lại",
                hover_.kind == HitKind::PerfRerunBtn,
                pressed_.kind == HitKind::PerfRerunBtn, 8.0f);
        }
        return;
    }

    // 60-Second Spline Area Chart
    const D2D1_RECT_F& pr = m.chartPlotRect;
    IDWriteTextFormat* axisFmt = fontMicro105_ ? fontMicro105_ : ui.fontBadge;
    const float midY = (pr.top + pr.bottom) * 0.5f;

    // 3 Horizontal Gridlines + Y-axis labels
    draw::DrawLine(ui, pr.left, pr.top, pr.right, pr.top, Theme::HOME_GRAPH_GRID, 1.0f);
    draw::DrawLine(ui, pr.left, midY, pr.right, midY, Theme::HOME_GRAPH_GRID, 1.0f);
    draw::DrawLine(ui, pr.left, pr.bottom, pr.right, pr.bottom, Theme::HOME_GRAPH_GRID, 1.0f);

    const std::wstring yTopLbl = (selectedMetric_ == HomeMetricKind::Ping)
        ? std::to_wstring(static_cast<int>(cachedSplineYMax_))
        : L"100%";
    const std::wstring yMidLbl = (selectedMetric_ == HomeMetricKind::Ping)
        ? std::to_wstring(static_cast<int>(cachedSplineYMax_ * 0.5f))
        : L"50%";
    const std::wstring yBotLbl = (selectedMetric_ == HomeMetricKind::Ping) ? L"0" : L"0%";

    draw::DrawTextClipped(ui, yTopLbl, axisFmt, D2D1::RectF(c.left + 8.0f, pr.top - 7.0f, pr.left - 6.0f, pr.top + 7.0f),
        Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextClipped(ui, yMidLbl, axisFmt, D2D1::RectF(c.left + 8.0f, midY - 7.0f, pr.left - 6.0f, midY + 7.0f),
        Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextClipped(ui, yBotLbl, axisFmt, D2D1::RectF(c.left + 8.0f, pr.bottom - 7.0f, pr.left - 6.0f, pr.bottom + 7.0f),
        Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Closed Gradient Area + Smooth Spline Stroke + Endpoint Ring Dot
    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (splineAreaGeo_ && brGraphFill_ && op > 0.001f) {
        brGraphFill_->SetStartPoint(D2D1::Point2F(pr.left, pr.top));
        brGraphFill_->SetEndPoint(D2D1::Point2F(pr.left, pr.bottom));
        brGraphFill_->SetOpacity(op);
        ui.rt->FillGeometry(splineAreaGeo_, brGraphFill_);
    }
    if (splineLineGeo_) {
        const D2D1_COLOR_F lineCol = draw::ApplyContentAlpha(ui, Theme::HOME_GRAPH_LINE);
        if (lineCol.a > 0.001f) {
            ui.brush->SetColor(lineCol);
            ui.rt->DrawGeometry(splineLineGeo_, ui.brush, 2.2f, roundStrokeStyle_);
        }
    }
    if (hasSplineEndPt_) {
        draw::FillCircle(ui, cachedSplineEndPt_.x, cachedSplineEndPt_.y, 5.5f, Theme::WithAlpha(Theme::HOME_GRAPH_LINE, 0.22f));
        draw::FillCircle(ui, cachedSplineEndPt_.x, cachedSplineEndPt_.y, 3.4f, Theme::BG_CARD);
        draw::DrawCircle(ui, cachedSplineEndPt_.x, cachedSplineEndPt_.y, 3.4f, Theme::HOME_GRAPH_LINE, 1.8f);
    }

    // X-Axis Time Labels + Bottom Real Stats Strip
    const float xLblTop = pr.bottom + 3.0f;
    draw::DrawTextClipped(ui, L"60s", axisFmt, D2D1::RectF(pr.left, xLblTop, pr.left + 32.0f, xLblTop + 13.0f),
        Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextClipped(ui, L"30s", axisFmt, D2D1::RectF((pr.left + pr.right) * 0.5f - 16.0f, xLblTop, (pr.left + pr.right) * 0.5f + 16.0f, xLblTop + 13.0f),
        Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextClipped(ui, L"0s", axisFmt, D2D1::RectF(pr.right - 28.0f, xLblTop, pr.right, xLblTop + 13.0f),
        Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    if (ringStats_.count > 0) {
        statsLine = L"Thấp nhất: " + fmtVal(ringStats_.minVal) +
            L"   •   Trung bình: " + fmtVal(ringStats_.avgVal) +
            L"   •   Cao nhất: " + fmtVal(ringStats_.maxVal);
    } else {
        statsLine = L"Thấp nhất: --   •   Trung bình: --   •   Cao nhất: --";
    }
    draw::DrawTextClipped(
        ui, statsLine, axisFmt,
        D2D1::RectF(c.left + padX, c.bottom - 20.0f, c.right - padX, c.bottom - 5.0f),
        Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void HomeView::RenderL2QuickActions(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& c = m.l2Card;
    DrawCardShadowAndSurface(ui, brCardBg_, c);

    const float padX = 16.0f;
    const float hCy = c.top + 22.0f;
    icons::DrawSparkleMini(ui, D2D1::RectF(c.left + padX, hCy - 7.5f, c.left + padX + 15.0f, hCy + 7.5f), Theme::ICON_STROKE);
    draw::DrawTextClipped(
        ui, L"Thao tác nhanh", fontCardHead145Bold_ ? fontCardHead145Bold_ : ui.fontHeading,
        D2D1::RectF(c.left + padX + 21.0f, c.top + 10.0f, c.right - 136.0f, c.top + 34.0f),
        Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    const bool busy = !busyActionLabel_.empty();
    const std::wstring_view badgeTxt = busy ? std::wstring_view(busyActionLabel_) : std::wstring_view(L"4 tác vụ");
    const float badgeW = busy ? 136.0f : 62.0f;
    draw::DrawPastelBadge(
        ui,
        D2D1::RectF(c.right - padX - badgeW, c.top + 11.0f, c.right - padX, c.top + 32.0f),
        badgeTxt,
        busy ? Theme::RISK_WARN_BG : Theme::HEADER_PILL_BG,
        busy ? Theme::VSS_BADGE_BORDER : Theme::PILL_HW_BORDER,
        busy ? Theme::RISK_WARN_TEXT : Theme::PILL_HW_TEXT,
        8.0f);

    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    for (int i = 0; i < 4; ++i) {
        const D2D1_RECT_F& r = m.quickActionRects[static_cast<size_t>(i)];
        const bool hov = !busy && (hover_.kind == HitKind::QuickAction && hover_.index == i);
        const bool prs = !busy && (pressed_.kind == HitKind::QuickAction && pressed_.index == i);
        DrawTactileIceBtn(ui, brIceBtn_, brIceBtnHover_, r, 10.0f, hov, prs, busy);

        const D2D1_COLOR_F fg = busy
            ? Theme::TEXT_MUTED
            : ((hov || prs) ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT);
        const float bcy = (r.top + r.bottom) * 0.5f;
        const D2D1_RECT_F icoR = D2D1::RectF(r.left + 13.0f, bcy - 7.5f, r.left + 28.0f, bcy + 7.5f);
        if (i == 0) {
            icons::DrawSparkleMini(ui, icoR, fg);
        } else if (i == 1) {
            icons::DrawTweakIcon(ui, IconType::Globe, icoR, fg, 1.55f);
        } else if (i == 2) {
            DrawRefreshMini(ui, icoR, fg, roundStrokeStyle_);
        } else {
            icons::DrawTweakIcon(ui, IconType::MemoryStick, icoR, fg, 1.55f);
        }

        draw::DrawTextClipped(
            ui, kQuickActionLabels[static_cast<size_t>(i)], btnFmt,
            D2D1::RectF(icoR.right + 8.0f, r.top, r.right - 10.0f, r.bottom),
            fg, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

void HomeView::RenderL3PowerPlans(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& c = m.l3Card;
    DrawCardShadowAndSurface(ui, brCardBg_, c);

    const float padX = 16.0f;
    const float hCy = c.top + 22.0f;
    icons::DrawTweakIcon(ui, IconType::Gauge, D2D1::RectF(c.left + padX, hCy - 8.0f, c.left + padX + 16.0f, hCy + 8.0f),
        Theme::ICON_STROKE, 1.6f);
    draw::DrawTextClipped(
        ui, L"Chế độ điện năng", fontCardHead145Bold_ ? fontCardHead145Bold_ : ui.fontHeading,
        D2D1::RectF(c.left + padX + 22.0f, c.top + 10.0f, c.left + 210.0f, c.top + 34.0f),
        Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    const std::wstring activeBadge = L"Đang dùng: " +
        (powerState_.activeFriendlyName.empty() ? L"Cân bằng" : powerState_.activeFriendlyName);
    const float maxBadgeW = (std::max)(118.0f, (std::min)(240.0f, (c.right - padX) - (c.left + 216.0f)));
    const float bW = (std::min)(maxBadgeW, (std::max)(118.0f, draw::MeasureTextWidth(ui, activeBadge, ui.fontBadge, maxBadgeW) + 20.0f));
    const D2D1_RECT_F activePill = D2D1::RectF(c.right - padX - bW, c.top + 11.0f, c.right - padX, c.top + 32.0f);
    draw::FillRoundRect(ui, activePill, 8.0f, Theme::HEADER_PILL_BG);
    draw::DrawRoundRect(ui, activePill, 8.0f, Theme::PILL_HW_BORDER, 1.0f);
    draw::DrawTextEllipsis(
        ui, activeBadge, ui.fontBadge,
        D2D1::RectF(activePill.left + 8.0f, activePill.top, activePill.right - 8.0f, activePill.bottom),
        Theme::PILL_HW_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    const bool busy = !busyActionLabel_.empty();
    IDWriteTextFormat* lblFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    for (int i = 0; i < 4; ++i) {
        const D2D1_RECT_F& r = m.powerPlanRects[static_cast<size_t>(i)];
        const bool isActive = (static_cast<int>(powerState_.activePreset) == i);
        const bool hov = !busy && (hover_.kind == HitKind::PowerPlanCard && hover_.index == i);

        if (isActive) {
            FillRoundRectCached(ui, brCardOn_, r, 10.0f, Theme::CARD_BENTO_ON_TOP);
            draw::DrawRoundRect(ui, r, 10.0f, Theme::CARD_BENTO_ON_BORDER, 1.3f);
        } else {
            draw::FillRoundRect(ui, r, 10.0f, hov ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD);
            draw::DrawRoundRect(ui, r, 10.0f, hov ? Theme::TURBO_CARD20_HOVER_BORDER : Theme::TURBO_CARD20_BORDER, 1.0f);
        }

        const float bcy = (r.top + r.bottom) * 0.5f;
        const D2D1_RECT_F icoR = D2D1::RectF(r.left + 12.0f, bcy - 8.0f, r.left + 28.0f, bcy + 8.0f);
        const D2D1_COLOR_F icoCol = isActive ? Theme::SIDEBAR_ACTIVE_ICON : Theme::CARD_OFF_ICON_STROKE;
        DrawPowerPresetIcon(ui, i, icoR, icoCol, roundStrokeStyle_);

        draw::DrawTextClipped(
            ui, kPowerPlanLabels[static_cast<size_t>(i)], lblFmt,
            D2D1::RectF(icoR.right + 8.0f, r.top, r.right - (isActive ? 22.0f : 10.0f), r.bottom),
            isActive ? Theme::SIDEBAR_ACTIVE_TEXT : Theme::CARD_BENTO_TITLE,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        if (isActive) {
            draw::FillCircle(ui, r.right - 13.0f, bcy, 3.2f, Theme::SIDEBAR_ACTIVE_DOT);
        }
    }
}

void HomeView::RenderR1Disk(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& c = m.r1Card;
    DrawCardShadowAndSurface(ui, brCardBg_, c);

    const float padX = 16.0f;
    const float hCy = c.top + 25.0f;
    icons::DrawTweakIcon(ui, IconType::HardDrive, D2D1::RectF(c.left + padX, hCy - 8.0f, c.left + padX + 16.0f, hCy + 8.0f),
        Theme::ICON_STROKE, 1.6f);
    draw::DrawTextClipped(
        ui, L"Ổ đĩa", fontCardHead145Bold_ ? fontCardHead145Bold_ : ui.fontHeading,
        D2D1::RectF(c.left + padX + 21.0f, c.top + 12.0f, c.left + padX + 66.0f, c.top + 38.0f),
        Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Fixed-drive pills (C:, D:, ...)
    for (int i = 0; i < m.drivePillCount; ++i) {
        const wchar_t drv = fixedDrives_[static_cast<size_t>(i)];
        const D2D1_RECT_F& pr = m.drivePillRects[static_cast<size_t>(i)];
        const bool active = (drv == selectedDrive_);
        const bool hov = (!active && hover_.kind == HitKind::DrivePill && hover_.index == i);
        draw::FillRoundRect(ui, pr, 7.0f, active ? Theme::HEADER_PILL_BG : (hov ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD));
        draw::DrawRoundRect(ui, pr, 7.0f, active ? Theme::PILL_HW_BORDER : Theme::BORDER_DEFAULT, 1.0f);
        std::wstring dStr;
        dStr.push_back(drv);
        dStr.push_back(L':');
        draw::DrawTextClipped(
            ui, dStr, ui.fontBadge, pr,
            active ? Theme::PILL_HW_TEXT : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Compact "Dọn rác" button (+ subtle 6px reminder dot when cleanReminderDue_ is true)
    {
        const bool busy = !busyActionLabel_.empty();
        const bool hov = !busy && (hover_.kind == HitKind::DiskCleanBtn);
        const bool prs = !busy && (pressed_.kind == HitKind::DiskCleanBtn);
        DrawTactileIceBtn(ui, brIceBtn_, brIceBtnHover_, m.diskCleanBtn, 8.0f, hov, prs, busy);
        draw::DrawTextClipped(
            ui, L"Dọn rác", ui.fontBadge, m.diskCleanBtn,
            busy ? Theme::TEXT_MUTED : Theme::TURBO_PURGE_ICE_TEXT,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (cleanReminderDue_) {
            const float dotX = m.diskCleanBtn.right - 2.0f;
            const float dotY = m.diskCleanBtn.top + 2.0f;
            draw::FillCircle(ui, dotX, dotY, 4.2f, Theme::BG_CARD);
            draw::FillCircle(ui, dotX, dotY, 3.0f, Theme::TURBO_RAM_HIGH);
        }
    }

    // Headline: <usedGB> GB / <totalGB> GB + used % pill
    const bool hasDisk = (diskBreakdown_.totalBytes > 0u);
    const std::wstring usedStr = hasDisk ? (FormatGb(diskBreakdown_.usedBytes) + L" GB") : L"-- GB";
    const std::wstring totStr = hasDisk ? (L"/ " + FormatGb(diskBreakdown_.totalBytes) + L" GB") : L"/ -- GB";
    draw::DrawTextClipped(
        ui, usedStr, fontMetric22Bold_ ? fontMetric22Bold_ : ui.fontMetric,
        D2D1::RectF(c.left + padX, c.top + 44.0f, c.left + padX + 114.0f, c.top + 72.0f),
        Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextClipped(
        ui, totStr, ui.fontSmall,
        D2D1::RectF(c.left + padX + 112.0f, c.top + 48.0f, c.right - padX - 88.0f, c.top + 70.0f),
        Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    const int usedPct = hasDisk ? (std::clamp)(diskBreakdown_.usedPercent, 0, 100) : 0;
    const bool highDisk = (usedPct >= 85);
    const std::wstring pctLbl = hasDisk ? (std::to_wstring(usedPct) + L"% đã dùng") : L"--%";
    draw::DrawPastelBadge(
        ui,
        D2D1::RectF(c.right - padX - 82.0f, c.top + 47.0f, c.right - padX, c.top + 69.0f),
        pctLbl,
        highDisk ? Theme::TURBO_PILL_HIGH85_BG : Theme::HEADER_PILL_BG,
        highDisk ? Theme::TURBO_PILL_HIGH85_TEXT : Theme::PILL_HW_TEXT,
        7.0f);

    // 5-Segment Real Disk Breakdown Bar (dynamic bar height/radius, ZERO PushLayer!)
    const D2D1_RECT_F& bar = m.diskBarRect;
    const float barR = (bar.bottom - bar.top) * 0.5f;
    draw::FillRoundRect(ui, bar, barR, Theme::DISK_SEG_FREE);
    if (hasDisk) {
        const double tot = static_cast<double>(diskBreakdown_.totalBytes);
        const float barW = bar.right - bar.left;
        const std::array<uint64_t, 4> segBytes = {
            diskBreakdown_.systemBytes,
            diskBreakdown_.appsBytes,
            diskBreakdown_.userBytes,
            diskBreakdown_.junkBytes
        };
        const std::array<D2D1_COLOR_F, 4> segCols = {
            Theme::DISK_SEG_SYSTEM,
            Theme::DISK_SEG_APPS,
            Theme::DISK_SEG_USER,
            Theme::DISK_SEG_JUNK
        };
        float curX = bar.left;
        for (size_t i = 0; i < 4u; ++i) {
            if (segBytes[i] == 0u) {
                continue;
            }
            const float segW = (std::max)(3.0f, static_cast<float>((static_cast<double>(segBytes[i]) / tot) * barW));
            const float nextX = (std::min)(bar.right, curX + segW);
            if (nextX > curX + 0.5f) {
                ui.rt->PushAxisAlignedClip(D2D1::RectF(curX, bar.top, nextX, bar.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
                draw::FillRoundRect(ui, bar, barR, segCols[i]);
                ui.rt->PopAxisAlignedClip();
                curX = nextX + 1.0f;
            }
        }
    }

    // 2-Row Compact Color-Dot Legend (vertically balanced between disk bar & bottom strip)
    IDWriteTextFormat* legFmt = fontMicro105_ ? fontMicro105_ : ui.fontBadge;
    const float extraLegGap = (std::max)(0.0f, (m.diskInfoFreeBox.top - bar.bottom - 52.0f) * 0.25f);
    const float legTop = bar.bottom + 10.0f + (std::min)(10.0f, extraLegGap);
    if (diskScanning_ && !diskBreakdown_.scanned) {
        draw::DrawTextClipped(
            ui, L"Đang phân tích chi tiết dung lượng ổ đĩa...", ui.fontSmall,
            D2D1::RectF(c.left + padX, legTop, c.right - padX, legTop + 34.0f),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        struct LegItem { const wchar_t* label; uint64_t bytes; D2D1_COLOR_F col; };
        const std::array<LegItem, 5> items = {{
            {L"Hệ thống", diskBreakdown_.systemBytes, Theme::DISK_SEG_SYSTEM},
            {L"Ứng dụng", diskBreakdown_.appsBytes, Theme::DISK_SEG_APPS},
            {L"Dữ liệu",  diskBreakdown_.userBytes, Theme::DISK_SEG_USER},
            {L"Tệp rác",  diskBreakdown_.junkBytes, Theme::DISK_SEG_JUNK},
            {L"Trống",    diskBreakdown_.freeBytes, Theme::DISK_SEG_FREE}
        }};
        const float colW = (c.right - c.left - padX * 2.0f) / 3.0f;
        const float rowPitch = (m.diskInfoFreeBox.top - legTop >= 46.0f) ? 21.0f : 19.0f;
        for (int i = 0; i < 5; ++i) {
            const int row = i / 3;
            const int col = i % 3;
            const float lx = c.left + padX + static_cast<float>(col) * colW;
            const float ly = legTop + static_cast<float>(row) * rowPitch;
            draw::FillCircle(ui, lx + 4.0f, ly + 8.5f, 3.5f, items[static_cast<size_t>(i)].col);
            const std::wstring txt = std::wstring(items[static_cast<size_t>(i)].label) + L" " +
                FormatGb(items[static_cast<size_t>(i)].bytes) + L"G";
            draw::DrawTextClipped(
                ui, txt, legFmt,
                D2D1::RectF(lx + 11.0f, ly, lx + colW - 2.0f, ly + 17.0f),
                Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }

    // Bottom Strip: Free box + Last cleaned box + "Phân vùng →" button
    auto drawMiniBox = [&](const D2D1_RECT_F& r, std::wstring_view lbl, std::wstring_view val) {
        draw::FillRoundRect(ui, r, 10.0f, Theme::TURBO_TELEM_BG);
        draw::DrawRoundRect(ui, r, 10.0f, Theme::TURBO_FEAT_BORDER, 1.0f);
        const float mCy = (r.top + r.bottom) * 0.5f;
        draw::DrawTextClipped(ui, lbl, legFmt, D2D1::RectF(r.left + 10.0f, mCy - 17.0f, r.right - 8.0f, mCy - 2.0f),
            Theme::TURBO_TELEM_LABEL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        draw::DrawTextClipped(ui, val, fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontCardTitle,
            D2D1::RectF(r.left + 10.0f, mCy - 1.0f, r.right - 8.0f, mCy + 17.0f),
            Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    };

    const std::wstring freeVal = hasDisk ? (FormatGb(diskBreakdown_.freeBytes) + L" GB") : L"-- GB";
    drawMiniBox(m.diskInfoFreeBox, L"Còn trống", freeVal);
    drawMiniBox(m.diskInfoCleanBox, L"Dọn lần cuối", FormatRelativeCleanTime(lastCleanedEpochSec_));

    {
        const bool hov = (hover_.kind == HitKind::OpenPartitionsBtn);
        const bool prs = (pressed_.kind == HitKind::OpenPartitionsBtn);
        DrawTactileIceBtn(ui, brIceBtn_, brIceBtnHover_, m.diskPartitionsBtn, 10.0f, hov, prs, false);
        draw::DrawTextClipped(
            ui, L"Phân vùng →", fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall, m.diskPartitionsBtn,
            (hov || prs) ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

void HomeView::RenderR2OsStatus(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& c = m.r2Card;
    DrawCardShadowAndSurface(ui, brCardBg_, c);

    const float padX = 16.0f;
    const float hCy = c.top + 21.0f;
    DrawWindowsFourPaneIcon(ui, D2D1::RectF(c.left + padX, hCy - 7.5f, c.left + padX + 15.0f, hCy + 7.5f), Theme::ICON_STROKE);
    draw::DrawTextClipped(
        ui, L"Hệ điều hành & Tình trạng", fontCardHead145Bold_ ? fontCardHead145Bold_ : ui.fontHeading,
        D2D1::RectF(c.left + padX + 21.0f, c.top + 9.0f, c.right - padX, c.top + 33.0f),
        Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // OS Name + Build pill (ellipsis-trimmed for clean 100%-150% DPI rendering)
    const float buildW = (std::min)(154.0f, (std::max)(80.0f, draw::MeasureTextWidth(ui, osBuildDisplay_, ui.fontBadge, 160.0f) + 18.0f));
    const D2D1_RECT_F buildPill = D2D1::RectF(c.right - padX - buildW, c.top + 38.0f, c.right - padX, c.top + 60.0f);
    draw::DrawTextEllipsis(
        ui, osNameDisplay_, fontCardHead145Bold_ ? fontCardHead145Bold_ : ui.fontCardTitle,
        D2D1::RectF(c.left + padX, c.top + 36.0f, buildPill.left - 8.0f, c.top + 62.0f),
        Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::FillRoundRect(ui, buildPill, 7.0f, Theme::HEADER_PILL_BG);
    draw::DrawRoundRect(ui, buildPill, 7.0f, Theme::PILL_HW_BORDER, 1.0f);
    draw::DrawTextEllipsis(
        ui, osBuildDisplay_, ui.fontBadge,
        D2D1::RectF(buildPill.left + 6.0f, buildPill.top, buildPill.right - 6.0f, buildPill.bottom),
        Theme::PILL_HW_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // 3 Clickable Status Chips (Tối ưu | Khôi phục | Hẹn giờ)
    IDWriteTextFormat* microFmt = fontMicro105_ ? fontMicro105_ : ui.fontBadge;
    IDWriteTextFormat* valFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontCardTitle;
    auto drawChip = [&](const D2D1_RECT_F& r, bool hov, bool activeTint, std::wstring_view lbl, std::wstring_view val, const D2D1_COLOR_F& valCol) {
        const D2D1_COLOR_F bg = activeTint
            ? Theme::CARD_ON_TOP
            : (hov ? Theme::TURBO_FEAT_HOVER_BG : Theme::TURBO_TELEM_BG);
        const D2D1_COLOR_F bd = activeTint
            ? Theme::CARD_ON_BORDER
            : (hov ? Theme::TURBO_CARD20_HOVER_BORDER : Theme::TURBO_FEAT_BORDER);
        draw::FillRoundRect(ui, r, 10.0f, bg);
        draw::DrawRoundRect(ui, r, 10.0f, bd, 1.0f);
        const float cCy = (r.top + r.bottom) * 0.5f;
        const float padL = 9.0f;
        const float padR = 8.0f;
        if (activeTint) {
            draw::FillCircle(ui, r.right - 10.0f, cCy - 8.5f, 3.0f, Theme::SD33_ACTIVE_BAR);
        }
        draw::DrawTextEllipsis(ui, lbl, microFmt, D2D1::RectF(r.left + padL, cCy - 16.0f, r.right - (activeTint ? 16.0f : padR), cCy - 1.0f),
            Theme::TURBO_TELEM_LABEL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        draw::DrawTextEllipsis(ui, val, valFmt, D2D1::RectF(r.left + padL, cCy - 1.0f, r.right - padR, cCy + 16.0f),
            valCol, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    };

    const std::wstring tweaksVal = std::to_wstring(enabledTweaks_) + L"/" + std::to_wstring(totalTweaks_) + L" mục";
    const std::wstring restoreVal = std::to_wstring(restorePointCount_) + L" điểm";
    const std::wstring shutdownVal = shutdownShortLabel_.empty()
        ? (shutdownActive_ ? L"Đang hẹn" : L"Chưa hẹn")
        : shutdownShortLabel_;
    drawChip(m.statusTweaksChip, hover_.kind == HitKind::StatusTweaksChip, false, L"Tối ưu", tweaksVal, Theme::ACCENT_TEXT);
    drawChip(m.statusRestoreChip, hover_.kind == HitKind::StatusRestoreChip, false, L"Khôi phục", restoreVal,
        restorePointCount_ > 0 ? Theme::RISK_SAFE_TEXT : Theme::TITLE_GENZ);
    drawChip(m.statusShutdownChip, hover_.kind == HitKind::StatusShutdownChip, shutdownActive_, L"Hẹn giờ", shutdownVal,
        shutdownActive_ ? Theme::ACCENT_TEXT : Theme::TEXT_SECONDARY);
}

void HomeView::RenderR3Updates(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& c = m.r3Card;
    DrawCardShadowAndSurface(ui, brCardBg_, c);

    const float padX = 16.0f;
    // Synced 24x24px Taskbar logo + "VOLT Engine v3.0" + "Bản mới nhất" pill
    const D2D1_RECT_F badgeR = D2D1::RectF(c.left + padX, c.top + 10.0f, c.left + padX + 24.0f, c.top + 34.0f);
    BrandAssets::DrawLogo(ui, badgeR, 6.0f);

    const D2D1_RECT_F verPillR = D2D1::RectF(c.right - padX - 88.0f, c.top + 11.5f, c.right - padX, c.top + 32.5f);
    draw::DrawTextEllipsis(
        ui, kAppFullTitle, fontCardHead145Bold_ ? fontCardHead145Bold_ : ui.fontHeading,
        D2D1::RectF(badgeR.right + 9.0f, c.top + 10.0f, verPillR.left - 8.0f, c.top + 34.0f),
        Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawPastelBadge(
        ui, verPillR,
        L"Bản mới nhất", Theme::RISK_SAFE_BG, Theme::TURBO_BANNER_BORDER, Theme::RISK_SAFE_TEXT, 8.0f);

    draw::DrawTextEllipsis(
        ui, L"Lõi C++20 thuần • 0.0% CPU Idle • Bảo vệ 100%", ui.fontSmall,
        D2D1::RectF(c.left + padX, c.top + 38.0f, c.right - padX, c.top + 54.0f),
        Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextEllipsis(
        ui, L"Hỗ trợ Win 10 & 11 64-bit, hoàn tác mọi thay đổi", ui.fontBadge,
        D2D1::RectF(c.left + padX, m.openLegalBtn.top, m.openLegalBtn.left - 8.0f, m.openLegalBtn.bottom),
        Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Subtle inline "Điều khoản & Chính sách" trigger pill
    {
        const bool hov = (hover_.kind == HitKind::OpenLegalBtn);
        const bool prs = (pressed_.kind == HitKind::OpenLegalBtn);
        const D2D1_COLOR_F bg = prs
            ? Theme::ACCENT_SOFT_BG
            : (hov ? Theme::HEADER_PILL_BG : Theme::BG_SURFACE_SUBTLE);
        const D2D1_COLOR_F bd = (hov || prs) ? Theme::PILL_HW_BORDER : Theme::BORDER_DEFAULT;
        const D2D1_COLOR_F fg = (hov || prs) ? Theme::BRAND34_TITLE_ACCENT : Theme::AUTH36_LINK_MUTED;
        draw::FillRoundRect(ui, m.openLegalBtn, 7.0f, bg);
        draw::DrawRoundRect(ui, m.openLegalBtn, 7.0f, bd, 1.0f);
        draw::DrawTextEllipsis(
            ui, L"Điều khoản & Chính sách", fontMicro105_ ? fontMicro105_ : ui.fontBadge,
            D2D1::RectF(m.openLegalBtn.left + 6.0f, m.openLegalBtn.top, m.openLegalBtn.right - 6.0f, m.openLegalBtn.bottom),
            fg, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    // Left button: Kiểm tra mới (clean white secondary)
    {
        const bool hov = (hover_.kind == HitKind::CheckUpdatesBtn);
        const bool prs = (pressed_.kind == HitKind::CheckUpdatesBtn);
        draw::FillRoundRect(ui, m.checkUpdatesBtn, 10.0f,
            prs ? Theme::BG_SURFACE_SUBTLE : (hov ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD));
        draw::DrawRoundRect(ui, m.checkUpdatesBtn, 10.0f,
            (hov || prs) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT, 1.1f);
        draw::DrawTextClipped(ui, L"Kiểm tra mới", btnFmt, m.checkUpdatesBtn, Theme::TURBO_REFRESH_TEXT,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Right button: Tham gia Discord (Tactile Ice-Blue + cached 16x13px Discord Clyde vector logo)
    {
        const bool hov = (hover_.kind == HitKind::OpenDiscordBtn);
        const bool prs = (pressed_.kind == HitKind::OpenDiscordBtn);
        const D2D1_RECT_F& r = m.openDiscordBtn;
        DrawTactileIceBtn(ui, brIceBtn_, brIceBtnHover_, r, 10.0f, hov, prs, false);

        constexpr float kIconW = 16.0f;
        constexpr float kGap = 7.0f;
        const float totalW = kIconW + kGap + discordLabelWidth_;
        const float startX = (std::max)(r.left + 8.0f, (r.left + r.right - totalW) * 0.5f);
        const float bcy = (r.top + r.bottom) * 0.5f;

        if (discordClydeGeo_) {
            const D2D1_COLOR_F clydeCol = draw::ApplyContentAlpha(
                ui, (hov || prs) ? Theme::DISCORD_BLURPLE_HOVER : Theme::DISCORD_BLURPLE);
            const D2D1_COLOR_F eyeCol = draw::ApplyContentAlpha(
                ui, prs ? Theme::TURBO_PURGE_ICE_PRESSED_BG
                        : (hov ? Theme::TURBO_PURGE_ICE_HOVER_TOP : Theme::TURBO_PURGE_ICE_TOP));
            if (clydeCol.a > 0.001f) {
                D2D1_MATRIX_3X2_F saved{};
                ui.rt->GetTransform(&saved);
                ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(startX + kIconW * 0.5f, bcy) * saved);
                ui.brush->SetColor(clydeCol);
                ui.rt->FillGeometry(discordClydeGeo_, ui.brush);
                ui.brush->SetColor(eyeCol);
                ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(-2.65f, 0.35f), 1.45f, 1.65f), ui.brush);
                ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(2.65f, 0.35f), 1.45f, 1.65f), ui.brush);
                ui.rt->SetTransform(saved);
            }
        }

        draw::DrawTextClipped(
            ui, L"Tham gia Discord", btnFmt,
            D2D1::RectF(startX + kIconW + kGap, r.top, r.right - 6.0f, r.bottom),
            (hov || prs) ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

bool HomeView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitResult prev = hover_;
    if (draw::PointInRect(x, y, bounds)) {
        hover_ = HitTest(x, y, m);
    } else {
        hover_ = {};
    }
    return (hover_.kind != prev.kind) || (hover_.index != prev.index);
}

bool HomeView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    pressed_ = {};
    if (!draw::PointInRect(x, y, bounds)) {
        return false;
    }
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitResult h = HitTest(x, y, m);
    if (h.kind != HitKind::None) {
        pressed_ = h;
        hover_ = h;
        return true;
    }
    return false;
}

bool HomeView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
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
        case HitKind::HeaderTurboPill:
            if (cbs_.onOpenTurbo) cbs_.onOpenTurbo();
            break;
        case HitKind::MetricTab:
            if (wasPressed.index >= 0 && wasPressed.index < 4) {
                const auto kind = static_cast<HomeMetricKind>(wasPressed.index);
                SetSelectedMetric(kind);
                if (cbs_.onSelectMetric) cbs_.onSelectMetric(kind);
            }
            break;
        case HitKind::LiveTogglePill:
            liveEnabled_ = !liveEnabled_;
            if (cbs_.onToggleLive) cbs_.onToggleLive(liveEnabled_);
            break;
        case HitKind::PerfAuditBtn:
            if (!perfAuditing_) {
                perfPanelOpen_ = true;
                if (cbs_.onRunPerfAudit) cbs_.onRunPerfAudit();
            }
            break;
        case HitKind::PerfRerunBtn:
            if (!perfAuditing_ && cbs_.onRunPerfAudit) {
                cbs_.onRunPerfAudit();
            }
            break;
        case HitKind::PerfActionBtn:
            if (!perfAuditing_ && hasPerfReport_ &&
                !perfReport_.recommendedActionId.empty() &&
                perfReport_.recommendedActionId != "ok" &&
                cbs_.onPerfRecommendedAction) {
                cbs_.onPerfRecommendedAction(perfReport_.recommendedActionId);
            }
            break;
        case HitKind::PerfCloseBtn:
            perfPanelOpen_ = false;
            break;
        case HitKind::QuickAction:
            if (busyActionLabel_.empty()) {
                if (wasPressed.index == 0 && cbs_.onCleanJunk) cbs_.onCleanJunk();
                else if (wasPressed.index == 1 && cbs_.onFlushDns) cbs_.onFlushDns();
                else if (wasPressed.index == 2 && cbs_.onRestartExplorer) cbs_.onRestartExplorer();
                else if (wasPressed.index == 3 && cbs_.onTrimRam) cbs_.onTrimRam();
            }
            break;
        case HitKind::PowerPlanCard:
            if (busyActionLabel_.empty() && wasPressed.index >= 0 && wasPressed.index < 4 && cbs_.onSelectPowerPlan) {
                cbs_.onSelectPowerPlan(static_cast<PowerPlanPreset>(wasPressed.index));
            }
            break;
        case HitKind::DrivePill:
            if (wasPressed.index >= 0 && wasPressed.index < static_cast<int>(fixedDrives_.size())) {
                const wchar_t drv = fixedDrives_[static_cast<size_t>(wasPressed.index)];
                if (drv != selectedDrive_) {
                    selectedDrive_ = drv;
                    diskScanning_ = true;
                    if (cbs_.onSelectDrive) cbs_.onSelectDrive(drv);
                }
            }
            break;
        case HitKind::DiskCleanBtn:
            if (busyActionLabel_.empty() && cbs_.onCleanJunk) cbs_.onCleanJunk();
            break;
        case HitKind::OpenPartitionsBtn:
            if (cbs_.onOpenPartitions) cbs_.onOpenPartitions();
            break;
        case HitKind::StatusTweaksChip:
            if (cbs_.onOpenTweaks) cbs_.onOpenTweaks();
            break;
        case HitKind::StatusRestoreChip:
            if (cbs_.onOpenSettings) cbs_.onOpenSettings();
            break;
        case HitKind::StatusShutdownChip:
            if (cbs_.onOpenShutdown) cbs_.onOpenShutdown();
            break;
        case HitKind::CheckUpdatesBtn:
            if (cbs_.onCheckUpdates) cbs_.onCheckUpdates();
            break;
        case HitKind::OpenDiscordBtn:
            if (cbs_.onOpenDiscord) cbs_.onOpenDiscord();
            break;
        case HitKind::OpenLegalBtn:
            if (cbs_.onOpenLegal) cbs_.onOpenLegal();
            break;
        default:
            break;
    }

    return true;
}

void HomeView::OnDeactivate() {
    hover_ = {};
    pressed_ = {};
}

void HomeView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

bool HomeView::WantsHandCursor() const noexcept {
    return hover_.kind != HitKind::None;
}

} // namespace volt
