#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "views/AuthView.h"

#include "core/AppBrand.h"
#include "ui/BrandAssets.h"
#include "ui/IconRenderer.h"
#include "ui/Theme.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <string_view>
#include <utility>

namespace volt {
namespace {

constexpr float kPi = 3.14159265358979323846f;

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

class ScopedClipboard {
public:
    explicit ScopedClipboard(HWND owner = nullptr) noexcept
        : open_(::OpenClipboard(owner) != FALSE) {}
    ~ScopedClipboard() noexcept {
        if (open_) {
            ::CloseClipboard();
        }
    }
    ScopedClipboard(const ScopedClipboard&) = delete;
    ScopedClipboard& operator=(const ScopedClipboard&) = delete;
    explicit operator bool() const noexcept { return open_; }

private:
    bool open_ = false;
};

class ScopedGlobalLock {
public:
    explicit ScopedGlobalLock(HGLOBAL hMem) noexcept
        : handle_(hMem), ptr_(hMem ? ::GlobalLock(hMem) : nullptr) {}
    ~ScopedGlobalLock() noexcept {
        if (handle_ && ptr_) {
            ::GlobalUnlock(handle_);
        }
    }
    ScopedGlobalLock(const ScopedGlobalLock&) = delete;
    ScopedGlobalLock& operator=(const ScopedGlobalLock&) = delete;

    void* GetMutable() const noexcept { return ptr_; }
    const void* Get() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    HGLOBAL handle_ = nullptr;
    void* ptr_ = nullptr;
};

void SecureZeroString(std::wstring& s) noexcept {
    if (!s.empty()) {
        ::SecureZeroMemory(s.data(), s.size() * sizeof(wchar_t));
    }
    s.clear();
}

std::wstring TrimWideCopy(std::wstring_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::iswspace(static_cast<wint_t>(sv[start])) != 0) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && std::iswspace(static_cast<wint_t>(sv[end - 1])) != 0) {
        --end;
    }
    return std::wstring(sv.substr(start, end - start));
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

ID2D1LinearGradientBrush* CreateHorizBrush(ID2D1RenderTarget* rt,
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
        D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(1.0f, 0.0f));
    if (FAILED(rt->CreateLinearGradientBrush(props, sc.ptr, &br))) {
        return nullptr;
    }
    return br;
}

ID2D1RadialGradientBrush* CreateHaloBrush(ID2D1RenderTarget* rt,
                                          const D2D1_COLOR_F& centerCol) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, centerCol},
        {1.0f, Theme::WithAlpha(centerCol, 0.0f)}
    };
    ComScoped<ID2D1GradientStopCollection> sc;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &sc.ptr)) || !sc.ptr) {
        return nullptr;
    }
    ID2D1RadialGradientBrush* br = nullptr;
    const auto props = D2D1::RadialGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, 0.0f), 1.0f, 1.0f);
    if (FAILED(rt->CreateRadialGradientBrush(props, sc.ptr, &br))) {
        return nullptr;
    }
    return br;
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

    sink.ptr->BeginFigure(D2D1::Point2F(-2.9f, -5.7f), D2D1_FIGURE_BEGIN_FILLED);
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-1.1f, -6.1f), D2D1::Point2F(1.1f, -6.1f), D2D1::Point2F(2.9f, -5.7f)));
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(4.4f, -5.6f), D2D1::Point2F(5.8f, -5.1f), D2D1::Point2F(6.5f, -4.3f)));
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(7.6f, -2.0f), D2D1::Point2F(8.0f, 1.0f), D2D1::Point2F(7.6f, 3.8f)));
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(6.4f, 5.1f), D2D1::Point2F(4.8f, 5.9f), D2D1::Point2F(3.5f, 6.0f)));
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(3.0f, 5.3f), D2D1::Point2F(2.6f, 4.7f), D2D1::Point2F(2.3f, 4.2f)));
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(0.9f, 4.6f), D2D1::Point2F(-0.9f, 4.6f), D2D1::Point2F(-2.3f, 4.2f)));
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-2.6f, 4.7f), D2D1::Point2F(-3.0f, 5.3f), D2D1::Point2F(-3.5f, 6.0f)));
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-4.8f, 5.9f), D2D1::Point2F(-6.4f, 5.1f), D2D1::Point2F(-7.6f, 3.8f)));
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-8.0f, 1.0f), D2D1::Point2F(-7.6f, -2.0f), D2D1::Point2F(-6.5f, -4.3f)));
    sink.ptr->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(-5.8f, -5.1f), D2D1::Point2F(-4.4f, -5.6f), D2D1::Point2F(-2.9f, -5.7f)));
    sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

void DrawDiscordClydeIcon(const UiResources& ui,
                          ID2D1PathGeometry* geo,
                          float cx,
                          float cy,
                          const D2D1_COLOR_F& fg,
                          const D2D1_COLOR_F& eyeCutout) noexcept {
    if (!ui.rt || !ui.brush || !geo) {
        return;
    }
    const D2D1_COLOR_F effFg = draw::ApplyContentAlpha(ui, fg);
    const D2D1_COLOR_F effEye = draw::ApplyContentAlpha(ui, eyeCutout);
    if (effFg.a <= 0.001f) {
        return;
    }
    D2D1_MATRIX_3X2_F prev{};
    ui.rt->GetTransform(&prev);
    ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * prev);

    ui.brush->SetColor(effFg);
    ui.rt->FillGeometry(geo, ui.brush);

    ui.brush->SetColor(effEye);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(-2.7f, 0.3f), 1.45f, 1.65f), ui.brush);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(2.7f, 0.3f), 1.45f, 1.65f), ui.brush);

    ui.rt->SetTransform(prev);
}

void DrawArcPolyline(const UiResources& ui,
                     float cx,
                     float cy,
                     float radius,
                     float startDeg,
                     float endDeg,
                     float strokeW,
                     const D2D1_COLOR_F& col,
                     ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || eff.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(eff);
    constexpr int kSteps = 10;
    const float r0 = startDeg * (kPi / 180.0f);
    const float r1 = endDeg * (kPi / 180.0f);
    D2D1_POINT_2F prev = D2D1::Point2F(cx + radius * std::cos(r0), cy + radius * std::sin(r0));
    for (int i = 1; i <= kSteps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSteps);
        const float a = r0 + (r1 - r0) * t;
        const D2D1_POINT_2F cur = D2D1::Point2F(cx + radius * std::cos(a), cy + radius * std::sin(a));
        ui.rt->DrawLine(prev, cur, ui.brush, strokeW, ss);
        prev = cur;
    }
}

// 4-color Google 'G' vector mark using AUTH36_GOOGLE_BLUE/GREEN/YELLOW/RED
void DrawGoogleGIcon(const UiResources& ui,
                     float cx,
                     float cy,
                     ID2D1StrokeStyle* ss) noexcept {
    constexpr float r = 6.6f;
    constexpr float sw = 2.5f;
    // Angles in screen coords (0=right, 90=down, 180=left, 270=up)
    DrawArcPolyline(ui, cx, cy, r, 212.0f, 322.0f, sw, Theme::AUTH36_GOOGLE_RED, ss);
    DrawArcPolyline(ui, cx, cy, r, 138.0f, 214.0f, sw, Theme::AUTH36_GOOGLE_YELLOW, ss);
    DrawArcPolyline(ui, cx, cy, r, 38.0f, 140.0f, sw, Theme::AUTH36_GOOGLE_GREEN, ss);
    DrawArcPolyline(ui, cx, cy, r, -2.0f, 42.0f, sw, Theme::AUTH36_GOOGLE_BLUE, ss);

    const D2D1_COLOR_F blue = draw::ApplyContentAlpha(ui, Theme::AUTH36_GOOGLE_BLUE);
    if (ui.rt && ui.brush && blue.a > 0.001f) {
        ui.brush->SetColor(blue);
        ui.rt->DrawLine(
            D2D1::Point2F(cx + 0.4f, cy + 0.2f),
            D2D1::Point2F(cx + r, cy + 0.2f),
            ui.brush,
            sw,
            ss);
    }
}

void DrawEyeIcon(const UiResources& ui,
                 const D2D1_RECT_F& r,
                 bool visible,
                 const D2D1_COLOR_F& col,
                 ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    ui.brush->SetColor(c);

    // Almond eye outline via 2 gentle elliptical arcs / ellipse
    ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 6.5f, 4.1f), ui.brush, 1.45f, ss);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.0f, 2.0f), ui.brush);

    if (visible) {
        ui.rt->DrawLine(
            D2D1::Point2F(cx - 6.0f, cy + 5.2f),
            D2D1::Point2F(cx + 6.0f, cy - 5.2f),
            ui.brush,
            1.55f,
            ss);
    }
}

void DrawCheckMarkMini(const UiResources& ui,
                       const D2D1_RECT_F& r,
                       const D2D1_COLOR_F& col,
                       ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    ui.brush->SetColor(c);
    ui.rt->DrawLine(D2D1::Point2F(cx - 3.6f, cy + 0.2f), D2D1::Point2F(cx - 1.0f, cy + 2.8f), ui.brush, 1.8f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 1.0f, cy + 2.8f), D2D1::Point2F(cx + 4.0f, cy - 2.8f), ui.brush, 1.8f, ss);
}

void DrawCloseXMini(const UiResources& ui,
                    const D2D1_RECT_F& r,
                    const D2D1_COLOR_F& col,
                    ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    constexpr float d = 4.2f;
    ui.brush->SetColor(c);
    ui.rt->DrawLine(D2D1::Point2F(cx - d, cy - d), D2D1::Point2F(cx + d, cy + d), ui.brush, 1.6f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + d, cy - d), D2D1::Point2F(cx - d, cy + d), ui.brush, 1.6f, ss);
}

void DrawLBracket(const UiResources& ui,
                  float x,
                  float y,
                  float dx,
                  float dy,
                  const D2D1_COLOR_F& col,
                  ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(c);
    ui.rt->DrawLine(D2D1::Point2F(x, y), D2D1::Point2F(x + dx, y), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(x, y), D2D1::Point2F(x, y + dy), ui.brush, 1.5f, ss);
}

void DrawSoftCardShadow(const UiResources& ui,
                        const D2D1_RECT_F& rect,
                        float radius) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F s2 = draw::ApplyContentAlpha(
        ui, Theme::WithAlpha(Theme::AUTH36_FORM_SHADOW, Theme::AUTH36_FORM_SHADOW.a * 0.50f));
    if (s2.a > 0.0005f) {
        ui.brush->SetColor(s2);
        const D2D1_RECT_F r2 = D2D1::RectF(rect.left - 1.0f, rect.top + 4.0f, rect.right + 1.0f, rect.bottom + 5.0f);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(r2, radius + 1.0f, radius + 1.0f), ui.brush);
    }
    const D2D1_COLOR_F s1 = draw::ApplyContentAlpha(ui, Theme::AUTH36_FORM_SHADOW);
    if (s1.a > 0.0005f) {
        ui.brush->SetColor(s1);
        const D2D1_RECT_F r1 = D2D1::RectF(rect.left, rect.top + 2.0f, rect.right, rect.bottom + 3.0f);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(r1, radius, radius), ui.brush);
    }
}

void FillHorizGradientRoundRect(const UiResources& ui,
                                ID2D1LinearGradientBrush* br,
                                const D2D1_RECT_F& rect,
                                float radius,
                                const D2D1_COLOR_F& fallbackCol) noexcept {
    if (!ui.rt || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }
    if (br) {
        br->SetStartPoint(D2D1::Point2F(rect.left, rect.top));
        br->SetEndPoint(D2D1::Point2F(rect.right, rect.top));
        br->SetOpacity(op);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), br);
    } else {
        draw::FillRoundRect(ui, rect, radius, fallbackCol);
    }
}

void FillVertGradientRect(const UiResources& ui,
                          ID2D1LinearGradientBrush* br,
                          const D2D1_RECT_F& rect,
                          const D2D1_COLOR_F& fallbackCol) noexcept {
    if (!ui.rt || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }
    if (br) {
        br->SetStartPoint(D2D1::Point2F(rect.left, rect.top));
        br->SetEndPoint(D2D1::Point2F(rect.left, rect.bottom));
        br->SetOpacity(op);
        ui.rt->FillRectangle(rect, br);
    } else {
        draw::FillRoundRect(ui, rect, 0.0f, fallbackCol);
    }
}

enum class InputLeadingIconKind : int {
    User  = 0,
    Badge = 1,
    Lock  = 2
};

void DrawInputLeadingIcon(const UiResources& ui,
                          InputLeadingIconKind kind,
                          float cx,
                          float cy,
                          const D2D1_COLOR_F& col,
                          ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(c);
    if (kind == InputLeadingIconKind::User) {
        // Minimal user silhouette (head + shoulders arc)
        ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy - 3.0f), 2.7f, 2.7f), ui.brush, 1.4f, ss);
        DrawArcPolyline(ui, cx, cy + 6.4f, 5.4f, 205.0f, 335.0f, 1.4f, col, ss);
    } else if (kind == InputLeadingIconKind::Badge) {
        // Minimal ID badge icon
        const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
            D2D1::RectF(cx - 6.0f, cy - 4.8f, cx + 6.0f, cy + 4.8f), 2.2f, 2.2f);
        ui.rt->DrawRoundedRectangle(rr, ui.brush, 1.35f, ss);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 2.3f, cy - 0.5f), 1.3f, 1.3f), ui.brush);
        ui.rt->DrawLine(D2D1::Point2F(cx + 0.8f, cy - 1.4f), D2D1::Point2F(cx + 3.8f, cy - 1.4f), ui.brush, 1.25f, ss);
        ui.rt->DrawLine(D2D1::Point2F(cx + 0.8f, cy + 1.4f), D2D1::Point2F(cx + 3.8f, cy + 1.4f), ui.brush, 1.25f, ss);
    } else {
        // Minimal padlock icon
        const D2D1_ROUNDED_RECT body = D2D1::RoundedRect(
            D2D1::RectF(cx - 4.8f, cy - 0.8f, cx + 4.8f, cy + 5.6f), 1.8f, 1.8f);
        ui.rt->DrawRoundedRectangle(body, ui.brush, 1.4f, ss);
        DrawArcPolyline(ui, cx, cy - 1.2f, 3.0f, 180.0f, 360.0f, 1.4f, col, ss);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 2.4f), 1.0f, 1.0f), ui.brush);
    }
}

} // namespace

