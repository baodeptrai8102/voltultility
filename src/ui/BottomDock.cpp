#include "ui/BottomDock.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "ui/Theme.h"

namespace volt {

namespace {

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

constexpr float Clamp01(float v) noexcept {
    return (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v);
}

constexpr std::array<const wchar_t*, BottomDock::kTabCount> kDockLabels = {
    L"Trang chủ",
    L"Overdrive",
    L"Tối ưu hóa",
    L"Màn hình",
    L"Giả lập",
    L"Phân vùng",
    L"Sửa lỗi",
    L"Cài đặt",
    L"Tải nhanh"
};

ID2D1PathGeometry* BuildNormalizedIconGeometry(ID2D1Factory* factory, int tabIndex) noexcept {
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

    auto pt = [](float x, float y) noexcept -> D2D1_POINT_2F {
        return D2D1::Point2F(x, y);
    };

    switch (tabIndex) {
        case 0: {
            // Home (Trang chủ)
            sink->BeginFigure(pt(-8.0f, -0.5f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(0.0f, -7.8f));
            sink->AddLine(pt(8.0f, -0.5f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);

            sink->BeginFigure(pt(-5.8f, -2.2f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(-5.8f, 7.2f));
            sink->AddLine(pt(5.8f, 7.2f));
            sink->AddLine(pt(5.8f, -2.2f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);

            sink->BeginFigure(pt(-2.1f, 7.2f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(-2.1f, 2.2f));
            sink->AddLine(pt(2.1f, 2.2f));
            sink->AddLine(pt(2.1f, 7.2f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }

        case 1: {
            // Hexagonal Overdrive Core (Overdrive) — balanced regular hexagon + 3 radial turbine blades (90°, 210°, 330° math / -90°, +30°, +150° screen)
            constexpr float kPi   = 3.1415926535f;
            constexpr float kHexR = 8.2f;
            for (int k = 0; k < 6; ++k) {
                const float ang = -kPi * 0.5f + static_cast<float>(k) * (kPi / 3.0f);
                const D2D1_POINT_2F v = pt(std::cos(ang) * kHexR, std::sin(ang) * kHexR);
                if (k == 0) {
                    sink->BeginFigure(v, D2D1_FIGURE_BEGIN_HOLLOW);
                } else {
                    sink->AddLine(v);
                }
            }
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);

            // 3 gently swept radial turbine blades radiating from core hub toward alternating vertices
            for (int b = 0; b < 3; ++b) {
                const float ang = -kPi * 0.5f + static_cast<float>(b) * (2.0f * kPi / 3.0f);
                const D2D1_POINT_2F pStart = pt(std::cos(ang) * 1.4f, std::sin(ang) * 1.4f);
                const D2D1_POINT_2F pCp1   = pt(std::cos(ang + 0.34f) * 2.9f, std::sin(ang + 0.34f) * 2.9f);
                const D2D1_POINT_2F pCp2   = pt(std::cos(ang + 0.24f) * 4.4f, std::sin(ang + 0.24f) * 4.4f);
                const D2D1_POINT_2F pEnd   = pt(std::cos(ang + 0.04f) * 5.35f, std::sin(ang + 0.04f) * 5.35f);
                sink->BeginFigure(pStart, D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddBezier(D2D1::BezierSegment(pCp1, pCp2, pEnd));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
            }
            break;
        }

        case 2: {
            // Speedometer / Gauge (Tối ưu hóa) — 240-deg dial arc + subtle ticks + needle
            sink->BeginFigure(pt(-6.41f, 5.10f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(
                pt(6.41f, 5.10f),
                D2D1::SizeF(7.4f, 7.4f),
                0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE,
                D2D1_ARC_SIZE_LARGE
            ));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);

            // Dial ticks (top & sides)
            sink->BeginFigure(pt(0.0f, -5.8f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(0.0f, -4.1f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);

            sink->BeginFigure(pt(-6.0f, 0.3f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(-4.5f, 0.7f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);

            sink->BeginFigure(pt(6.0f, 0.3f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(4.5f, 0.7f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);

            // Needle pointing up-right from center pivot (0.0, 2.0)
            sink->BeginFigure(pt(0.0f, 2.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(4.3f, -2.5f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }

        case 3: {
            // Sleek Computer Monitor (Màn hình) — rounded widescreen bezel + centered neck & flat base
            constexpr float kR = 2.0f;
            sink->BeginFigure(pt(-6.0f, -6.8f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(6.0f, -6.8f));
            sink->AddArc(D2D1::ArcSegment(
                pt(8.0f, -4.8f), D2D1::SizeF(kR, kR), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->AddLine(pt(8.0f, 1.0f));
            sink->AddArc(D2D1::ArcSegment(
                pt(6.0f, 3.0f), D2D1::SizeF(kR, kR), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->AddLine(pt(-6.0f, 3.0f));
            sink->AddArc(D2D1::ArcSegment(
                pt(-8.0f, 1.0f), D2D1::SizeF(kR, kR), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->AddLine(pt(-8.0f, -4.8f));
            sink->AddArc(D2D1::ArcSegment(
                pt(-6.0f, -6.8f), D2D1::SizeF(kR, kR), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);

            // Stand neck
            sink->BeginFigure(pt(0.0f, 3.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(0.0f, 6.8f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);

            // Flat stand base
            sink->BeginFigure(pt(-4.4f, 6.8f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(4.4f, 6.8f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }

        case 4: {
            // Gamepad (Giả lập)
            sink->BeginFigure(pt(-5.0f, -4.6f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(5.0f, -4.6f));
            sink->AddBezier(D2D1::BezierSegment(pt(7.8f, -4.6f), pt(9.0f, -1.0f), pt(8.4f, 3.6f)));
            sink->AddBezier(D2D1::BezierSegment(pt(8.0f, 6.2f), pt(5.8f, 6.4f), pt(4.4f, 4.4f)));
            sink->AddLine(pt(2.8f, 2.6f));
            sink->AddLine(pt(-2.8f, 2.6f));
            sink->AddLine(pt(-4.4f, 4.4f));
            sink->AddBezier(D2D1::BezierSegment(pt(-5.8f, 6.4f), pt(-8.0f, 6.2f), pt(-8.4f, 3.6f)));
            sink->AddBezier(D2D1::BezierSegment(pt(-9.0f, -1.0f), pt(-7.8f, -4.6f), pt(-5.0f, -4.6f)));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);

            // D-pad cross on left
            sink->BeginFigure(pt(-5.8f, -0.8f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(-2.2f, -0.8f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);

            sink->BeginFigure(pt(-4.0f, -2.6f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(-4.0f, 1.0f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }

        case 5: {
            // Sleek SSD / HDD Disk Drive (Phân vùng) — rounded chassis + horizontal partition divider + bay slot
            constexpr float kR = 2.4f;
            sink->BeginFigure(pt(-5.2f, -6.6f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(5.2f, -6.6f));
            sink->AddArc(D2D1::ArcSegment(
                pt(7.6f, -4.2f), D2D1::SizeF(kR, kR), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->AddLine(pt(7.6f, 4.2f));
            sink->AddArc(D2D1::ArcSegment(
                pt(5.2f, 6.6f), D2D1::SizeF(kR, kR), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->AddLine(pt(-5.2f, 6.6f));
            sink->AddArc(D2D1::ArcSegment(
                pt(-7.6f, 4.2f), D2D1::SizeF(kR, kR), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->AddLine(pt(-7.6f, -4.2f));
            sink->AddArc(D2D1::ArcSegment(
                pt(-5.2f, -6.6f), D2D1::SizeF(kR, kR), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);

            // Horizontal partition / faceplate divider line
            sink->BeginFigure(pt(-7.6f, 0.5f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(7.6f, 0.5f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);

            // Subtle drive activity bay slot on bottom-left (paired with status LED dot on bottom-right)
            sink->BeginFigure(pt(-4.4f, 3.55f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(-1.6f, 3.55f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }

        case 6: {
            // Shield-Check (Sửa lỗi) — crisp heraldic shield + centered checkmark
            sink->BeginFigure(pt(0.0f, -7.8f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(6.4f, -5.3f));
            sink->AddLine(pt(6.4f, -0.4f));
            sink->AddBezier(D2D1::BezierSegment(pt(6.4f, 3.8f), pt(3.5f, 6.6f), pt(0.0f, 8.0f)));
            sink->AddBezier(D2D1::BezierSegment(pt(-3.5f, 6.6f), pt(-6.4f, 3.8f), pt(-6.4f, -0.4f)));
            sink->AddLine(pt(-6.4f, -5.3f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);

            // Centered checkmark inside shield
            sink->BeginFigure(pt(-2.8f, 0.3f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(-0.7f, 2.5f));
            sink->AddLine(pt(3.3f, -2.0f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }

        case 7: {
            // Gear (Cài đặt) — 8 radial teeth (concentric circles drawn directly with brush)
            constexpr float kPi    = 3.1415926535f;
            constexpr float kMidR  = 5.4f;
            constexpr float kOutR  = 7.9f;
            for (int k = 0; k < 8; ++k) {
                const float ang = static_cast<float>(k) * (kPi * 0.25f);
                const float cs  = std::cos(ang);
                const float sn  = std::sin(ang);
                sink->BeginFigure(pt(cs * kMidR, sn * kMidR), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(pt(cs * kOutR, sn * kOutR));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
            }
            break;
        }

        case 8:
        default: {
            // Download-into-tray (Tải nhanh) — downward arrow + rounded U-tray
            sink->BeginFigure(pt(0.0f, -7.2f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(0.0f, 2.2f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);

            sink->BeginFigure(pt(-3.9f, -1.2f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(0.0f, 2.7f));
            sink->AddLine(pt(3.9f, -1.2f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);

            sink->BeginFigure(pt(-7.0f, 2.8f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(pt(-7.0f, 5.2f));
            sink->AddArc(D2D1::ArcSegment(pt(-4.8f, 7.2f), D2D1::SizeF(2.2f, 2.0f), 0.0f, D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->AddLine(pt(4.8f, 7.2f));
            sink->AddArc(D2D1::ArcSegment(pt(7.0f, 5.2f), D2D1::SizeF(2.2f, 2.0f), 0.0f, D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->AddLine(pt(7.0f, 2.8f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }
    }

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

} // namespace

BottomDock::BottomDock() noexcept {
    const float initCx = TabRelativeCenterX(0);
    menuAnimator_.SnapTo(0, initCx - 23.0f, initCx + 23.0f);
}

BottomDock::~BottomDock() noexcept {
    InvalidateCache();
}

const wchar_t* BottomDock::GetTabLabel(int index) noexcept {
    if (index < 0 || index >= kTabCount) {
        return L"";
    }
    return kDockLabels[static_cast<size_t>(index)];
}

float BottomDock::TabRelativeCenterX(int index) noexcept {
    const int clamped = (std::clamp)(index, 0, kTabCount - 1);
    const float spacing = (kBarWidth - kSidePadding * 2.0f) / static_cast<float>(kTabCount - 1);
    return kSidePadding + spacing * static_cast<float>(clamped);
}

D2D1_RECT_F BottomDock::GetBarRect(float clientW, float clientH) const noexcept {
    const float effectiveW = (std::min)(kBarWidth, (std::max)(340.0f, clientW - 32.0f));
    const float barLeft    = (clientW - effectiveW) * 0.5f;
    const float barBottom  = clientH - kBottomMargin;
    const float barTop     = barBottom - kBarHeight;
    return D2D1::RectF(barLeft, barTop, barLeft + effectiveW, barBottom);
}

float BottomDock::CurrentNotchRelX() const noexcept {
    if (!menuAnimator_.IsInitialized()) {
        return TabRelativeCenterX(activeTab_);
    }
    const D2D1_RECT_F pill = menuAnimator_.GetPillRect(0.0f, 1.0f);
    return (pill.left + pill.right) * 0.5f;
}

void BottomDock::SetActiveTab(int index, bool animate) noexcept {
    const int nextTab = (std::clamp)(index, 0, kTabCount - 1);
    const float targetCx = TabRelativeCenterX(nextTab);

    if (nextTab == activeTab_) {
        if (!animate) {
            previousTab_ = activeTab_;
            menuAnimator_.SnapTo(activeTab_, targetCx - 23.0f, targetCx + 23.0f);
        }
        return;
    }

    previousTab_ = activeTab_;
    activeTab_   = nextTab;

    if (animate) {
        menuAnimator_.SyncTarget(activeTab_, targetCx - 23.0f, targetCx + 23.0f);
    } else {
        previousTab_ = activeTab_;
        menuAnimator_.SnapTo(activeTab_, targetCx - 23.0f, targetCx + 23.0f);
    }
}

bool BottomDock::Update(float dtSeconds) noexcept {
    const bool moving = menuAnimator_.Update(dtSeconds);
    if (!moving) {
        previousTab_ = activeTab_;
    }
    return moving;
}

bool BottomDock::IsAnimating() const noexcept {
    return menuAnimator_.IsAnimating();
}

float BottomDock::CurrentSlideDuration() const noexcept {
    return menuAnimator_.CurrentSlideDuration();
}

float BottomDock::ContentOffsetX() const noexcept {
    return menuAnimator_.ContentOffsetX();
}

float BottomDock::ContentAlpha() const noexcept {
    return menuAnimator_.ContentAlpha();
}

bool BottomDock::IsPointInDock(float x, float y, float clientW, float clientH) const noexcept {
    const D2D1_RECT_F bar = GetBarRect(clientW, clientH);
    const float orbR = kCircleDiam * 0.5f;
    const float topBound = bar.top + kOrbBaseOffsetY - orbR - 4.0f;
    return (x >= bar.left - 3.0f && x <= bar.right + 3.0f &&
            y >= topBound && y <= bar.bottom + 3.0f);
}

int BottomDock::HitTestTab(float x, float y, float clientW, float clientH) const noexcept {
    const D2D1_RECT_F bar = GetBarRect(clientW, clientH);
    const float barW = (std::max)(1.0f, bar.right - bar.left);
    const float widthScale = barW / kBarWidth;
    const float orbR = kCircleDiam * 0.5f;

    // 1. Check floating 46px Orb first (protrudes above dock top)
    const float activeCx = bar.left + CurrentNotchRelX() * widthScale;
    const float activeCy = bar.top + kOrbBaseOffsetY + menuAnimator_.OrbLiftY();
    const float dx = x - activeCx;
    const float dy = y - activeCy;
    if (dx * dx + dy * dy <= (orbR + 4.0f) * (orbR + 4.0f)) {
        return activeTab_;
    }

    // 2. Check main curved dock body -> map to nearest of the 8 evenly spaced icon centers
    if (x >= bar.left && x <= bar.right && y >= bar.top && y <= bar.bottom) {
        const float relX = (x - bar.left) / widthScale;
        const float spacing = (kBarWidth - kSidePadding * 2.0f) / static_cast<float>(kTabCount - 1);
        const int idx = static_cast<int>(std::lround((relX - kSidePadding) / spacing));
        return (std::clamp)(idx, 0, kTabCount - 1);
    }

    return -1;
}

bool BottomDock::OnMouseMove(float x, float y, float clientW, float clientH) noexcept {
    const int hit = HitTestTab(x, y, clientW, clientH);
    if (hit != hoveredTab_) {
        hoveredTab_ = hit;
        return true;
    }
    return false;
}

int BottomDock::OnMouseDown(float x, float y, float clientW, float clientH) noexcept {
    const int hit = HitTestTab(x, y, clientW, clientH);
    if (hit >= 0) {
        SetActiveTab(hit, true);
    }
    return hit;
}

bool BottomDock::OnMouseLeave() noexcept {
    if (hoveredTab_ != -1) {
        hoveredTab_ = -1;
        return true;
    }
    return false;
}

void BottomDock::InvalidateCache() noexcept {
    SafeRelease(cachedBarGeo_);
    SafeRelease(cachedOrbBrush_);
    SafeRelease(cachedDockFillBrush_);
    SafeRelease(cachedRoundStroke_);
    for (auto& g : cachedIconGeos_) {
        SafeRelease(g);
    }
    cachedFactory_ = nullptr;
    cachedRt_      = nullptr;
    cachedBarRect_ = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    cachedNotchCx_ = -1.0f;
}

bool BottomDock::EnsureCachedResources(const UiResources& ui, ID2D1Factory* factory) noexcept {
    if (!ui.rt || !factory) {
        return false;
    }

    if (cachedFactory_ == factory && cachedRt_ == ui.rt &&
        cachedRoundStroke_ && cachedDockFillBrush_ && cachedOrbBrush_ &&
        cachedIconGeos_[0] && cachedIconGeos_[kTabCount - 1]) {
        return true;
    }

    InvalidateCache();

    // 1. Cached round cap / round join stroke style
    const D2D1_STROKE_STYLE_PROPERTIES strokeProps = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND,
        D2D1_CAP_STYLE_ROUND,
        D2D1_CAP_STYLE_ROUND,
        D2D1_LINE_JOIN_ROUND
    );
    if (FAILED(factory->CreateStrokeStyle(strokeProps, nullptr, 0, &cachedRoundStroke_))) {
        InvalidateCache();
        return false;
    }

    // 2. Cached 8 normalized vector icon geometries (centered at (0,0) in [-10..+10])
    for (int i = 0; i < kTabCount; ++i) {
        cachedIconGeos_[static_cast<size_t>(i)] = BuildNormalizedIconGeometry(factory, i);
        if (!cachedIconGeos_[static_cast<size_t>(i)]) {
            InvalidateCache();
            return false;
        }
    }

    // 3. Cached crystal-white dock vertical gradient brush (#FFFFFF -> #EDF6FF)
    {
        D2D1_GRADIENT_STOP stops[2]{};
        stops[0].position = 0.0f;
        stops[0].color    = Theme::DOCK_BG_TOP;
        stops[1].position = 1.0f;
        stops[1].color    = Theme::DOCK_BG_BOTTOM;

        ID2D1GradientStopCollection* stopColl = nullptr;
        if (SUCCEEDED(ui.rt->CreateGradientStopCollection(
                stops, 2, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &stopColl)) && stopColl) {
            (void)ui.rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, kBarHeight)),
                stopColl,
                &cachedDockFillBrush_
            );
            stopColl->Release();
        }
        if (!cachedDockFillBrush_) {
            InvalidateCache();
            return false;
        }
    }

    // 5. Cached active Orb diagonal gradient brush using ActiveTheme
    {
        const auto& th = Theme::GetActiveTheme();
        D2D1_GRADIENT_STOP stops[2]{};
        stops[0].position = 0.0f;
        stops[0].color    = th.dockCircleTop;
        stops[1].position = 1.0f;
        stops[1].color    = th.dockCircleBot;

        ID2D1GradientStopCollection* stopColl = nullptr;
        if (SUCCEEDED(ui.rt->CreateGradientStopCollection(
                stops, 2, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &stopColl)) && stopColl) {
            (void)ui.rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(kCircleDiam, kCircleDiam)),
                stopColl,
                &cachedOrbBrush_
            );
            stopColl->Release();
        }
        if (!cachedOrbBrush_) {
            InvalidateCache();
            return false;
        }
    }

    cachedFactory_ = factory;
    cachedRt_      = ui.rt;
    return true;
}

void BottomDock::RebuildBarGeometryIfNeeded(
    ID2D1Factory* factory,
    const D2D1_RECT_F& barRect,
    float notchCenterX) noexcept {
    const bool needRebuild =
        !cachedBarGeo_ ||
        std::fabs(barRect.left - cachedBarRect_.left) > 0.05f ||
        std::fabs(barRect.top - cachedBarRect_.top) > 0.05f ||
        std::fabs(barRect.right - cachedBarRect_.right) > 0.05f ||
        std::fabs(barRect.bottom - cachedBarRect_.bottom) > 0.05f ||
        std::fabs(notchCenterX - cachedNotchCx_) > 0.05f;

    if (!needRebuild) {
        return;
    }

    const float r        = kBarRadius; // 22.0f
    const float minEdgeX = barRect.left + r;
    const float maxEdgeX = barRect.right - r;
    const float topY     = barRect.top;
    const float botY     = barRect.bottom;

    // Symmetric water-drop U-notch: R_notch = 29px (6px uniform gap around R=23 Orb), 44px shoulders
    // Because sidePadding (68px) - 44px = 24px > 22px corner radius, xL/xR never collide with end arcs!
    const float maxAllowedHalfW = (std::min)(kNotchShoulderW, (maxEdgeX - minEdgeX) * 0.45f);
    const float safeCx = (std::clamp)(notchCenterX, minEdgeX + maxAllowedHalfW, maxEdgeX - maxAllowedHalfW);
    const float sx     = maxAllowedHalfW / kNotchShoulderW; // 1.0f at all standard widths

    const float xL      = safeCx - kNotchShoulderW * sx;
    const float xR      = safeCx + kNotchShoulderW * sx;
    const float bottomY = topY + kOrbBaseOffsetY + kNotchRadius; // dockTop + 33.0f

    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return;
    }

    // Trace clockwise from top-left straight span
    sink->BeginFigure(D2D1::Point2F(minEdgeX, topY), D2D1_FIGURE_BEGIN_FILLED);

    if (xL > minEdgeX + 0.05f) {
        sink->AddLine(D2D1::Point2F(xL, topY));
    }

    // Left entry Cubic Bezier: horizontal tangent at (xL, topY) -> smooth mid-wall (safeCx - 27.5, topY + 13)
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(xL + 16.0f * sx, topY),
        D2D1::Point2F(safeCx - 31.0f * sx, topY + 3.0f),
        D2D1::Point2F(safeCx - 27.5f * sx, topY + 13.0f)
    ));

    // Left lower circular cradle: smooth mid-wall -> exact horizontal tangent at (safeCx, bottomY)
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(safeCx - 23.5f * sx, topY + 24.5f),
        D2D1::Point2F(safeCx - 15.5f * sx, bottomY),
        D2D1::Point2F(safeCx, bottomY)
    ));

    // Right lower circular cradle: exact mirror across safeCx
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(safeCx + 15.5f * sx, bottomY),
        D2D1::Point2F(safeCx + 23.5f * sx, topY + 24.5f),
        D2D1::Point2F(safeCx + 27.5f * sx, topY + 13.0f)
    ));

    // Right exit Cubic Bezier: exact mirror across safeCx -> horizontal tangent at (xR, topY)
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(safeCx + 31.0f * sx, topY + 3.0f),
        D2D1::Point2F(xR - 16.0f * sx, topY),
        D2D1::Point2F(xR, topY)
    ));

    if (maxEdgeX > xR + 0.05f) {
        sink->AddLine(D2D1::Point2F(maxEdgeX, topY));
    }

    // Top-right 22px arc
    D2D1_ARC_SEGMENT arcTR{};
    arcTR.point          = D2D1::Point2F(barRect.right, topY + r);
    arcTR.size           = D2D1::SizeF(r, r);
    arcTR.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
    arcTR.arcSize        = D2D1_ARC_SIZE_SMALL;
    sink->AddArc(arcTR);

    sink->AddLine(D2D1::Point2F(barRect.right, botY - r));

    // Bottom-right 22px arc
    D2D1_ARC_SEGMENT arcBR{};
    arcBR.point          = D2D1::Point2F(maxEdgeX, botY);
    arcBR.size           = D2D1::SizeF(r, r);
    arcBR.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
    arcBR.arcSize        = D2D1_ARC_SIZE_SMALL;
    sink->AddArc(arcBR);

    sink->AddLine(D2D1::Point2F(minEdgeX, botY));

    // Bottom-left 22px arc
    D2D1_ARC_SEGMENT arcBL{};
    arcBL.point          = D2D1::Point2F(barRect.left, botY - r);
    arcBL.size           = D2D1::SizeF(r, r);
    arcBL.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
    arcBL.arcSize        = D2D1_ARC_SIZE_SMALL;
    sink->AddArc(arcBL);

    sink->AddLine(D2D1::Point2F(barRect.left, topY + r));

    // Top-left 22px arc
    D2D1_ARC_SEGMENT arcTL{};
    arcTL.point          = D2D1::Point2F(minEdgeX, topY);
    arcTL.size           = D2D1::SizeF(r, r);
    arcTL.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
    arcTL.arcSize        = D2D1_ARC_SIZE_SMALL;
    sink->AddArc(arcTL);

    sink->EndFigure(D2D1_FIGURE_END_CLOSED);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return;
    }

    SafeRelease(cachedBarGeo_);
    cachedBarGeo_  = geo;
    cachedBarRect_ = barRect;
    cachedNotchCx_ = notchCenterX;
}

void BottomDock::DrawDockBody(const UiResources& ui, const D2D1_RECT_F& barRect) const noexcept {
    if (!cachedBarGeo_ || !cachedDockFillBrush_ || !ui.rt || !ui.brush) {
        return;
    }

    // 1. Subtle 2px outer halo (#CFE3FA alpha 0.45 -> drawn 3.0f stroke underneath body, ZERO PushLayer!)
    ui.brush->SetColor(Theme::DOCK_OUTER_HALO);
    ui.rt->DrawGeometry(cachedBarGeo_, ui.brush, 3.0f);

    // 2. Crystal-white vertical gradient fill (#FFFFFF -> #EDF6FF) using cached brush
    cachedDockFillBrush_->SetStartPoint(D2D1::Point2F(barRect.left, barRect.top));
    cachedDockFillBrush_->SetEndPoint(D2D1::Point2F(barRect.left, barRect.bottom));
    ui.rt->FillGeometry(cachedBarGeo_, cachedDockFillBrush_);

    // 3. Crisp 1.2px border (#C5DDF8)
    // Outer thin border + active theme tint
    ui.brush->SetColor(Theme::GetActiveTheme().dockBorder);
    ui.rt->DrawGeometry(cachedBarGeo_, ui.brush, 1.2f);
}

void BottomDock::DrawActiveOrb(
    const UiResources& ui,
    float cx,
    float cy,
    float radius) const noexcept {
    if (!cachedOrbBrush_ || !ui.rt || !ui.brush) {
        return;
    }

    // Diagonal sky-blue Orb gradient (#5CB3FF top-left -> #2B84E6 bottom-right) using cached brush
    cachedOrbBrush_->SetStartPoint(D2D1::Point2F(cx - radius, cy - radius));
    cachedOrbBrush_->SetEndPoint(D2D1::Point2F(cx + radius, cy + radius));
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), cachedOrbBrush_);

    // Inner 1.0px luminous translucent white rim (#FFFFFF alpha 0.35, radius 22.5f)
    ui.brush->SetColor(Theme::DOCK_CIRCLE_INNER_RING);
    ui.rt->DrawEllipse(
        D2D1::Ellipse(D2D1::Point2F(cx, cy), radius - 0.5f, radius - 0.5f),
        ui.brush,
        1.0f
    );
}

void BottomDock::DrawTabIcon(
    const UiResources& ui,
    int tabIndex,
    float cx,
    float cy,
    float size,
    const D2D1_COLOR_F& color,
    float strokeWidth) const noexcept {
    if (!ui.rt || !ui.brush || !cachedRoundStroke_ || color.a <= 0.01f) {
        return;
    }
    if (tabIndex < 0 || tabIndex >= kTabCount) {
        return;
    }
    ID2D1PathGeometry* geo = cachedIconGeos_[static_cast<size_t>(tabIndex)];
    if (!geo) {
        return;
    }

    const float s = size / 20.0f;
    if (s <= 0.05f) {
        return;
    }

    D2D1_MATRIX_3X2_F prevXf{};
    ui.rt->GetTransform(&prevXf);

    ui.rt->SetTransform(
        D2D1::Matrix3x2F::Scale(s, s) *
        D2D1::Matrix3x2F::Translation(cx, cy) *
        prevXf
    );

    ui.brush->SetColor(color);
    const float localStroke = strokeWidth / s;
    ui.rt->DrawGeometry(geo, ui.brush, localStroke, cachedRoundStroke_);

    // Zero-allocation primitive accents for Overdrive Core (hub), Gauge (hub), Gamepad (dots), Drive (LED), Gear (rings)
    if (tabIndex == 1) {
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 1.75f, 1.75f), ui.brush);
    } else if (tabIndex == 2) {
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 2.0f), 1.35f, 1.35f), ui.brush);
    } else if (tabIndex == 4) {
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(3.2f, -1.7f), 1.1f, 1.1f), ui.brush);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(5.4f, 0.3f), 1.1f, 1.1f), ui.brush);
    } else if (tabIndex == 5) {
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(4.4f, 3.55f), 1.1f, 1.1f), ui.brush);
    } else if (tabIndex == 7) {
        ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 2.6f, 2.6f), ui.brush, localStroke);
        ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 5.4f, 5.4f), ui.brush, localStroke);
    }

    ui.rt->SetTransform(prevXf);
}

void BottomDock::Render(const UiResources& ui, float clientW, float clientH) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    ID2D1Factory* factory = ui.factory;
    ID2D1Factory* fallbackFactory = nullptr;
    if (!factory) {
        ui.rt->GetFactory(&fallbackFactory);
        factory = fallbackFactory;
    }
    if (!factory) {
        return;
    }

    const bool ready = EnsureCachedResources(ui, factory);
    if (!ready) {
        SafeRelease(fallbackFactory);
        return;
    }

    const D2D1_ANTIALIAS_MODE prevAa = ui.rt->GetAntialiasMode();
    ui.rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    const D2D1_RECT_F barRect = GetBarRect(clientW, clientH);
    const float barW          = (std::max)(1.0f, barRect.right - barRect.left);
    const float widthScale    = barW / kBarWidth;
    const float notchCenterX  = barRect.left + CurrentNotchRelX() * widthScale;
    const float orbRadius     = kCircleDiam * 0.5f; // 23.0f

    const bool  animating = menuAnimator_.IsAnimating();
    const float progress  = menuAnimator_.SlideProgress();
    const float orbCy     = barRect.top + kOrbBaseOffsetY + menuAnimator_.OrbLiftY();

    // 1. Rebuild curved-notch geometry ONLY when barRect or notchCenterX moves (> 0.05px)
    RebuildBarGeometryIfNeeded(factory, barRect, notchCenterX);

    // 2. Crystal-white dock body (#FFFFFF -> #EDF6FF, 1.2px #C5DDF8 border, soft #CFE3FA outer halo)
    DrawDockBody(ui, barRect);

    // 3. Inactive 20px icons vertically centered at dockTop + 29px (kBarHeight * 0.5f)
    const float baseIconY = barRect.top + kBarHeight * 0.5f;
    for (int i = 0; i < kTabCount; ++i) {
        const float colCx = barRect.left + TabRelativeCenterX(i) * widthScale;

        float alpha   = 1.0f;
        float offsetY = 0.0f;
        float scale   = 1.0f;

        if (!animating) {
            if (i == activeTab_) {
                continue; // Active icon sits inside the protruding 46px Orb
            }
        } else {
            if (i == activeTab_) {
                const float fadeOut = 1.0f - MenuAnimator::Smoothstep(Clamp01(progress / 0.48f));
                alpha   *= fadeOut;
                offsetY  = -(1.0f - fadeOut) * 6.0f;
                scale    = 0.85f + 0.15f * fadeOut;
            } else if (i == previousTab_) {
                const float dropT = MenuAnimator::Smoothstep(Clamp01((progress - 0.16f) / 0.72f));
                alpha   *= dropT;
                offsetY  = -(1.0f - dropT) * 7.0f;
                scale    = 0.85f + 0.15f * dropT;
            }
        }

        if (alpha > 0.01f) {
            const bool isHover = (hoveredTab_ == i) && (i != activeTab_);
            if (isHover) {
                draw::FillCircle(
                    ui,
                    colCx,
                    baseIconY,
                    18.0f,
                    Theme::WithAlpha(Theme::DOCK_HOVER_CIRCLE, alpha)
                );
            }
            const D2D1_COLOR_F baseCol = isHover ? Theme::DOCK_ICON_HOVER : Theme::DOCK_ICON_INACTIVE;
            DrawTabIcon(
                ui,
                i,
                colCx,
                baseIconY + offsetY,
                20.0f * scale,
                Theme::WithAlpha(baseCol, alpha),
                1.7f
            );
        }
    }

    // 4. Protruding 46px Orb (#5CB3FF -> #2B84E6 diagonal + 1px translucent white inner ring)
    DrawActiveOrb(ui, notchCenterX, orbCy, orbRadius);

    // 5. Crisp 22px #FFFFFF active icon inside Orb (2.0px stroke, Smoothstep crossfade locked to EaseInOutCubic slide)
    if (!animating) {
        DrawTabIcon(ui, activeTab_, notchCenterX, orbCy, 22.0f, Theme::DOCK_ICON_ACTIVE, 2.0f);
    } else if (progress < 0.36f) {
        const float outT = MenuAnimator::Smoothstep(Clamp01(progress / 0.36f));
        DrawTabIcon(
            ui,
            previousTab_,
            notchCenterX,
            orbCy,
            22.0f * (1.0f - 0.16f * outT),
            Theme::WithAlpha(Theme::DOCK_ICON_ACTIVE, 1.0f - outT),
            2.0f
        );
    } else {
        const float inT = MenuAnimator::Smoothstep(Clamp01((progress - 0.36f) / 0.64f));
        DrawTabIcon(
            ui,
            activeTab_,
            notchCenterX,
            orbCy,
            22.0f * (0.84f + 0.16f * inT),
            Theme::WithAlpha(Theme::DOCK_ICON_ACTIVE, inT),
            2.0f
        );
    }

    ui.rt->SetAntialiasMode(prevAa);
    SafeRelease(fallbackFactory);
}

} // namespace volt