// ============================================================================
// Construction / Destruction / Public State Updaters
// ============================================================================

AuthView::AuthView() = default;

AuthView::~AuthView() {
    SecureZeroString(loginPass_);
    SecureZeroString(regPass_);
    SecureZeroString(regConfirm_);
    SecureZeroString(resetNewPass_);
    SecureZeroString(resetConfirm_);
    ReleaseCachedResources();
}

void AuthView::SetCallbacks(AuthViewCallbacks cb) {
    cb_ = std::move(cb);
}

void AuthView::SetToolsReadyCounts(int ready, int total) noexcept {
    toolsReady_ = (std::max)(0, ready);
    toolsTotal_ = (std::max)(1, total);
}

void AuthView::SetBusy(bool busy, const std::wstring& busyLabel, bool oauthWaiting) {
    busy_ = busy;
    oauthWaiting_ = busy && oauthWaiting;
    busyLabel_ = busyLabel;
    if (!busy_) {
        spinnerAngleRad_ = 0.0f;
    }
}

void AuthView::SetError(const std::wstring& errorText) {
    errorText_ = errorText;
}

void AuthView::ShowOAuthUnconfiguredModal(AuthProvider provider) {
    unconfiguredProvider_ = provider;
    innerModal_ = InnerModal::OAuthUnconfigured;
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
}

void AuthView::AcceptLegalFromModal() noexcept {
    regLegalAccepted_ = true;
    errorText_.clear();
}

void AuthView::ResetFormForLogin() noexcept {
    activeTab_ = AuthTab::Login;
    innerModal_ = InnerModal::None;
    rememberMe_ = true;
    regLegalAccepted_ = false;
    busy_ = false;
    oauthWaiting_ = false;
    busyLabel_.clear();
    spinnerAngleRad_ = 0.0f;
    errorText_.clear();
    SecureZeroString(loginPass_);
    showLoginPass_ = false;
    SecureZeroString(regPass_);
    SecureZeroString(regConfirm_);
    showRegPass_ = false;
    SecureZeroString(resetNewPass_);
    SecureZeroString(resetConfirm_);
    showResetPass_ = false;
    resetError_.clear();
    focusedField_ = InputFieldId::LoginUser;
    fieldSelectAll_ = false;
    caretVisible_ = true;
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
}

bool AuthView::IsModalOpen() const noexcept {
    return innerModal_ != InnerModal::None;
}

bool AuthView::HasFocusedInput() const noexcept {
    return innerModal_ != InnerModal::OAuthUnconfigured && focusedField_ != InputFieldId::None;
}

void AuthView::ToggleCaretBlink() noexcept {
    caretVisible_ = !caretVisible_;
}

void AuthView::ResetCaretVisible(bool visible) noexcept {
    caretVisible_ = visible;
}

bool AuthView::IsPointOverFormCard(float x, float y, const D2D1_RECT_F& bounds) const noexcept {
    const LayoutMetrics m = ComputeLayout(bounds);
    if (innerModal_ != InnerModal::None && draw::PointInRect(x, y, m.modalCardRect)) {
        return true;
    }
    return draw::PointInRect(x, y, m.formCardRect);
}

// ============================================================================
// Cached D2D / DirectWrite Device Resources (ZERO Per-Frame Allocations)
// ============================================================================

void AuthView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (!ui.rt || !ui.factory) {
        return;
    }

    if (cachedFactory_ != ui.factory) {
        SafeRelease(roundStrokeStyle_);
        SafeRelease(discordClydeGeo_);
        cachedFactory_ = ui.factory;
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
        if (!fontBrand18Bold_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_BOLD,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    18.0f, L"vi-VN", &fontBrand18Bold_);
        }
        if (!fontWelcome18Bold_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_BOLD,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    18.5f, L"vi-VN", &fontWelcome18Bold_);
        }
        if (!fontHero30Bold_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_BOLD,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    30.0f, L"vi-VN", &fontHero30Bold_);
        }
        if (!fontCardTitle135Semi_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    13.5f, L"vi-VN", &fontCardTitle135Semi_);
        }
        if (!fontBtn13Semi_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    13.0f, L"vi-VN", &fontBtn13Semi_);
        }
        if (!fontInput13_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_REGULAR,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    13.0f, L"vi-VN", &fontInput13_);
        }
        if (!fontLabel115Semi_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    11.5f, L"vi-VN", &fontLabel115Semi_);
        }
        if (!fontMicro11_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_MEDIUM,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    11.0f, L"vi-VN", &fontMicro11_);
        }
    }

    if (cachedRt_ != ui.rt) {
        SafeRelease(brLeftBg_);
        SafeRelease(brLeftHalo_);
        SafeRelease(brLeftGlowTop_);
        SafeRelease(brLeftGlowBot_);
        SafeRelease(brHeroGrad_);
        SafeRelease(brRightBg_);
        SafeRelease(brRightGlow1_);
        SafeRelease(brRightGlow2_);
        SafeRelease(brPrimaryBtn_);
        SafeRelease(brPrimaryBtnHover_);
        cachedRt_ = ui.rt;
    }

    if (!brLeftBg_) {
        brLeftBg_ = CreateVertBrush(ui.rt, Theme::AUTH36_LEFT_TOP, Theme::AUTH36_LEFT_BOT);
    }
    if (!brLeftHalo_) {
        brLeftHalo_ = CreateHaloBrush(ui.rt, Theme::AUTH36_LEFT_HALO);
    }
    if (!brLeftGlowTop_) {
        brLeftGlowTop_ = CreateHaloBrush(ui.rt, Theme::AUTH44_LEFT_GLOW_TOP);
    }
    if (!brLeftGlowBot_) {
        brLeftGlowBot_ = CreateHaloBrush(ui.rt, Theme::AUTH44_LEFT_GLOW_BOT);
    }
    if (!brHeroGrad_) {
        brHeroGrad_ = CreateHorizBrush(ui.rt, Theme::AUTH44_HERO_GRAD_START, Theme::AUTH44_HERO_GRAD_END);
    }
    if (!brRightBg_) {
        brRightBg_ = CreateVertBrush(ui.rt, Theme::AUTH36_RIGHT_TOP, Theme::AUTH36_RIGHT_BOT);
    }
    if (!brRightGlow1_) {
        brRightGlow1_ = CreateHaloBrush(ui.rt, Theme::AUTH44_RIGHT_GLOW_1);
    }
    if (!brRightGlow2_) {
        brRightGlow2_ = CreateHaloBrush(ui.rt, Theme::AUTH44_RIGHT_GLOW_2);
    }
    if (!brPrimaryBtn_) {
        brPrimaryBtn_ = CreateHorizBrush(ui.rt, Theme::AUTH36_BTN_GRAD_START, Theme::AUTH36_BTN_GRAD_END);
    }
    if (!brPrimaryBtnHover_) {
        brPrimaryBtnHover_ = CreateHorizBrush(
            ui.rt,
            Theme::LerpColor(Theme::AUTH36_BTN_GRAD_START, Theme::BRAND34_TITLE_PRIMARY, 0.14f),
            Theme::LerpColor(Theme::AUTH36_BTN_GRAD_END, Theme::AUTH36_BTN_GRAD_START, 0.25f));
    }
}

void AuthView::ReleaseCachedResources() noexcept {
    cachedRt_ = nullptr;
    cachedFactory_ = nullptr;
    SafeRelease(roundStrokeStyle_);
    SafeRelease(discordClydeGeo_);
    SafeRelease(fontBrand18Bold_);
    SafeRelease(fontWelcome18Bold_);
    SafeRelease(fontHero30Bold_);
    SafeRelease(fontCardTitle135Semi_);
    SafeRelease(fontBtn13Semi_);
    SafeRelease(fontInput13_);
    SafeRelease(fontLabel115Semi_);
    SafeRelease(fontMicro11_);
    SafeRelease(brLeftBg_);
    SafeRelease(brLeftHalo_);
    SafeRelease(brLeftGlowTop_);
    SafeRelease(brLeftGlowBot_);
    SafeRelease(brHeroGrad_);
    SafeRelease(brRightBg_);
    SafeRelease(brRightGlow1_);
    SafeRelease(brRightGlow2_);
    SafeRelease(brPrimaryBtn_);
    SafeRelease(brPrimaryBtnHover_);
}

void AuthView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

void AuthView::OnDeactivate() {
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
}

// ============================================================================
// Dynamic 2-Column 1260x780 Layout Computation
// ============================================================================

AuthView::LayoutMetrics AuthView::ComputeLayout(const D2D1_RECT_F& bounds) const noexcept {
    LayoutMetrics m{};
    m.fullRect = bounds;

    const float totalW = (std::max)(640.0f, bounds.right - bounds.left);
    const float totalH = (std::max)(540.0f, bounds.bottom - bounds.top);

    // Exact 480px left column at 1260x780, proportional on narrower viewports
    const float leftW = (totalW >= 1180.0f) ? 480.0f : std::round((std::clamp)(totalW * 0.38f, 340.0f, 480.0f));
    m.leftColRect = D2D1::RectF(bounds.left, bounds.top, bounds.left + leftW, bounds.bottom);
    m.rightColRect = D2D1::RectF(m.leftColRect.right, bounds.top, bounds.right, bounds.bottom);

    // ---- Left Column Layout ----
    const float lx = m.leftColRect.left + 40.0f;
    const float lRight = m.leftColRect.right - 40.0f;
    const float lInnerW = (std::max)(240.0f, lRight - lx);
    const float scaleY = (totalH < 750.0f) ? (totalH / 780.0f) : 1.0f;

    const float brandY = bounds.top + std::round(44.0f * scaleY);
    m.leftLogoRect = D2D1::RectF(lx, brandY, lx + 34.0f, brandY + 34.0f);
    m.leftBrandTextRect = D2D1::RectF(lx + 44.0f, brandY, lx + 160.0f, brandY + 34.0f);
    m.leftVerPillRect = D2D1::RectF(lx + 162.0f, brandY + 6.0f, lx + 206.0f, brandY + 28.0f);

    const float heroY = bounds.top + std::round(148.0f * scaleY);
    m.leftHeadline1Rect = D2D1::RectF(lx, heroY, lRight, heroY + 38.0f);
    m.leftHeadline2Rect = D2D1::RectF(lx, heroY + 39.0f, lRight, heroY + 77.0f);
    m.leftSubRect = D2D1::RectF(lx, heroY + 86.0f, lx + (std::min)(390.0f, lInnerW), heroY + 142.0f);

    const float cardBaseY = bounds.top + std::round(330.0f * scaleY);
    const float cardH = (totalH >= 750.0f) ? 68.0f : 64.0f;
    const float cardStep = (totalH >= 750.0f) ? 82.0f : 76.0f;
    const float cardW = (std::min)(400.0f, lInnerW);
    for (size_t i = 0; i < 3u; ++i) {
        const float cardY = cardBaseY + static_cast<float>(i) * cardStep;
        m.featureCardRects[i] = D2D1::RectF(lx, cardY, lx + cardW, cardY + cardH);
    }

    const float footY = bounds.bottom - ((totalH >= 750.0f) ? 62.0f : 54.0f);
    m.leftFooterRect = D2D1::RectF(lx, footY, lRight, footY + 24.0f);

    // ---- Right Column Centered Form Card (w = 446px) ----
    const float rW = m.rightColRect.right - m.rightColRect.left;
    const float cardWForm = (std::min)(446.0f, (std::max)(340.0f, rW - 44.0f));
    const bool isLogin = (activeTab_ == AuthTab::Login);
    const bool hasErr = !errorText_.empty();
    const float errH = hasErr ? (isLogin ? 24.0f : 22.0f) : 6.0f;
    const float segH = isLogin ? 40.0f : 38.0f;
    const float inputH = isLogin ? 42.0f : ((totalH >= 750.0f) ? 38.0f : 35.0f);
    const float btnH = isLogin ? 44.0f : 42.0f;

    const float welcomeH = isLogin ? 52.0f : 44.0f;
    float formH = 0.0f;
    if (isLogin) {
        // padT(22) + welcome(52) + seg(40) + 14 + oauthRow(42) + 14 + div(20) + 12 +
        // user(18+42+12) + pass(18+42+10) + rem(24) + 8 + err + btn(44) + 14 + guest(22) + 6 + legal(18) + padB(18)
        formH = 22.0f + welcomeH + segH + 14.0f + 42.0f + 14.0f + 20.0f + 12.0f +
                (18.0f + inputH + 12.0f) + (18.0f + inputH + 10.0f) +
                24.0f + 8.0f + errH + btnH + 14.0f + 22.0f + 6.0f + 18.0f + 18.0f;
    } else {
        // padT(16) + welcome(44) + seg(38) + 10 + oauthRow(42) + 10 + div(18) + 8 +
        // disp(16+in+7) + user(16+in+7) + pass(16+in+20+7) + conf(16+in+8) + legal(34) + 6 + err +
        // btn(42) + 10 + guest(20) + 5 + legalF(18) + padB(14)
        formH = 16.0f + welcomeH + segH + 10.0f + 42.0f + 10.0f + 18.0f + 8.0f +
                (16.0f + inputH + 7.0f) + (16.0f + inputH + 7.0f) +
                (16.0f + inputH + 20.0f + 7.0f) + (16.0f + inputH + 8.0f) +
                34.0f + 6.0f + errH + btnH + 10.0f + 20.0f + 5.0f + 18.0f + 14.0f;
    }

    const float rCx = (m.rightColRect.left + m.rightColRect.right) * 0.5f;
    const float rCy = (m.rightColRect.top + m.rightColRect.bottom) * 0.5f;
    const float formLeft = std::round(rCx - cardWForm * 0.5f);
    const float formTop = std::round((std::max)(bounds.top + 14.0f, rCy - formH * 0.5f));
    m.formCardRect = D2D1::RectF(formLeft, formTop, formLeft + cardWForm, formTop + formH);

    const float padX = 24.0f;
    const float fx0 = m.formCardRect.left + padX;
    const float fx1 = m.formCardRect.right - padX;
    const float fw = fx1 - fx0;
    float y = m.formCardRect.top + (isLogin ? 22.0f : 16.0f);

    // Welcome Title + 1-Line Subtitle
    m.welcomeTitleRect = D2D1::RectF(fx0, y, fx1, y + 24.0f);
    m.welcomeSubRect = D2D1::RectF(fx0, y + 24.0f, fx1, y + 40.0f);
    y += welcomeH;

    // Segmented Control
    m.segWrapRect = D2D1::RectF(fx0, y, fx1, y + segH);
    const float segInnerW = (fw - 8.0f) * 0.5f;
    m.tabLoginRect = D2D1::RectF(fx0 + 4.0f, y + 4.0f, fx0 + 4.0f + segInnerW, y + segH - 4.0f);
    m.tabRegisterRect = D2D1::RectF(m.tabLoginRect.right, y + 4.0f, fx1 - 4.0f, y + segH - 4.0f);
    y += segH + (isLogin ? 14.0f : 10.0f);

    // 2-Column Side-by-Side OAuth buttons (Discord | Google, gap = 10px, h = 42px, r = 10px)
    constexpr float kOAuthGap = 10.0f;
    const float oauthW = std::floor((fw - kOAuthGap) * 0.5f);
    m.btnDiscordRect = D2D1::RectF(fx0, y, fx0 + oauthW, y + 42.0f);
    m.btnGoogleRect = D2D1::RectF(m.btnDiscordRect.right + kOAuthGap, y, fx1, y + 42.0f);
    y += 42.0f + (isLogin ? 14.0f : 10.0f);

    // Divider
    const float divH = isLogin ? 20.0f : 18.0f;
    m.dividerRect = D2D1::RectF(fx0, y, fx1, y + divH);
    y += divH + (isLogin ? 12.0f : 8.0f);

    if (isLogin) {
        y += 18.0f;
        m.loginUserRect = D2D1::RectF(fx0, y, fx1, y + inputH);
        y += inputH + 12.0f;

        y += 18.0f;
        m.loginPassRect = D2D1::RectF(fx0, y, fx1, y + inputH);
        m.loginEyeRect = D2D1::RectF(fx1 - 36.0f, y + 4.0f, fx1 - 4.0f, y + inputH - 4.0f);
        y += inputH + 10.0f;

        m.forgotLinkRect = D2D1::RectF(fx1 - 108.0f, y, fx1, y + 24.0f);
        m.rememberCheckRect = D2D1::RectF(fx0, y + 4.0f, fx0 + 16.0f, y + 20.0f);
        m.rememberRowHitRect = D2D1::RectF(fx0, y, (std::max)(fx0 + 140.0f, m.forgotLinkRect.left - 8.0f), y + 24.0f);
        y += 24.0f + 8.0f;
    } else {
        y += 16.0f;
        m.regDisplayRect = D2D1::RectF(fx0, y, fx1, y + inputH);
        y += inputH + 7.0f;

        y += 16.0f;
        m.regUserRect = D2D1::RectF(fx0, y, fx1, y + inputH);
        y += inputH + 7.0f;

        y += 16.0f;
        m.regPassRect = D2D1::RectF(fx0, y, fx1, y + inputH);
        m.regEyeRect = D2D1::RectF(fx1 - 36.0f, y + 3.0f, fx1 - 4.0f, y + inputH - 3.0f);
        y += inputH + 3.0f;

        m.strengthRowRect = D2D1::RectF(fx0, y, fx1, y + 17.0f);
        y += 17.0f + 7.0f;

        y += 16.0f;
        m.regConfirmRect = D2D1::RectF(fx0, y, fx1, y + inputH);
        y += inputH + 8.0f;

        // Mandatory Legal Checkbox + 2 inline clickable blue links
        m.regLegalCheckRect = D2D1::RectF(fx0, y + 2.0f, fx0 + 16.0f, y + 18.0f);
        m.regLegalCheckHitRect = D2D1::RectF(fx0, y, fx0 + 106.0f, y + 19.0f);
        m.regLegalTermsRect = D2D1::RectF(fx0 + 107.0f, y, fx0 + 221.0f, y + 19.0f);
        m.regLegalPrivacyRect = D2D1::RectF(fx0 + 24.0f, y + 17.0f, fx0 + 140.0f, y + 34.0f);
        y += 34.0f + 6.0f;
    }

    m.errorRect = D2D1::RectF(fx0, y, fx1, y + errH);
    y += errH;

    if (busy_ && oauthWaiting_) {
        constexpr float kCancelW = 74.0f;
        constexpr float kCancelGap = 8.0f;
        m.btnCancelOAuthRect = D2D1::RectF(fx1 - kCancelW, y, fx1, y + btnH);
        m.primaryBtnRect = D2D1::RectF(fx0, y, m.btnCancelOAuthRect.left - kCancelGap, y + btnH);
    } else {
        m.primaryBtnRect = D2D1::RectF(fx0, y, fx1, y + btnH);
        m.btnCancelOAuthRect = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    }
    y += btnH + (isLogin ? 14.0f : 10.0f);

    const float guestH = isLogin ? 22.0f : 20.0f;
    m.guestLinkRect = D2D1::RectF(fx0 + 20.0f, y, fx1 - 20.0f, y + guestH);
    y += guestH + (isLogin ? 6.0f : 5.0f);

    const float footLinkH = 18.0f;
    const float midX = (fx0 + fx1) * 0.5f;
    m.footerTermsRect = D2D1::RectF(midX - 134.0f, y, midX - 8.0f, y + footLinkH);
    m.footerPrivacyRect = D2D1::RectF(midX + 8.0f, y, midX + 140.0f, y + footLinkH);

    // ---- Inner Modals (Centered over fullRect) ----
    const float cx = (bounds.left + bounds.right) * 0.5f;
    const float cy = (bounds.top + bounds.bottom) * 0.5f;

    if (innerModal_ == InnerModal::OAuthUnconfigured) {
        const float mw = (std::min)(500.0f, totalW - 48.0f);
        const float mh = 232.0f;
        m.modalCardRect = D2D1::RectF(
            std::round(cx - mw * 0.5f), std::round(cy - mh * 0.5f),
            std::round(cx + mw * 0.5f), std::round(cy + mh * 0.5f));
        m.modalCloseRect = D2D1::RectF(
            m.modalCardRect.right - 40.0f, m.modalCardRect.top + 14.0f,
            m.modalCardRect.right - 14.0f, m.modalCardRect.top + 40.0f);

        const float footBot = m.modalCardRect.bottom - 18.0f;
        const float footTop = footBot - 38.0f;
        m.modalPriBtnRect = D2D1::RectF(m.modalCardRect.right - 22.0f - 236.0f, footTop,
                                        m.modalCardRect.right - 22.0f, footBot);
        m.modalSecBtnRect = D2D1::RectF(m.modalCardRect.left + 22.0f, footTop,
                                        m.modalPriBtnRect.left - 12.0f, footBot);
    } else if (innerModal_ == InnerModal::ForgotPassword) {
        const float mw = (std::min)(440.0f, totalW - 48.0f);
        const float mh = 344.0f;
        m.modalCardRect = D2D1::RectF(
            std::round(cx - mw * 0.5f), std::round(cy - mh * 0.5f),
            std::round(cx + mw * 0.5f), std::round(cy + mh * 0.5f));
        m.modalCloseRect = D2D1::RectF(
            m.modalCardRect.right - 40.0f, m.modalCardRect.top + 14.0f,
            m.modalCardRect.right - 14.0f, m.modalCardRect.top + 40.0f);

        const float mx0 = m.modalCardRect.left + 22.0f;
        const float mx1 = m.modalCardRect.right - 22.0f;
        float my = m.modalCardRect.top + 66.0f;

        my += 16.0f;
        m.resetUserRect = D2D1::RectF(mx0, my, mx1, my + 38.0f);
        my += 38.0f + 10.0f;

        my += 16.0f;
        m.resetNewPassRect = D2D1::RectF(mx0, my, mx1, my + 38.0f);
        m.resetEyeRect = D2D1::RectF(mx1 - 36.0f, my + 3.0f, mx1 - 4.0f, my + 35.0f);
        my += 38.0f + 10.0f;

        my += 16.0f;
        m.resetConfirmRect = D2D1::RectF(mx0, my, mx1, my + 38.0f);
        my += 38.0f + 6.0f;

        m.resetErrorRect = D2D1::RectF(mx0, my, mx1, my + 20.0f);

        const float footBot = m.modalCardRect.bottom - 18.0f;
        const float footTop = footBot - 38.0f;
        m.modalPriBtnRect = D2D1::RectF(mx1 - 168.0f, footTop, mx1, footBot);
        m.modalSecBtnRect = D2D1::RectF(m.modalPriBtnRect.left - 10.0f - 90.0f, footTop,
                                        m.modalPriBtnRect.left - 10.0f, footBot);
    }

    return m;
}

// ============================================================================
// Hit Testing
// ============================================================================

AuthView::HitKind AuthView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (innerModal_ != InnerModal::None) {
        if (!busy_) {
            if (draw::PointInRect(x, y, m.modalCloseRect)) {
                return HitKind::ModalClose;
            }
            if (draw::PointInRect(x, y, m.modalSecBtnRect)) {
                return HitKind::ModalBtnSecondary;
            }
            if (draw::PointInRect(x, y, m.modalPriBtnRect)) {
                return HitKind::ModalBtnPrimary;
            }
            if (innerModal_ == InnerModal::ForgotPassword) {
                if (draw::PointInRect(x, y, m.resetEyeRect)) {
                    return HitKind::BtnResetEye;
                }
                if (draw::PointInRect(x, y, m.resetUserRect)) {
                    return HitKind::InputResetUser;
                }
                if (draw::PointInRect(x, y, m.resetNewPassRect)) {
                    return HitKind::InputResetNewPass;
                }
                if (draw::PointInRect(x, y, m.resetConfirmRect)) {
                    return HitKind::InputResetConfirm;
                }
            }
            if (!draw::PointInRect(x, y, m.modalCardRect)) {
                return HitKind::ModalScrim;
            }
        }
        return HitKind::None;
    }

    if (busy_) {
        if (oauthWaiting_ && draw::PointInRect(x, y, m.btnCancelOAuthRect)) {
            return HitKind::BtnCancelOAuth;
        }
        return HitKind::None;
    }

    if (draw::PointInRect(x, y, m.tabLoginRect)) {
        return HitKind::TabLogin;
    }
    if (draw::PointInRect(x, y, m.tabRegisterRect)) {
        return HitKind::TabRegister;
    }
    if (draw::PointInRect(x, y, m.btnDiscordRect)) {
        return HitKind::BtnDiscord;
    }
    if (draw::PointInRect(x, y, m.btnGoogleRect)) {
        return HitKind::BtnGoogle;
    }

    if (activeTab_ == AuthTab::Login) {
        if (draw::PointInRect(x, y, m.loginEyeRect)) {
            return HitKind::BtnLoginEye;
        }
        if (draw::PointInRect(x, y, m.loginUserRect)) {
            return HitKind::InputLoginUser;
        }
        if (draw::PointInRect(x, y, m.loginPassRect)) {
            return HitKind::InputLoginPass;
        }
        if (draw::PointInRect(x, y, m.rememberRowHitRect)) {
            return HitKind::CheckRemember;
        }
        if (draw::PointInRect(x, y, m.forgotLinkRect)) {
            return HitKind::LinkForgotPass;
        }
    } else {
        if (draw::PointInRect(x, y, m.regEyeRect)) {
            return HitKind::BtnRegEye;
        }
        if (draw::PointInRect(x, y, m.regDisplayRect)) {
            return HitKind::InputRegDisplay;
        }
        if (draw::PointInRect(x, y, m.regUserRect)) {
            return HitKind::InputRegUser;
        }
        if (draw::PointInRect(x, y, m.regPassRect)) {
            return HitKind::InputRegPass;
        }
        if (draw::PointInRect(x, y, m.regConfirmRect)) {
            return HitKind::InputRegConfirm;
        }
        if (draw::PointInRect(x, y, m.regLegalTermsRect)) {
            return HitKind::LinkRegTerms;
        }
        if (draw::PointInRect(x, y, m.regLegalPrivacyRect)) {
            return HitKind::LinkRegPrivacy;
        }
        if (draw::PointInRect(x, y, m.regLegalCheckHitRect)) {
            return HitKind::CheckRegLegal;
        }
    }

    if (draw::PointInRect(x, y, m.primaryBtnRect)) {
        return HitKind::BtnPrimarySubmit;
    }
    if (draw::PointInRect(x, y, m.guestLinkRect)) {
        return HitKind::LinkGuest;
    }
    if (draw::PointInRect(x, y, m.footerTermsRect)) {
        return HitKind::LinkFooterTerms;
    }
    if (draw::PointInRect(x, y, m.footerPrivacyRect)) {
        return HitKind::LinkFooterPrivacy;
    }

    return HitKind::None;
}

// ============================================================================
// Field Storage, Focus Cycling & RAII Win32 Clipboard Helpers
// ============================================================================

std::wstring* AuthView::GetFieldStorage(InputFieldId field) noexcept {
    switch (field) {
    case InputFieldId::LoginUser:        return &loginUser_;
    case InputFieldId::LoginPass:        return &loginPass_;
    case InputFieldId::RegDisplay:       return &regDisplay_;
    case InputFieldId::RegUser:          return &regUser_;
    case InputFieldId::RegPass:          return &regPass_;
    case InputFieldId::RegConfirm:       return &regConfirm_;
    case InputFieldId::ResetUser:        return &resetUser_;
    case InputFieldId::ResetNewPass:     return &resetNewPass_;
    case InputFieldId::ResetConfirmPass: return &resetConfirm_;
    case InputFieldId::None:
    default:                             return nullptr;
    }
}

const std::wstring* AuthView::GetFieldStorage(InputFieldId field) const noexcept {
    switch (field) {
    case InputFieldId::LoginUser:        return &loginUser_;
    case InputFieldId::LoginPass:        return &loginPass_;
    case InputFieldId::RegDisplay:       return &regDisplay_;
    case InputFieldId::RegUser:          return &regUser_;
    case InputFieldId::RegPass:          return &regPass_;
    case InputFieldId::RegConfirm:       return &regConfirm_;
    case InputFieldId::ResetUser:        return &resetUser_;
    case InputFieldId::ResetNewPass:     return &resetNewPass_;
    case InputFieldId::ResetConfirmPass: return &resetConfirm_;
    case InputFieldId::None:
    default:                             return nullptr;
    }
}

bool AuthView::IsFieldMasked(InputFieldId field) const noexcept {
    switch (field) {
    case InputFieldId::LoginPass:
        return !showLoginPass_;
    case InputFieldId::RegPass:
    case InputFieldId::RegConfirm:
        return !showRegPass_;
    case InputFieldId::ResetNewPass:
    case InputFieldId::ResetConfirmPass:
        return !showResetPass_;
    default:
        return false;
    }
}

size_t AuthView::GetFieldMaxLen(InputFieldId field) const noexcept {
    switch (field) {
    case InputFieldId::LoginUser:
    case InputFieldId::RegUser:
    case InputFieldId::RegDisplay:
    case InputFieldId::ResetUser:
        return 64u;
    case InputFieldId::LoginPass:
    case InputFieldId::RegPass:
    case InputFieldId::RegConfirm:
    case InputFieldId::ResetNewPass:
    case InputFieldId::ResetConfirmPass:
        return 72u;
    default:
        return 0u;
    }
}

void AuthView::FocusField(InputFieldId field) noexcept {
    if (focusedField_ != field) {
        focusedField_ = field;
        fieldSelectAll_ = false;
    }
    caretVisible_ = true;
}

void AuthView::CycleFocus(bool reverse) noexcept {
    if (innerModal_ == InnerModal::ForgotPassword) {
        static constexpr std::array<InputFieldId, 3> kResetOrder = {
            InputFieldId::ResetUser, InputFieldId::ResetNewPass, InputFieldId::ResetConfirmPass
        };
        int idx = 0;
        for (int i = 0; i < 3; ++i) {
            if (kResetOrder[static_cast<size_t>(i)] == focusedField_) {
                idx = reverse ? ((i + 2) % 3) : ((i + 1) % 3);
                FocusField(kResetOrder[static_cast<size_t>(idx)]);
                return;
            }
        }
        FocusField(kResetOrder[0]);
        return;
    }

    if (innerModal_ != InnerModal::None) {
        return;
    }

    if (activeTab_ == AuthTab::Login) {
        if (focusedField_ == InputFieldId::LoginUser) {
            FocusField(InputFieldId::LoginPass);
        } else {
            FocusField(InputFieldId::LoginUser);
        }
    } else {
        static constexpr std::array<InputFieldId, 4> kRegOrder = {
            InputFieldId::RegDisplay, InputFieldId::RegUser, InputFieldId::RegPass, InputFieldId::RegConfirm
        };
        for (int i = 0; i < 4; ++i) {
            if (kRegOrder[static_cast<size_t>(i)] == focusedField_) {
                const int nextIdx = reverse ? ((i + 3) % 4) : ((i + 1) % 4);
                FocusField(kRegOrder[static_cast<size_t>(nextIdx)]);
                return;
            }
        }
        FocusField(kRegOrder[0]);
    }
}

void AuthView::PasteClipboardIntoActiveField() {
    std::wstring* dst = GetFieldStorage(focusedField_);
    if (!dst) {
        return;
    }
    const size_t maxLen = GetFieldMaxLen(focusedField_);
    if (maxLen == 0u) {
        return;
    }

    ScopedClipboard clip(nullptr);
    if (!clip) {
        return;
    }
    HANDLE hData = ::GetClipboardData(CF_UNICODETEXT);
    if (!hData) {
        return;
    }
    ScopedGlobalLock lock(hData);
    if (!lock) {
        return;
    }
    const auto* raw = static_cast<const wchar_t*>(lock.Get());
    if (!raw) {
        return;
    }

    if (fieldSelectAll_) {
        dst->clear();
        fieldSelectAll_ = false;
    }

    for (size_t i = 0; raw[i] != L'\0' && dst->size() < maxLen; ++i) {
        const wchar_t ch = raw[i];
        if (ch < 0x20 || ch == 0x7F) {
            continue;
        }
        dst->push_back(ch);
    }
}

void AuthView::CopyActiveFieldToClipboard() const {
    // Hard security rule: NEVER copy masked password field!
    if (IsFieldMasked(focusedField_)) {
        return;
    }
    const std::wstring* src = GetFieldStorage(focusedField_);
    if (!src || src->empty()) {
        return;
    }

    ScopedClipboard clip(nullptr);
    if (!clip) {
        return;
    }
    if (!::EmptyClipboard()) {
        return;
    }

    const size_t bytes = (src->size() + 1u) * sizeof(wchar_t);
    HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) {
        return;
    }
    {
        ScopedGlobalLock lock(hMem);
        if (!lock) {
            ::GlobalFree(hMem);
            return;
        }
        std::memcpy(lock.GetMutable(), src->c_str(), bytes);
    }
    if (!::SetClipboardData(CF_UNICODETEXT, hMem)) {
        ::GlobalFree(hMem);
    }
}

// ============================================================================
// Form Mode Switching & Submission
// ============================================================================

void AuthView::SwitchTab(AuthTab tab) noexcept {
    if (activeTab_ == tab) {
        return;
    }
    activeTab_ = tab;
    errorText_.clear();
    fieldSelectAll_ = false;
    focusedField_ = (tab == AuthTab::Login) ? InputFieldId::LoginUser : InputFieldId::RegDisplay;
    caretVisible_ = true;
}

void AuthView::OpenForgotPasswordModal() {
    innerModal_ = InnerModal::ForgotPassword;
    resetUser_ = loginUser_;
    resetNewPass_.clear();
    resetConfirm_.clear();
    showResetPass_ = false;
    resetError_.clear();
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
    FocusField(resetUser_.empty() ? InputFieldId::ResetUser : InputFieldId::ResetNewPass);
}

void AuthView::CloseInnerModal() noexcept {
    innerModal_ = InnerModal::None;
    resetError_.clear();
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
    FocusField((activeTab_ == AuthTab::Login) ? InputFieldId::LoginUser : InputFieldId::RegDisplay);
}

void AuthView::SubmitCurrentForm() {
    if (busy_) {
        return;
    }
    errorText_.clear();

    if (activeTab_ == AuthTab::Login) {
        const std::wstring u = TrimWideCopy(loginUser_);
        if (u.empty()) {
            errorText_ = L"Vui lòng nhập tên đăng nhập hoặc email.";
            FocusField(InputFieldId::LoginUser);
            return;
        }
        if (loginPass_.empty()) {
            errorText_ = L"Vui lòng nhập mật khẩu.";
            FocusField(InputFieldId::LoginPass);
            return;
        }
        if (cb_.onLoginLocal) {
            cb_.onLoginLocal(u, loginPass_, rememberMe_);
        }
        return;
    }

    // Register validation
    const std::wstring disp = TrimWideCopy(regDisplay_);
    const std::wstring user = TrimWideCopy(regUser_);
    if (disp.size() < 3u) {
        errorText_ = L"Tên hiển thị phải có ít nhất 3 ký tự.";
        FocusField(InputFieldId::RegDisplay);
        return;
    }
    if (user.size() < 3u) {
        errorText_ = L"Tên đăng nhập / Email phải có ít nhất 3 ký tự.";
        FocusField(InputFieldId::RegUser);
        return;
    }
    if (regPass_.size() < 6u) {
        errorText_ = L"Mật khẩu phải có ít nhất 6 ký tự.";
        FocusField(InputFieldId::RegPass);
        return;
    }
    if (regPass_ != regConfirm_) {
        errorText_ = L"Mật khẩu xác nhận không khớp.";
        FocusField(InputFieldId::RegConfirm);
        return;
    }
    if (!regLegalAccepted_) {
        errorText_ = L"Vui lòng đồng ý với Điều khoản sử dụng & Chính sách bảo mật.";
        return;
    }
    if (cb_.onRegisterLocal) {
        cb_.onRegisterLocal(disp, user, regPass_, rememberMe_);
    }
}

void AuthView::SubmitForgotPasswordModal() {
    if (busy_) {
        return;
    }
    resetError_.clear();

    const std::wstring user = TrimWideCopy(resetUser_);
    if (user.size() < 3u) {
        resetError_ = L"Vui lòng nhập tên đăng nhập đã tạo trên máy.";
        FocusField(InputFieldId::ResetUser);
        return;
    }
    if (resetNewPass_.size() < 6u) {
        resetError_ = L"Mật khẩu mới phải có ít nhất 6 ký tự.";
        FocusField(InputFieldId::ResetNewPass);
        return;
    }
    if (resetNewPass_ != resetConfirm_) {
        resetError_ = L"Xác nhận mật khẩu mới chưa khớp.";
        FocusField(InputFieldId::ResetConfirmPass);
        return;
    }

    std::wstring newPassCopy = resetNewPass_;
    SecureZeroString(resetNewPass_);
    SecureZeroString(resetConfirm_);
    loginUser_ = user;
    SecureZeroString(loginPass_);
    CloseInnerModal();
    if (cb_.onResetLocalPassword) {
        cb_.onResetLocalPassword(user, newPassCopy);
    }
    SecureZeroString(newPassCopy);
}

// ============================================================================
// Mouse, Keyboard, Cursor & Animation Overrides
// ============================================================================

bool AuthView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitKind next = HitTest(x, y, m);
    if (next != hover_) {
        hover_ = next;
        return true;
    }
    return false;
}

bool AuthView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitKind hit = HitTest(x, y, m);
    hover_ = hit;
    pressed_ = hit;

    switch (hit) {
    case HitKind::InputLoginUser:    FocusField(InputFieldId::LoginUser); return true;
    case HitKind::InputLoginPass:    FocusField(InputFieldId::LoginPass); return true;
    case HitKind::InputRegDisplay:   FocusField(InputFieldId::RegDisplay); return true;
    case HitKind::InputRegUser:      FocusField(InputFieldId::RegUser); return true;
    case HitKind::InputRegPass:      FocusField(InputFieldId::RegPass); return true;
    case HitKind::InputRegConfirm:   FocusField(InputFieldId::RegConfirm); return true;
    case HitKind::InputResetUser:    FocusField(InputFieldId::ResetUser); return true;
    case HitKind::InputResetNewPass: FocusField(InputFieldId::ResetNewPass); return true;
    case HitKind::InputResetConfirm: FocusField(InputFieldId::ResetConfirmPass); return true;
    case HitKind::None:
        if (focusedField_ != InputFieldId::None) {
            focusedField_ = InputFieldId::None;
            fieldSelectAll_ = false;
            return true;
        }
        break;
    default:
        break;
    }
    return hit != HitKind::None || innerModal_ != InnerModal::None;
}

bool AuthView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitKind hit = HitTest(x, y, m);
    const HitKind down = pressed_;
    pressed_ = HitKind::None;
    hover_ = hit;

    if (hit == HitKind::None || hit != down) {
        return down != HitKind::None || innerModal_ != InnerModal::None;
    }

    if (innerModal_ != InnerModal::None) {
        switch (hit) {
        case HitKind::ModalClose:
        case HitKind::ModalScrim:
            CloseInnerModal();
            return true;
        case HitKind::ModalBtnSecondary:
            if (innerModal_ == InnerModal::OAuthUnconfigured) {
                if (cb_.onOpenOAuthConfigFile) {
                    cb_.onOpenOAuthConfigFile();
                }
            } else {
                CloseInnerModal();
            }
            return true;
        case HitKind::ModalBtnPrimary:
            if (innerModal_ == InnerModal::OAuthUnconfigured) {
                CloseInnerModal();
                SwitchTab(AuthTab::Login);
                FocusField(InputFieldId::LoginUser);
            } else if (innerModal_ == InnerModal::ForgotPassword) {
                SubmitForgotPasswordModal();
            }
            return true;
        case HitKind::BtnResetEye:
            showResetPass_ = !showResetPass_;
            return true;
        default:
            return true;
        }
    }

    switch (hit) {
    case HitKind::TabLogin:
        SwitchTab(AuthTab::Login);
        return true;
    case HitKind::TabRegister:
        SwitchTab(AuthTab::Register);
        return true;
    case HitKind::BtnDiscord:
        errorText_.clear();
        if (cb_.onOAuthLogin) {
            cb_.onOAuthLogin(AuthProvider::Discord);
        }
        return true;
    case HitKind::BtnGoogle:
        errorText_.clear();
        if (cb_.onOAuthLogin) {
            cb_.onOAuthLogin(AuthProvider::Google);
        }
        return true;
    case HitKind::BtnLoginEye:
        showLoginPass_ = !showLoginPass_;
        return true;
    case HitKind::BtnRegEye:
        showRegPass_ = !showRegPass_;
        return true;
    case HitKind::CheckRemember:
        rememberMe_ = !rememberMe_;
        return true;
    case HitKind::LinkForgotPass:
        OpenForgotPasswordModal();
        return true;
    case HitKind::CheckRegLegal:
        regLegalAccepted_ = !regLegalAccepted_;
        if (regLegalAccepted_) {
            errorText_.clear();
        }
        return true;
    case HitKind::LinkRegTerms:
        if (cb_.onOpenLegal) {
            cb_.onOpenLegal(LegalTab::Terms, true);
        }
        return true;
    case HitKind::LinkRegPrivacy:
        if (cb_.onOpenLegal) {
            cb_.onOpenLegal(LegalTab::Privacy, true);
        }
        return true;
    case HitKind::BtnPrimarySubmit:
        SubmitCurrentForm();
        return true;
    case HitKind::BtnCancelOAuth:
        if (cb_.onCancelOAuth) {
            cb_.onCancelOAuth();
        }
        return true;
    case HitKind::LinkGuest:
        errorText_.clear();
        if (cb_.onContinueGuest) {
            cb_.onContinueGuest();
        }
        return true;
    case HitKind::LinkFooterTerms:
        if (cb_.onOpenLegal) {
            cb_.onOpenLegal(LegalTab::Terms, false);
        }
        return true;
    case HitKind::LinkFooterPrivacy:
        if (cb_.onOpenLegal) {
            cb_.onOpenLegal(LegalTab::Privacy, false);
        }
        return true;
    default:
        return false;
    }
}

bool AuthView::OnChar(wchar_t ch) {
    if (busy_ || innerModal_ == InnerModal::OAuthUnconfigured) {
        return false;
    }
    if (focusedField_ == InputFieldId::None) {
        return false;
    }
    // Control chars (Backspace/Tab/Enter/Esc/Ctrl+A/C/V) handled in OnKeyDown
    if (ch < 0x20 || ch == 0x7F) {
        return true;
    }

    std::wstring* dst = GetFieldStorage(focusedField_);
    if (!dst) {
        return false;
    }
    const size_t maxLen = GetFieldMaxLen(focusedField_);
    if (fieldSelectAll_) {
        dst->clear();
        fieldSelectAll_ = false;
    }
    if (dst->size() < maxLen) {
        dst->push_back(ch);
    }
    caretVisible_ = true;
    if (innerModal_ == InnerModal::ForgotPassword) {
        resetError_.clear();
    } else {
        errorText_.clear();
    }
    return true;
}

bool AuthView::OnKeyDown(WPARAM vk) {
    if (busy_) {
        if (vk == VK_ESCAPE && oauthWaiting_ && cb_.onCancelOAuth) {
            cb_.onCancelOAuth();
            return true;
        }
        return true;
    }

    if (vk == VK_ESCAPE) {
        if (innerModal_ != InnerModal::None) {
            CloseInnerModal();
            return true;
        }
        if (focusedField_ != InputFieldId::None) {
            focusedField_ = InputFieldId::None;
            fieldSelectAll_ = false;
            return true;
        }
        return false;
    }

    if (vk == VK_RETURN) {
        if (innerModal_ == InnerModal::OAuthUnconfigured) {
            CloseInnerModal();
            SwitchTab(AuthTab::Login);
            FocusField(InputFieldId::LoginUser);
            return true;
        }
        if (innerModal_ == InnerModal::ForgotPassword) {
            SubmitForgotPasswordModal();
            return true;
        }
        SubmitCurrentForm();
        return true;
    }

    if (innerModal_ == InnerModal::OAuthUnconfigured) {
        return true; // Modal captures keyboard while open
    }

    if (vk == VK_TAB) {
        const bool shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
        CycleFocus(shift);
        return true;
    }

    const bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (ctrl) {
        if (vk == static_cast<WPARAM>('A')) {
            const std::wstring* cur = GetFieldStorage(focusedField_);
            if (cur && !cur->empty()) {
                fieldSelectAll_ = true;
                return true;
            }
            return false;
        }
        if (vk == static_cast<WPARAM>('C')) {
            CopyActiveFieldToClipboard();
            return true;
        }
        if (vk == static_cast<WPARAM>('V')) {
            PasteClipboardIntoActiveField();
            caretVisible_ = true;
            if (innerModal_ == InnerModal::ForgotPassword) {
                resetError_.clear();
            } else {
                errorText_.clear();
            }
            return true;
        }
    }

    if (vk == VK_BACK || vk == VK_DELETE) {
        std::wstring* dst = GetFieldStorage(focusedField_);
        if (!dst) {
            return false;
        }
        if (fieldSelectAll_) {
            dst->clear();
            fieldSelectAll_ = false;
        } else if (vk == VK_BACK && !dst->empty()) {
            dst->pop_back();
        }
        caretVisible_ = true;
        if (innerModal_ == InnerModal::ForgotPassword) {
            resetError_.clear();
        } else {
            errorText_.clear();
        }
        return true;
    }

    return false;
}

bool AuthView::WantsHandCursor() const noexcept {
    switch (hover_) {
    case HitKind::None:
    case HitKind::ModalScrim:
    case HitKind::InputLoginUser:
    case HitKind::InputLoginPass:
    case HitKind::InputRegDisplay:
    case HitKind::InputRegUser:
    case HitKind::InputRegPass:
    case HitKind::InputRegConfirm:
    case HitKind::InputResetUser:
    case HitKind::InputResetNewPass:
    case HitKind::InputResetConfirm:
        return false;
    default:
        return true;
    }
}

UiCursor AuthView::GetDesiredCursor() const noexcept {
    switch (hover_) {
    case HitKind::InputLoginUser:
    case HitKind::InputLoginPass:
    case HitKind::InputRegDisplay:
    case HitKind::InputRegUser:
    case HitKind::InputRegPass:
    case HitKind::InputRegConfirm:
    case HitKind::InputResetUser:
    case HitKind::InputResetNewPass:
    case HitKind::InputResetConfirm:
        return UiCursor::IBeam;
    default:
        return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
    }
}

bool AuthView::UpdateAnimation(float dtSeconds) {
    if (!busy_) {
        return false;
    }
    spinnerAngleRad_ += (std::clamp)(dtSeconds, 0.0f, 0.1f) * 5.2f;
    if (spinnerAngleRad_ > 2.0f * kPi) {
        spinnerAngleRad_ -= 2.0f * kPi;
    }
    return true;
}

bool AuthView::NeedsAnimation() const noexcept {
    // 0.0000% CPU idle when settled! Animates ONLY while busy spinner is active.
    return busy_;
}

// ============================================================================
// Direct2D Rendering (ZERO PushLayer, ZERO Hardcoded Hex, ZERO Lightning)
// ============================================================================

void AuthView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    EnsureCachedResources(ui);
    const LayoutMetrics m = ComputeLayout(bounds);

    RenderLeftColumn(ui, m);
    RenderRightColumn(ui, m);

    if (innerModal_ != InnerModal::None) {
        RenderInnerModal(ui, m);
    }
}

void AuthView::RenderLeftColumn(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.leftColRect;
    ui.rt->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    // 1. Deep obsidian gradient background
    FillVertGradientRect(ui, brLeftBg_, r, Theme::AUTH36_LEFT_TOP);

    // 2. Subtle 24px technical dot grid
    const D2D1_COLOR_F dotCol = draw::ApplyContentAlpha(ui, Theme::AUTH36_LEFT_DOT);
    if (dotCol.a > 0.0005f) {
        ui.brush->SetColor(dotCol);
        for (float y = r.top + 24.0f; y < r.bottom - 12.0f; y += 24.0f) {
            for (float x = r.left + 24.0f; x < r.right - 12.0f; x += 24.0f) {
                ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 1.0f, 1.0f), ui.brush);
            }
        }
    }

    // 3. Dual subtle radial ambient glows (top-left electric-blue + bottom-right cyan-slate, ZERO PushLayer!)
    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (brLeftGlowTop_) {
        const float gx = r.left + 86.0f;
        const float gy = r.top + 96.0f;
        constexpr float gRad = 260.0f;
        brLeftGlowTop_->SetCenter(D2D1::Point2F(gx, gy));
        brLeftGlowTop_->SetRadiusX(gRad);
        brLeftGlowTop_->SetRadiusY(gRad);
        brLeftGlowTop_->SetOpacity(op);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gx, gy), gRad, gRad), brLeftGlowTop_);
    }
    if (brLeftGlowBot_) {
        const float gx = r.right - 72.0f;
        const float gy = r.bottom - 92.0f;
        constexpr float gRad = 240.0f;
        brLeftGlowBot_->SetCenter(D2D1::Point2F(gx, gy));
        brLeftGlowBot_->SetRadiusX(gRad);
        brLeftGlowBot_->SetRadiusY(gRad);
        brLeftGlowBot_->SetOpacity(op);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gx, gy), gRad, gRad), brLeftGlowBot_);
    }
    if (brLeftHalo_) {
        const float hx = r.left + 76.0f;
        const float hy = r.bottom - 70.0f;
        constexpr float hRad = 220.0f;
        brLeftHalo_->SetCenter(D2D1::Point2F(hx, hy));
        brLeftHalo_->SetRadiusX(hRad);
        brLeftHalo_->SetRadiusY(hRad);
        brLeftHalo_->SetOpacity(op * 0.7f);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(hx, hy), hRad, hRad), brLeftHalo_);
    }

    // 4. Four 12px cyan technical L-brackets
    constexpr float kBi = 18.0f;
    constexpr float kBl = 12.0f;
    DrawLBracket(ui, r.left + kBi, r.top + kBi, kBl, kBl, Theme::AUTH36_LEFT_BRACKET, roundStrokeStyle_);
    DrawLBracket(ui, r.right - kBi, r.top + kBi, -kBl, kBl, Theme::AUTH36_LEFT_BRACKET, roundStrokeStyle_);
    DrawLBracket(ui, r.left + kBi, r.bottom - kBi, kBl, -kBl, Theme::AUTH36_LEFT_BRACKET, roundStrokeStyle_);
    DrawLBracket(ui, r.right - kBi, r.bottom - kBi, -kBl, -kBl, Theme::AUTH36_LEFT_BRACKET, roundStrokeStyle_);

    // 5. Top Brand Row (34x34 Taskbar logo + "VOLT Engine" + "v3.0" pill)
    BrandAssets::DrawLogo(ui, m.leftLogoRect, 8.0f);
    draw::DrawTextEllipsis(
        ui,
        kAppBrandName,
        fontBrand18Bold_ ? fontBrand18Bold_ : ui.fontHeading,
        m.leftBrandTextRect,
        Theme::TEXT_ON_ACCENT,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawPastelBadge(
        ui,
        m.leftVerPillRect,
        kAppVersion,
        Theme::AUTH36_LEFT_CARD_BG,
        Theme::AUTH36_LEFT_CARD_BORDER,
        Theme::HC32_CORNER_CYAN,
        11.0f);

    // 6. Mid 2-Line Hero Headline + Gradient Accent Line + Description
    draw::DrawTextEllipsis(
        ui,
        L"Tối ưu hiệu năng.",
        fontHero30Bold_ ? fontHero30Bold_ : ui.fontTitle,
        m.leftHeadline1Rect,
        Theme::TEXT_ON_ACCENT,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    if (brHeroGrad_ && (fontHero30Bold_ || ui.fontTitle)) {
        IDWriteTextFormat* heroFmt = fontHero30Bold_ ? fontHero30Bold_ : ui.fontTitle;
        heroFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        heroFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        brHeroGrad_->SetStartPoint(D2D1::Point2F(m.leftHeadline2Rect.left, m.leftHeadline2Rect.top));
        brHeroGrad_->SetEndPoint(D2D1::Point2F(m.leftHeadline2Rect.left + 320.0f, m.leftHeadline2Rect.top));
        brHeroGrad_->SetOpacity((std::clamp)(ui.contentAlpha, 0.0f, 1.0f));
        constexpr std::wstring_view kHero2 = L"Chạm ngưỡng cực đại.";
        ui.rt->DrawTextW(
            kHero2.data(),
            static_cast<UINT32>(kHero2.size()),
            heroFmt,
            m.leftHeadline2Rect,
            brHeroGrad_,
            D2D1_DRAW_TEXT_OPTIONS_CLIP);
    } else {
        draw::DrawTextEllipsis(
            ui,
            L"Chạm ngưỡng cực đại.",
            fontHero30Bold_ ? fontHero30Bold_ : ui.fontTitle,
            m.leftHeadline2Rect,
            Theme::AUTH44_HERO_GRAD_START,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    draw::DrawTextClipped(
        ui,
        L"Nền tảng tối ưu Windows chuyên sâu chuẩn kỹ thuật — giảm độ trễ nhân, giải phóng tài nguyên và bảo vệ phần cứng tuyệt đối.",
        ui.fontBody,
        m.leftSubRect,
        Theme::HC32_BANNER_SUB,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
        true);

    // 7. Three Technical Feature Cards (ZERO lightning icons!)
    struct FeatureCardSpec {
        const wchar_t* title;
        const wchar_t* desc;
        int iconIdx;
    };
    static constexpr std::array<FeatureCardSpec, 3> kCards = {{
        {L"HYPERCORE 54–70 Tiến trình", L"3 hồ sơ tự động Laptop / PC LAN / PC Wi-Fi.", 0},
        {L"Bộ trợ lực tools/ tự đồng bộ", L"ADB, RAMMap64, Sync64 & Autorunsc64 chạy ngầm.", 1},
        {L"Khóa bảo vệ Wi-Fi & VSS 100%", L"Hoàn tác nguyên trạng, 0.0% CPU Idle.", 2}
    }};

    for (size_t i = 0; i < 3u; ++i) {
        const D2D1_RECT_F& cr = m.featureCardRects[i];
        draw::FillRoundRect(ui, cr, 12.0f, Theme::AUTH36_LEFT_CARD_BG);
        draw::DrawRoundRect(ui, cr, 12.0f, Theme::AUTH44_CARD_GLASS_BORDER, 1.0f);
        // Crisp 1px top inner glass specular highlight
        draw::DrawLine(
            ui,
            cr.left + 12.0f,
            cr.top + 1.0f,
            cr.right - 12.0f,
            cr.top + 1.0f,
            Theme::AUTH44_CARD_SPECULAR,
            1.0f);

        const float iconTop = std::round((cr.top + cr.bottom - 38.0f) * 0.5f);
        const D2D1_RECT_F iconBox = D2D1::RectF(cr.left + 14.0f, iconTop, cr.left + 52.0f, iconTop + 38.0f);
        draw::FillRoundRect(ui, iconBox, 10.0f, Theme::SPLASH36_CORE_BG);
        draw::DrawRoundRect(ui, iconBox, 10.0f, Theme::AUTH36_LEFT_CARD_BORDER, 1.0f);

        const D2D1_RECT_F glyphR = D2D1::RectF(
            iconBox.left + 9.0f, iconBox.top + 9.0f, iconBox.right - 9.0f, iconBox.bottom - 9.0f);
        if (kCards[i].iconIdx == 0) {
            icons::DrawTweakIcon(ui, IconType::Cpu, glyphR, Theme::HC32_CORNER_CYAN, 1.65f);
        } else if (kCards[i].iconIdx == 1) {
            icons::DrawTweakIcon(ui, IconType::Wrench, glyphR, Theme::HC32_CORNER_CYAN, 1.65f);
        } else {
            icons::DrawShieldCheckMini(ui, glyphR, Theme::HC32_CORNER_CYAN);
        }

        const float tx0 = iconBox.right + 12.0f;
        const float tx1 = cr.right - 14.0f;
        const float midY = (cr.top + cr.bottom) * 0.5f;
        draw::DrawTextEllipsis(
            ui,
            kCards[i].title,
            fontCardTitle135Semi_ ? fontCardTitle135Semi_ : ui.fontCardTitle,
            D2D1::RectF(tx0, midY - 19.0f, tx1, midY + 1.0f),
            Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        draw::DrawTextEllipsis(
            ui,
            kCards[i].desc,
            ui.fontSmall,
            D2D1::RectF(tx0, midY + 1.0f, tx1, midY + 20.0f),
            Theme::HC32_BANNER_SUB,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // 8. Bottom Tools Ready Status + Copyright
    const bool allToolsOk = (toolsReady_ >= toolsTotal_ && toolsTotal_ > 0);
    const float dotCy = (m.leftFooterRect.top + m.leftFooterRect.bottom) * 0.5f;
    draw::FillCircle(
        ui,
        m.leftFooterRect.left + 5.0f,
        dotCy,
        4.0f,
        allToolsOk ? Theme::HC36_PROC_GREEN : Theme::SPLASH36_PILL_WARN);

    const std::wstring footerTxt =
        L"Sẵn sàng " + std::to_wstring(toolsReady_) + L"/" + std::to_wstring(toolsTotal_) +
        L" công cụ hỗ trợ (tools/) • © 2026 " + std::wstring(kAppBrandName);
    draw::DrawTextEllipsis(
        ui,
        footerTxt,
        fontMicro11_ ? fontMicro11_ : ui.fontBadge,
        D2D1::RectF(m.leftFooterRect.left + 16.0f, m.leftFooterRect.top,
                    m.leftFooterRect.right, m.leftFooterRect.bottom),
        Theme::HC32_BANNER_SUB,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    ui.rt->PopAxisAlignedClip();

    // Right hairline separator
    draw::DrawLine(ui, r.right, r.top, r.right, r.bottom, Theme::AUTH36_LEFT_CARD_BORDER, 1.0f);
}

void AuthView::RenderTextInput(const UiResources& ui,
                               const D2D1_RECT_F& rect,
                               const std::wstring& label,
                               const std::wstring& value,
                               const std::wstring& placeholder,
                               InputFieldId fieldId,
                               bool masked,
                               const D2D1_RECT_F* eyeRect,
                               bool eyeVisible,
                               HitKind inputHit,
                               HitKind eyeHit,
                               const std::wstring& rightHint,
                               const D2D1_COLOR_F* rightHintColor) const {
    const float lblH = (activeTab_ == AuthTab::Login && innerModal_ == InnerModal::None) ? 18.0f : 16.0f;
    const D2D1_RECT_F lblRect = D2D1::RectF(rect.left, rect.top - lblH, rect.right, rect.top - 2.0f);
    draw::DrawTextEllipsis(
        ui,
        label,
        fontLabel115Semi_ ? fontLabel115Semi_ : ui.fontBadge,
        lblRect,
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    if (!rightHint.empty()) {
        draw::DrawTextEllipsis(
            ui,
            rightHint,
            fontMicro11_ ? fontMicro11_ : ui.fontBadge,
            lblRect,
            rightHintColor ? *rightHintColor : Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_TRAILING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    const bool focused = (focusedField_ == fieldId);
    const bool hovered = (hover_ == inputHit);
    const D2D1_COLOR_F bgCol = focused ? Theme::BG_CARD_TOP : Theme::AUTH36_INPUT_BG;
    const D2D1_COLOR_F bdCol = focused
                                   ? Theme::AUTH44_INPUT_FOCUS_BORDER
                                   : (hovered ? Theme::BORDER_ACTIVE : Theme::AUTH36_INPUT_BORDER);

    // Soft 3px outer focus ring (ZERO PushLayer!)
    if (focused) {
        const D2D1_RECT_F ringRect = D2D1::RectF(
            rect.left - 1.5f, rect.top - 1.5f, rect.right + 1.5f, rect.bottom + 1.5f);
        draw::DrawRoundRect(ui, ringRect, 11.5f, Theme::AUTH44_INPUT_FOCUS_RING, 3.0f);
    }

    draw::FillRoundRect(ui, rect, 10.0f, bgCol);
    draw::DrawRoundRect(ui, rect, 10.0f, bdCol, focused ? 1.2f : 1.0f);

    // Leading minimal Direct2D vector icon inside input field
    InputLeadingIconKind leadIcon = InputLeadingIconKind::User;
    if (fieldId == InputFieldId::RegDisplay) {
        leadIcon = InputLeadingIconKind::Badge;
    } else if (fieldId == InputFieldId::LoginPass ||
               fieldId == InputFieldId::RegPass ||
               fieldId == InputFieldId::RegConfirm ||
               fieldId == InputFieldId::ResetNewPass ||
               fieldId == InputFieldId::ResetConfirmPass) {
        leadIcon = InputLeadingIconKind::Lock;
    }
    DrawInputLeadingIcon(
        ui,
        leadIcon,
        rect.left + 19.0f,
        (rect.top + rect.bottom) * 0.5f,
        focused ? Theme::AUTH44_INPUT_ICON_FOCUS : Theme::AUTH44_INPUT_ICON,
        roundStrokeStyle_);

    const float textRight = eyeRect ? (eyeRect->left - 4.0f) : (rect.right - 12.0f);
    const D2D1_RECT_F textR = D2D1::RectF(rect.left + 36.0f, rect.top, (std::max)(rect.left + 64.0f, textRight), rect.bottom);

    if (focused && fieldSelectAll_ && !value.empty()) {
        draw::FillRoundRect(
            ui,
            D2D1::RectF(rect.left + 33.0f, rect.top + 6.0f, textRight, rect.bottom - 6.0f),
            5.0f,
            Theme::ACCENT_SOFT_BG);
    }

    IDWriteTextFormat* inputFmt = fontInput13_ ? fontInput13_ : ui.fontBody;
    const float caretPad = (rect.bottom - rect.top >= 40.0f) ? 10.0f : 8.5f;

    if (value.empty()) {
        if (focused && !fieldSelectAll_ && caretVisible_) {
            draw::DrawLine(
                ui,
                textR.left + 1.0f,
                rect.top + caretPad,
                textR.left + 1.0f,
                rect.bottom - caretPad,
                Theme::AUTH36_INPUT_FOCUS,
                1.5f);
        }
        const D2D1_RECT_F phRect = D2D1::RectF(
            focused ? (textR.left + 6.0f) : textR.left,
            textR.top,
            textR.right,
            textR.bottom);
        draw::DrawTextEllipsis(
            ui,
            placeholder,
            inputFmt,
            phRect,
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        const std::wstring shown = masked ? std::wstring(value.size(), L'•') : value;
        draw::DrawTextEllipsis(
            ui,
            shown,
            inputFmt,
            textR,
            Theme::BRAND34_TITLE_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (focused && !fieldSelectAll_ && caretVisible_) {
            const float measuredW = draw::MeasureTextWidth(ui, shown, inputFmt);
            const float caretX = (std::min)(textR.right - 2.0f, textR.left + measuredW + 1.0f);
            draw::DrawLine(
                ui,
                caretX,
                rect.top + caretPad,
                caretX,
                rect.bottom - caretPad,
                Theme::AUTH36_INPUT_FOCUS,
                1.5f);
        }
    }

    if (eyeRect) {
        const bool eyeHov = (hover_ == eyeHit);
        if (eyeHov) {
            draw::FillRoundRect(ui, *eyeRect, 7.0f, Theme::BG_SURFACE_HOVER);
        }
        DrawEyeIcon(
            ui,
            *eyeRect,
            eyeVisible,
            eyeHov ? Theme::BRAND34_TITLE_ACCENT : Theme::TEXT_SECONDARY,
            roundStrokeStyle_);
    }
}

void AuthView::RenderRightColumn(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.rightColRect;
    ui.rt->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    // 1. Soft sky-white background + dual ambient ice-blue glows + subtle outer coordinate dot grid
    FillVertGradientRect(ui, brRightBg_, r, Theme::AUTH36_RIGHT_TOP);
    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (brRightGlow1_) {
        const float gx = r.right - 100.0f;
        const float gy = r.top + 96.0f;
        constexpr float gRad = 280.0f;
        brRightGlow1_->SetCenter(D2D1::Point2F(gx, gy));
        brRightGlow1_->SetRadiusX(gRad);
        brRightGlow1_->SetRadiusY(gRad);
        brRightGlow1_->SetOpacity(op);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gx, gy), gRad, gRad), brRightGlow1_);
    }
    if (brRightGlow2_) {
        const float gx = r.left + 110.0f;
        const float gy = r.bottom - 88.0f;
        constexpr float gRad = 260.0f;
        brRightGlow2_->SetCenter(D2D1::Point2F(gx, gy));
        brRightGlow2_->SetRadiusX(gRad);
        brRightGlow2_->SetRadiusY(gRad);
        brRightGlow2_->SetOpacity(op);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gx, gy), gRad, gRad), brRightGlow2_);
    }

    const D2D1_COLOR_F rDotCol = draw::ApplyContentAlpha(ui, Theme::AUTH44_RIGHT_DOT_GRID);
    if (rDotCol.a > 0.0005f) {
        ui.brush->SetColor(rDotCol);
        for (float y = r.top + 24.0f; y < r.bottom - 12.0f; y += 26.0f) {
            for (float x = r.left + 24.0f; x < r.right - 12.0f; x += 26.0f) {
                if (x >= m.formCardRect.left - 4.0f && x <= m.formCardRect.right + 4.0f &&
                    y >= m.formCardRect.top - 4.0f && y <= m.formCardRect.bottom + 4.0f) {
                    continue;
                }
                ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 0.75f, 0.75f), ui.brush);
            }
        }
    }

    // 2. Crisp white centered card (r = 16px, 2-layer subtle shadow, ZERO PushLayer!)
    DrawSoftCardShadow(ui, m.formCardRect, 16.0f);
    draw::FillRoundRect(ui, m.formCardRect, 16.0f, Theme::BG_CARD_TOP);
    draw::DrawRoundRect(ui, m.formCardRect, 16.0f, Theme::BORDER_DEFAULT, 1.0f);

    const bool isLogin = (activeTab_ == AuthTab::Login);

    // 2b. Welcome Title + 1-Line Subtitle
    draw::DrawTextEllipsis(
        ui,
        isLogin ? L"Chào mừng trở lại" : L"Tạo tài khoản Sora",
        fontWelcome18Bold_ ? fontWelcome18Bold_ : ui.fontHeading,
        m.welcomeTitleRect,
        Theme::BRAND34_TITLE_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextEllipsis(
        ui,
        isLogin
            ? L"Đăng nhập để đồng bộ cấu hình Sora Utility"
            : L"Lưu trữ an toàn cục bộ bằng mã hóa SHA-256",
        ui.fontSmall,
        m.welcomeSubRect,
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // 3. Segmented Control ("Đăng nhập" | "Tạo tài khoản")
    draw::FillRoundRect(ui, m.segWrapRect, 10.0f, Theme::AUTH36_SEG_BG);
    draw::DrawRoundRect(ui, m.segWrapRect, 10.0f, Theme::DIVIDER_SOFT, 1.0f);

    const D2D1_RECT_F& activeSegR = isLogin ? m.tabLoginRect : m.tabRegisterRect;
    draw::FillRoundRect(ui, activeSegR, 8.0f, Theme::SPLASH36_CORE_BG);

    draw::DrawTextClipped(
        ui,
        L"Đăng nhập",
        fontBtn13Semi_ ? fontBtn13Semi_ : ui.fontBody,
        m.tabLoginRect,
        isLogin ? Theme::TEXT_ON_ACCENT : (hover_ == HitKind::TabLogin ? Theme::BRAND34_TITLE_PRIMARY : Theme::TEXT_SECONDARY),
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextClipped(
        ui,
        L"Tạo tài khoản",
        fontBtn13Semi_ ? fontBtn13Semi_ : ui.fontBody,
        m.tabRegisterRect,
        !isLogin ? Theme::TEXT_ON_ACCENT : (hover_ == HitKind::TabRegister ? Theme::BRAND34_TITLE_PRIMARY : Theme::TEXT_SECONDARY),
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // 4. Two Side-by-Side OAuth Buttons (Discord | Google, optically centered icon + label)
    {
        const bool dHov = (hover_ == HitKind::BtnDiscord);
        const D2D1_COLOR_F dBg = dHov ? Theme::AUTH36_DISCORD_HOVER : Theme::AUTH36_DISCORD_BG;
        draw::FillRoundRect(ui, m.btnDiscordRect, 10.0f, dBg);

        IDWriteTextFormat* btnFmt = fontBtn13Semi_ ? fontBtn13Semi_ : ui.fontBody;
        constexpr std::wstring_view kDiscordLbl = L"Discord";
        const float txtW = draw::MeasureTextWidth(ui, kDiscordLbl, btnFmt);
        const float groupW = 16.0f + 8.0f + txtW;
        const float btnCx = (m.btnDiscordRect.left + m.btnDiscordRect.right) * 0.5f;
        const float dCy = (m.btnDiscordRect.top + m.btnDiscordRect.bottom) * 0.5f;
        const float startX = (std::max)(m.btnDiscordRect.left + 14.0f, std::round(btnCx - groupW * 0.5f));

        DrawDiscordClydeIcon(ui, discordClydeGeo_, startX + 8.0f, dCy, Theme::TEXT_ON_ACCENT, dBg);
        draw::DrawTextEllipsis(
            ui,
            kDiscordLbl,
            btnFmt,
            D2D1::RectF(startX + 24.0f, m.btnDiscordRect.top, m.btnDiscordRect.right - 10.0f, m.btnDiscordRect.bottom),
            Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    {
        const bool gHov = (hover_ == HitKind::BtnGoogle);
        draw::FillRoundRect(ui, m.btnGoogleRect, 10.0f, gHov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, m.btnGoogleRect, 10.0f, gHov ? Theme::BORDER_ACTIVE : Theme::AUTH36_INPUT_BORDER, 1.0f);

        IDWriteTextFormat* btnFmt = fontBtn13Semi_ ? fontBtn13Semi_ : ui.fontBody;
        constexpr std::wstring_view kGoogleLbl = L"Google";
        const float txtW = draw::MeasureTextWidth(ui, kGoogleLbl, btnFmt);
        const float groupW = 16.0f + 8.0f + txtW;
        const float btnCx = (m.btnGoogleRect.left + m.btnGoogleRect.right) * 0.5f;
        const float gCy = (m.btnGoogleRect.top + m.btnGoogleRect.bottom) * 0.5f;
        const float startX = (std::max)(m.btnGoogleRect.left + 14.0f, std::round(btnCx - groupW * 0.5f));

        DrawGoogleGIcon(ui, startX + 8.0f, gCy, roundStrokeStyle_);
        draw::DrawTextEllipsis(
            ui,
            kGoogleLbl,
            btnFmt,
            D2D1::RectF(startX + 24.0f, m.btnGoogleRect.top, m.btnGoogleRect.right - 10.0f, m.btnGoogleRect.bottom),
            Theme::BRAND34_TITLE_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // 5. Divider ("─────── hoặc bằng tài khoản VOLT ───────")
    {
        const float dy = (m.dividerRect.top + m.dividerRect.bottom) * 0.5f;
        const float cx = (m.dividerRect.left + m.dividerRect.right) * 0.5f;
        draw::DrawLine(ui, m.dividerRect.left, dy, cx - 86.0f, dy, Theme::DIVIDER_SOFT, 1.0f);
        draw::DrawLine(ui, cx + 86.0f, dy, m.dividerRect.right, dy, Theme::DIVIDER_SOFT, 1.0f);
        draw::DrawTextClipped(
            ui,
            L"hoặc bằng tài khoản Sora",
            fontMicro11_ ? fontMicro11_ : ui.fontBadge,
            m.dividerRect,
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // 6. Mode-Specific Form Body
    if (isLogin) {
        RenderTextInput(
            ui,
            m.loginUserRect,
            L"Tên đăng nhập hoặc Email",
            loginUser_,
            L"Nhập tên đăng nhập hoặc email...",
            InputFieldId::LoginUser,
            false,
            nullptr,
            false,
            HitKind::InputLoginUser,
            HitKind::None);

        RenderTextInput(
            ui,
            m.loginPassRect,
            L"Mật khẩu",
            loginPass_,
            L"Nhập mật khẩu...",
            InputFieldId::LoginPass,
            !showLoginPass_,
            &m.loginEyeRect,
            showLoginPass_,
            HitKind::InputLoginPass,
            HitKind::BtnLoginEye);

        // Remember Me checkbox + Forgot Password link
        const bool remHov = (hover_ == HitKind::CheckRemember);
        draw::FillRoundRect(
            ui,
            m.rememberCheckRect,
            4.0f,
            rememberMe_ ? Theme::AUTH36_INPUT_FOCUS : Theme::AUTH36_INPUT_BG);
        draw::DrawRoundRect(
            ui,
            m.rememberCheckRect,
            4.0f,
            rememberMe_ ? Theme::AUTH36_INPUT_FOCUS : (remHov ? Theme::AUTH36_INPUT_FOCUS : Theme::AUTH36_INPUT_BORDER),
            1.2f);
        if (rememberMe_) {
            DrawCheckMarkMini(ui, m.rememberCheckRect, Theme::TEXT_ON_ACCENT, roundStrokeStyle_);
        }

        const float remAvailW = m.rememberRowHitRect.right - (m.rememberCheckRect.right + 8.0f);
        const wchar_t* remLabel = (remAvailW >= 220.0f)
                                      ? L"Ghi nhớ đăng nhập (Tự vào lần sau)"
                                      : L"Ghi nhớ đăng nhập";
        draw::DrawTextEllipsis(
            ui,
            remLabel,
            ui.fontSmall,
            D2D1::RectF(m.rememberCheckRect.right + 8.0f, m.rememberRowHitRect.top,
                        m.rememberRowHitRect.right, m.rememberRowHitRect.bottom),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const bool fgHov = (hover_ == HitKind::LinkForgotPass);
        IDWriteTextFormat* fgFmt = fontLabel115Semi_ ? fontLabel115Semi_ : ui.fontSmall;
        draw::DrawTextClipped(
            ui,
            L"Quên mật khẩu?",
            fgFmt,
            m.forgotLinkRect,
            fgHov ? Theme::ACCENT_TEXT : Theme::BRAND34_TITLE_ACCENT,
            DWRITE_TEXT_ALIGNMENT_TRAILING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (fgHov) {
            const float fgW = (std::min)(m.forgotLinkRect.right - m.forgotLinkRect.left,
                                         draw::MeasureTextWidth(ui, L"Quên mật khẩu?", fgFmt));
            draw::DrawLine(
                ui,
                m.forgotLinkRect.right - fgW, m.forgotLinkRect.bottom - 3.0f,
                m.forgotLinkRect.right, m.forgotLinkRect.bottom - 3.0f,
                Theme::ACCENT_TEXT, 1.0f);
        }
    } else {
        RenderTextInput(
            ui,
            m.regDisplayRect,
            L"Tên hiển thị",
            regDisplay_,
            L"Ví dụ: Anh Bo Gaming",
            InputFieldId::RegDisplay,
            false,
            nullptr,
            false,
            HitKind::InputRegDisplay,
            HitKind::None);

        RenderTextInput(
            ui,
            m.regUserRect,
            L"Tên đăng nhập / Email",
            regUser_,
            L"username hoặc email@domain.com",
            InputFieldId::RegUser,
            false,
            nullptr,
            false,
            HitKind::InputRegUser,
            HitKind::None);

        RenderTextInput(
            ui,
            m.regPassRect,
            L"Mật khẩu (tối thiểu 6 ký tự)",
            regPass_,
            L"Tạo mật khẩu bảo mật...",
            InputFieldId::RegPass,
            !showRegPass_,
            &m.regEyeRect,
            showRegPass_,
            HitKind::InputRegPass,
            HitKind::BtnRegEye);

        // 3-Bar Password Strength Meter
        {
            const int strength = AuthManager::ComputePasswordStrength(regPass_);
            const float barsAreaW = (m.strengthRowRect.right - m.strengthRowRect.left) - 96.0f;
            const float barW = std::floor((barsAreaW - 12.0f) / 3.0f);
            const float barTop = m.strengthRowRect.top + 7.0f;
            const D2D1_COLOR_F activeCol =
                (strength >= 3) ? Theme::AUTH36_STRENGTH_STRONG
                                : (strength == 2 ? Theme::AUTH36_STRENGTH_MED : Theme::AUTH36_STRENGTH_WEAK);

            for (int i = 0; i < 3; ++i) {
                const float bx = m.strengthRowRect.left + static_cast<float>(i) * (barW + 6.0f);
                const D2D1_RECT_F br = D2D1::RectF(bx, barTop, bx + barW, barTop + 4.5f);
                draw::FillRoundRect(ui, br, 2.25f, (i < strength) ? activeCol : Theme::DIVIDER_SOFT);
            }

            const wchar_t* sLbl = L"Chưa nhập";
            D2D1_COLOR_F sCol = Theme::TEXT_MUTED;
            if (strength == 1) {
                sLbl = L"Mật khẩu yếu";
                sCol = Theme::AUTH36_STRENGTH_WEAK;
            } else if (strength == 2) {
                sLbl = L"Trung bình";
                sCol = Theme::AUTH36_STRENGTH_MED;
            } else if (strength >= 3) {
                sLbl = L"Rất mạnh";
                sCol = Theme::AUTH36_STRENGTH_STRONG;
            }
            draw::DrawTextEllipsis(
                ui,
                sLbl,
                fontMicro11_ ? fontMicro11_ : ui.fontBadge,
                D2D1::RectF(m.strengthRowRect.right - 92.0f, m.strengthRowRect.top,
                            m.strengthRowRect.right, m.strengthRowRect.bottom),
                sCol,
                DWRITE_TEXT_ALIGNMENT_TRAILING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        // Confirm Password with live match hint
        std::wstring matchHint;
        D2D1_COLOR_F matchCol = Theme::TEXT_MUTED;
        if (!regConfirm_.empty()) {
            const bool matched = (regConfirm_ == regPass_);
            matchHint = matched ? L"Khớp mật khẩu" : L"Chưa khớp";
            matchCol = matched ? Theme::AUTH36_STRENGTH_STRONG : Theme::AUTH36_STRENGTH_WEAK;
        }
        RenderTextInput(
            ui,
            m.regConfirmRect,
            L"Xác nhận mật khẩu",
            regConfirm_,
            L"Nhập lại mật khẩu...",
            InputFieldId::RegConfirm,
            !showRegPass_,
            nullptr,
            false,
            HitKind::InputRegConfirm,
            HitKind::None,
            matchHint,
            &matchCol);

        // Mandatory Legal Checkbox + clickable "Điều khoản sử dụng" & "Chính sách bảo mật"
        const bool chkHov = (hover_ == HitKind::CheckRegLegal);
        draw::FillRoundRect(
            ui,
            m.regLegalCheckRect,
            4.0f,
            regLegalAccepted_ ? Theme::AUTH36_INPUT_FOCUS : Theme::AUTH36_INPUT_BG);
        draw::DrawRoundRect(
            ui,
            m.regLegalCheckRect,
            4.0f,
            regLegalAccepted_ ? Theme::AUTH36_INPUT_FOCUS
                              : (chkHov ? Theme::AUTH36_INPUT_FOCUS : Theme::AUTH36_INPUT_BORDER),
            1.2f);
        if (regLegalAccepted_) {
            DrawCheckMarkMini(ui, m.regLegalCheckRect, Theme::TEXT_ON_ACCENT, roundStrokeStyle_);
        }

        draw::DrawTextClipped(
            ui,
            L"Tôi đồng ý với",
            ui.fontSmall,
            D2D1::RectF(m.regLegalCheckRect.right + 8.0f, m.regLegalTermsRect.top,
                        m.regLegalTermsRect.left, m.regLegalTermsRect.bottom),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const bool tHov = (hover_ == HitKind::LinkRegTerms);
        IDWriteTextFormat* linkFmt = fontLabel115Semi_ ? fontLabel115Semi_ : ui.fontSmall;
        draw::DrawTextClipped(
            ui,
            L"Điều khoản sử dụng",
            linkFmt,
            m.regLegalTermsRect,
            tHov ? Theme::ACCENT_TEXT : Theme::BRAND34_TITLE_ACCENT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (tHov) {
            const float tw = (std::min)(m.regLegalTermsRect.right - m.regLegalTermsRect.left,
                                        draw::MeasureTextWidth(ui, L"Điều khoản sử dụng", linkFmt));
            draw::DrawLine(ui, m.regLegalTermsRect.left, m.regLegalTermsRect.bottom - 2.0f,
                           m.regLegalTermsRect.left + tw, m.regLegalTermsRect.bottom - 2.0f,
                           Theme::ACCENT_TEXT, 1.0f);
        }

        draw::DrawTextClipped(
            ui,
            L"và",
            ui.fontSmall,
            D2D1::RectF(m.regLegalTermsRect.right + 2.0f, m.regLegalTermsRect.top,
                        m.regLegalTermsRect.right + 28.0f, m.regLegalTermsRect.bottom),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const bool pHov = (hover_ == HitKind::LinkRegPrivacy);
        draw::DrawTextClipped(
            ui,
            L"Chính sách bảo mật",
            linkFmt,
            m.regLegalPrivacyRect,
            pHov ? Theme::ACCENT_TEXT : Theme::BRAND34_TITLE_ACCENT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (pHov) {
            const float pw = (std::min)(m.regLegalPrivacyRect.right - m.regLegalPrivacyRect.left,
                                        draw::MeasureTextWidth(ui, L"Chính sách bảo mật", linkFmt));
            draw::DrawLine(ui, m.regLegalPrivacyRect.left, m.regLegalPrivacyRect.bottom - 2.0f,
                           m.regLegalPrivacyRect.left + pw, m.regLegalPrivacyRect.bottom - 2.0f,
                           Theme::ACCENT_TEXT, 1.0f);
        }
    }

    // 7. Inline Error Text (if present)
    if (!errorText_.empty()) {
        draw::DrawTextEllipsis(
            ui,
            errorText_,
            fontLabel115Semi_ ? fontLabel115Semi_ : ui.fontSmall,
            m.errorRect,
            Theme::AUTH36_STRENGTH_WEAK,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // 8. Gradient Primary Submit Button (+ Side-by-Side "Hủy" Button When Waiting For OAuth!)
    {
        const bool pHov = !busy_ && (hover_ == HitKind::BtnPrimarySubmit);
        FillHorizGradientRoundRect(
            ui,
            pHov ? brPrimaryBtnHover_ : brPrimaryBtn_,
            m.primaryBtnRect,
            10.0f,
            Theme::AUTH36_BTN_GRAD_START);

        const std::wstring btnText =
            busy_
                ? (busyLabel_.empty() ? L"Đang xử lý..." : busyLabel_)
                : (isLogin ? L"Đăng nhập" : L"Tạo tài khoản Sora");

        D2D1_RECT_F textRect = m.primaryBtnRect;
        DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_CENTER;
        if (busy_) {
            const float spX = m.primaryBtnRect.left + 22.0f;
            const float spY = (m.primaryBtnRect.top + m.primaryBtnRect.bottom) * 0.5f;
            const float startDeg = spinnerAngleRad_ * (180.0f / kPi);
            DrawArcPolyline(ui, spX, spY, 7.0f, startDeg, startDeg + 230.0f, 2.0f,
                            Theme::TEXT_ON_ACCENT, roundStrokeStyle_);
            textRect = D2D1::RectF(
                m.primaryBtnRect.left + 38.0f,
                m.primaryBtnRect.top,
                m.primaryBtnRect.right - 10.0f,
                m.primaryBtnRect.bottom);
            align = DWRITE_TEXT_ALIGNMENT_LEADING;
        }

        draw::DrawTextEllipsis(
            ui,
            btnText,
            fontBtn13Semi_ ? fontBtn13Semi_ : ui.fontBody,
            textRect,
            Theme::TEXT_ON_ACCENT,
            align,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        if (busy_ && oauthWaiting_) {
            const bool cHov = (hover_ == HitKind::BtnCancelOAuth);
            draw::FillRoundRect(
                ui,
                m.btnCancelOAuthRect,
                10.0f,
                cHov ? Theme::AUTH44_CANCEL_HOVER_BG : Theme::AUTH44_CANCEL_BG);
            draw::DrawRoundRect(
                ui,
                m.btnCancelOAuthRect,
                10.0f,
                cHov ? Theme::AUTH44_CANCEL_HOVER_BORDER : Theme::AUTH44_CANCEL_BORDER,
                1.0f);
            draw::DrawTextClipped(
                ui,
                L"Hủy",
                fontBtn13Semi_ ? fontBtn13Semi_ : ui.fontBody,
                m.btnCancelOAuthRect,
                cHov ? Theme::AUTH44_CANCEL_HOVER_TEXT : Theme::AUTH44_CANCEL_TEXT,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }

    // 9. Footer: Guest Mode Link + Bottom Legal Links
    {
        const bool gHov = (hover_ == HitKind::LinkGuest);
        draw::DrawTextEllipsis(
            ui,
            L"Tiếp tục với chế độ Khách (Không cần đăng nhập)",
            fontLabel115Semi_ ? fontLabel115Semi_ : ui.fontSmall,
            m.guestLinkRect,
            gHov ? Theme::BRAND34_TITLE_ACCENT : Theme::AUTH36_LINK_MUTED,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    {
        const bool ftHov = (hover_ == HitKind::LinkFooterTerms);
        const bool fpHov = (hover_ == HitKind::LinkFooterPrivacy);
        draw::DrawTextClipped(
            ui,
            L"Điều khoản sử dụng",
            fontMicro11_ ? fontMicro11_ : ui.fontBadge,
            m.footerTermsRect,
            ftHov ? Theme::BRAND34_TITLE_ACCENT : Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_TRAILING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        draw::DrawTextClipped(
            ui,
            L"•",
            fontMicro11_ ? fontMicro11_ : ui.fontBadge,
            D2D1::RectF(m.footerTermsRect.right, m.footerTermsRect.top,
                        m.footerPrivacyRect.left, m.footerTermsRect.bottom),
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        draw::DrawTextClipped(
            ui,
            L"Chính sách bảo mật",
            fontMicro11_ ? fontMicro11_ : ui.fontBadge,
            m.footerPrivacyRect,
            fpHov ? Theme::BRAND34_TITLE_ACCENT : Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    ui.rt->PopAxisAlignedClip();
}

void AuthView::RenderInnerModal(const UiResources& ui, const LayoutMetrics& m) const {
    // Translucent backdrop (ZERO PushLayer!)
    draw::FillRoundRect(ui, m.fullRect, 0.0f, Theme::LEGAL36_BACKDROP);

    // Modal card surface
    DrawSoftCardShadow(ui, m.modalCardRect, 16.0f);
    draw::FillRoundRect(ui, m.modalCardRect, 16.0f, Theme::BG_CARD_TOP);
    draw::DrawRoundRect(ui, m.modalCardRect, 16.0f, Theme::BORDER_ACTIVE, 1.2f);

    const D2D1_RECT_F hIcon = D2D1::RectF(
        m.modalCardRect.left + 20.0f, m.modalCardRect.top + 14.0f,
        m.modalCardRect.left + 48.0f, m.modalCardRect.top + 42.0f);
    draw::DrawIconBox(ui, hIcon, 9.0f);
    const D2D1_RECT_F hGlyph = D2D1::RectF(
        hIcon.left + 5.0f, hIcon.top + 5.0f, hIcon.right - 5.0f, hIcon.bottom - 5.0f);

    std::wstring title;
    if (innerModal_ == InnerModal::OAuthUnconfigured) {
        icons::DrawWarnTriangleMini(ui, hGlyph, Theme::SPLASH36_PILL_WARN);
        title = L"Chưa cấu hình OAuth Server";
    } else {
        icons::DrawLockMini(ui, hGlyph, Theme::BRAND34_TITLE_ACCENT);
        title = L"Đặt lại mật khẩu cục bộ";
    }

    draw::DrawTextEllipsis(
        ui,
        title,
        fontCardTitle135Semi_ ? fontCardTitle135Semi_ : ui.fontHeading,
        D2D1::RectF(hIcon.right + 10.0f, m.modalCardRect.top + 14.0f,
                    m.modalCloseRect.left - 8.0f, m.modalCardRect.top + 42.0f),
        Theme::BRAND34_TITLE_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    const bool closeHov = (hover_ == HitKind::ModalClose);
    if (closeHov) {
        draw::FillRoundRect(ui, m.modalCloseRect, 8.0f, Theme::BG_SURFACE_HOVER);
    }
    DrawCloseXMini(ui, m.modalCloseRect, closeHov ? Theme::BRAND34_TITLE_PRIMARY : Theme::TEXT_SECONDARY, roundStrokeStyle_);

    draw::DrawLine(ui, m.modalCardRect.left + 16.0f, m.modalCardRect.top + 52.0f,
                   m.modalCardRect.right - 16.0f, m.modalCardRect.top + 52.0f, Theme::DIVIDER_SOFT, 1.0f);

    if (innerModal_ == InnerModal::OAuthUnconfigured) {
        const std::wstring provName = AuthManager::ProviderDisplayName(unconfiguredProvider_);
        const std::wstring keyHint =
            (unconfiguredProvider_ == AuthProvider::Discord)
                ? L"discordClientId / discordClientSecret"
                : L"googleClientId / googleClientSecret";
        const std::wstring body =
            L"Chưa cấu hình " + keyHint + L" cho " + provName +
            L" trong config/auth_config.json.\n\n"
            L"Mở file cấu hình để dán Client ID & Secret (Redirect URI: http://127.0.0.1:48912/callback) hoặc đăng nhập trực tiếp bằng tài khoản Sora.";
        draw::DrawTextClipped(
            ui,
            body,
            ui.fontBody,
            D2D1::RectF(m.modalCardRect.left + 22.0f, m.modalCardRect.top + 66.0f,
                        m.modalCardRect.right - 22.0f, m.modalPriBtnRect.top - 14.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
            true);

        draw::DrawSecondaryButton(
            ui,
            m.modalSecBtnRect,
            L"Mở file cấu hình",
            hover_ == HitKind::ModalBtnSecondary,
            pressed_ == HitKind::ModalBtnSecondary,
            9.0f);

        const bool priHov = (hover_ == HitKind::ModalBtnPrimary);
        FillHorizGradientRoundRect(
            ui,
            priHov ? brPrimaryBtnHover_ : brPrimaryBtn_,
            m.modalPriBtnRect,
            9.0f,
            Theme::AUTH36_BTN_GRAD_START);
        draw::DrawTextEllipsis(
            ui,
            L"Đăng nhập bằng tài khoản Sora",
            fontBtn13Semi_ ? fontBtn13Semi_ : ui.fontBody,
            m.modalPriBtnRect,
            Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else if (innerModal_ == InnerModal::ForgotPassword) {
        RenderTextInput(
            ui,
            m.resetUserRect,
            L"Tên đăng nhập / Email đã đăng ký",
            resetUser_,
            L"Nhập tên đăng nhập cục bộ...",
            InputFieldId::ResetUser,
            false,
            nullptr,
            false,
            HitKind::InputResetUser,
            HitKind::None);

        RenderTextInput(
            ui,
            m.resetNewPassRect,
            L"Mật khẩu mới (tối thiểu 6 ký tự)",
            resetNewPass_,
            L"Nhập mật khẩu mới...",
            InputFieldId::ResetNewPass,
            !showResetPass_,
            &m.resetEyeRect,
            showResetPass_,
            HitKind::InputResetNewPass,
            HitKind::BtnResetEye);

        RenderTextInput(
            ui,
            m.resetConfirmRect,
            L"Xác nhận mật khẩu mới",
            resetConfirm_,
            L"Nhập lại mật khẩu mới...",
            InputFieldId::ResetConfirmPass,
            !showResetPass_,
            nullptr,
            false,
            HitKind::InputResetConfirm,
            HitKind::None);

        if (!resetError_.empty()) {
            draw::DrawTextEllipsis(
                ui,
                resetError_,
                fontLabel115Semi_ ? fontLabel115Semi_ : ui.fontSmall,
                m.resetErrorRect,
                Theme::AUTH36_STRENGTH_WEAK,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        draw::DrawSecondaryButton(
            ui,
            m.modalSecBtnRect,
            L"Hủy",
            hover_ == HitKind::ModalBtnSecondary,
            pressed_ == HitKind::ModalBtnSecondary,
            9.0f);

        const bool priHov = (hover_ == HitKind::ModalBtnPrimary);
        FillHorizGradientRoundRect(
            ui,
            priHov ? brPrimaryBtnHover_ : brPrimaryBtn_,
            m.modalPriBtnRect,
            9.0f,
            Theme::AUTH36_BTN_GRAD_START);
        draw::DrawTextEllipsis(
            ui,
            L"Đặt lại mật khẩu",
            fontBtn13Semi_ ? fontBtn13Semi_ : ui.fontBody,
            m.modalPriBtnRect,
            Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

} // namespace volt
