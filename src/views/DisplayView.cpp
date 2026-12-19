#include "views/DisplayView.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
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

bool PtInRectF(float x, float y, const D2D1_RECT_F& r) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

ID2D1LinearGradientBrush* CreateVertGradBrush(ID2D1RenderTarget* rt,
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

IDWriteTextFormat* CreateTextFmt(IDWriteFactory* dw,
                                 float fontSize,
                                 DWRITE_FONT_WEIGHT weight,
                                 IDWriteInlineObject* trimmingSign = nullptr) noexcept {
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
        fontSize,
        L"vi-VN",
        &fmt);
    if (FAILED(hr) || !fmt) {
        hr = dw->CreateTextFormat(
            Theme::FONT_FAMILY_FALLBACK,
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            fontSize,
            L"vi-VN",
            &fmt);
    }
    if (SUCCEEDED(hr) && fmt) {
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        if (trimmingSign) {
            DWRITE_TRIMMING trim{};
            trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
            fmt->SetTrimming(&trim, trimmingSign);
        }
    }
    return fmt;
}

const wchar_t* AspectFilterLabel(AspectFilter f) noexcept {
    switch (f) {
        case AspectFilter::All:       return L"Tất cả";
        case AspectFilter::Ratio16_9: return L"16:9";
        case AspectFilter::Ratio4_3:  return L"4:3";
        case AspectFilter::Ratio16_10:return L"16:10";
        case AspectFilter::Other:
        default:                      return L"Khác";
    }
}

const wchar_t* ScalingShortLabel(DisplayScalingMode m) noexcept {
    switch (m) {
        case DisplayScalingMode::Stretched:   return L"Stretched";
        case DisplayScalingMode::AspectRatio: return L"Aspect Ratio";
        case DisplayScalingMode::NoScaling:
        default:                              return L"No Scaling";
    }
}

const wchar_t* ScalingDescText(DisplayScalingMode m) noexcept {
    switch (m) {
        case DisplayScalingMode::Stretched:
            return L"Kéo giãn toàn màn hình không viền đen — tối ưu tầm nhìn rộng cho CS2, Valorant (4:3 Stretched).";
        case DisplayScalingMode::AspectRatio:
            return L"Phóng to giữ đúng tỷ lệ khung hình gốc, tự thêm viền đen hai bên hoặc trên/dưới nếu lệch tỷ lệ.";
        case DisplayScalingMode::NoScaling:
        default:
            return L"Hiển thị đúng điểm ảnh 1:1 ở chính giữa màn hình — độ nét cao nhất, không nội suy hình ảnh.";
    }
}

std::wstring FormatGamma(float g) {
    wchar_t buf[32] = {};
    std::swprintf(buf, 32, L"%.2f", static_cast<double>(g));
    return std::wstring(buf);
}

std::wstring FormatSignedPct(float v) {
    const int iv = static_cast<int>(std::lround(v));
    if (iv > 0) {
        return L"+" + std::to_wstring(iv) + L"%";
    }
    return std::to_wstring(iv) + L"%";
}

std::wstring FormatColorTemp(float v) {
    const int iv = static_cast<int>(std::lround(v));
    if (iv > 0) {
        return L"+" + std::to_wstring(iv) + L" Lạnh";
    }
    if (iv < 0) {
        return std::to_wstring(iv) + L" Ấm";
    }
    return L"0 Chuẩn";
}

// Evaluates the exact same LUT math as DisplayEngine::ApplyColorSettingsSync for live preview curves & swatches
void EvalColorLutSample(const DisplayColorSettings& rawCfg,
                        float xNorm,
                        float& outR,
                        float& outG,
                        float& outB) noexcept {
    const DisplayColorSettings c = DisplayEngine::ClampColorSettings(rawCfg);
    const double x = static_cast<double>((std::clamp)(xNorm, 0.0f, 1.0f));
    const double gammaInv = 1.0 / static_cast<double>(c.gamma);
    const double contrastScale = 1.0 + (static_cast<double>(c.contrast) / 100.0);
    const double brightnessShift = (static_cast<double>(c.brightness) / 100.0) * 0.65;

    double rMul = 1.0;
    double gMul = 1.0;
    double bMul = 1.0;
    if (c.colorTemp < 0.0f) {
        const double t = static_cast<double>(-c.colorTemp) / 40.0;
        rMul = 1.0 + 0.04 * t;
        gMul = 1.0 - 0.08 * t;
        bMul = 1.0 - 0.28 * t;
    } else if (c.colorTemp > 0.0f) {
        const double t = static_cast<double>(c.colorTemp) / 20.0;
        rMul = 1.0 - 0.06 * t;
        gMul = 1.0;
        bMul = 1.0 + 0.06 * t;
    }

    const double gammaMapped = (x <= 0.0) ? 0.0 : std::pow(x, gammaInv);
    const double baseVal = (gammaMapped - 0.5) * contrastScale + 0.5 + brightnessShift;
    const double safeFloor = 0.15 * x * x;
    const double safeCeil = 1.0 - 0.15 * (1.0 - x) * (1.0 - x);

    outR = static_cast<float>((std::clamp)(baseVal * rMul, safeFloor, safeCeil));
    outG = static_cast<float>((std::clamp)(baseVal * gMul, safeFloor, safeCeil));
    outB = static_cast<float>((std::clamp)(baseVal * bMul, safeFloor, safeCeil));
}

D2D1_COLOR_F ApplyLutToSwatch(const D2D1_COLOR_F& base, const DisplayColorSettings& cfg) noexcept {
    float rOut = 0.0f, gOut = 0.0f, bOut = 0.0f;
    float dummy1 = 0.0f, dummy2 = 0.0f;
    EvalColorLutSample(cfg, base.r, rOut, dummy1, dummy2);
    EvalColorLutSample(cfg, base.g, dummy1, gOut, dummy2);
    EvalColorLutSample(cfg, base.b, dummy1, dummy2, bOut);
    return D2D1_COLOR_F{
        (std::clamp)(rOut, 0.0f, 1.0f),
        (std::clamp)(gOut, 0.0f, 1.0f),
        (std::clamp)(bOut, 0.0f, 1.0f),
        base.a
    };
}

bool ColorSettingsNearEqual(const DisplayColorSettings& a, const DisplayColorSettings& b) noexcept {
    return std::fabs(a.gamma - b.gamma) < 0.005f &&
           std::fabs(a.brightness - b.brightness) < 0.25f &&
           std::fabs(a.contrast - b.contrast) < 0.25f &&
           std::fabs(a.colorTemp - b.colorTemp) < 0.25f;
}

const wchar_t* PresetSubtitle(int idx) noexcept {
    switch (idx) {
        case 0: return L"Gamma 1.00 • Cân bằng màu gốc mặc định";
        case 1: return L"Gamma 1.22 • Sáng vùng tối, sắc nét cho FPS";
        case 2: return L"Nhiệt độ -32 • Giảm ánh sáng xanh dịu mắt";
        case 3: return L"Gamma 0.92 • Tương phản sâu cho phim & ảnh";
        default: return L"";
    }
}

const wchar_t* RefreshRateHintLabel(uint32_t hz, uint32_t maxHz) noexcept {
    if (hz <= 50U && hz < maxHz) {
        return L"Tiết kiệm pin";
    }
    if (hz == maxHz) {
        return L"Mượt tối đa";
    }
    return L"Khả dụng";
}

} // namespace

DisplayView::DisplayView() = default;

DisplayView::~DisplayView() {
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

void DisplayView::SetCallbacks(DisplayViewCallbacks cb) {
    callbacks_ = std::move(cb);
}

void DisplayView::SetMonitors(const std::vector<DisplayMonitorInfo>& monitors) {
    const std::wstring prevDev = ActiveDeviceName();
    monitors_ = monitors;

    selectedMonitorIdx_ = 0;
    if (!prevDev.empty()) {
        for (size_t i = 0; i < monitors_.size(); ++i) {
            if (monitors_[i].deviceName == prevDev) {
                selectedMonitorIdx_ = static_cast<int>(i);
                break;
            }
        }
    }

    SyncSelectionFromActiveMonitor();
}

void DisplayView::SetColorSettings(const DisplayColorSettings& cfg) {
    colorSettings_ = DisplayEngine::ClampColorSettings(cfg);
    DetectMatchingPreset();
}

void DisplayView::SetSubTab(int subTab) {
    const int clamped = (std::clamp)(subTab, 0, kSubTabCount - 1);
    if (subTab_ != clamped) {
        subTab_ = clamped;
        draggingSliderIdx_ = -1;
        draggingResScrollbar_ = false;
        hover_ = {};
        pressed_ = {};
    }
}

void DisplayView::SetBusy(bool busy, const std::wstring& busyMessage) {
    busy_ = busy;
    busyMessage_ = busy ? busyMessage : L"";
}

void DisplayView::ShowRollbackModal(int secondsLeft, const std::wstring& targetDesc) {
    rollbackModalOpen_ = true;
    rollbackSecondsLeft_ = (std::clamp)(secondsLeft, 0, 15);
    rollbackTargetDesc_ = targetDesc;
    draggingSliderIdx_ = -1;
    draggingResScrollbar_ = false;
    hover_ = {};
    pressed_ = {};
}

void DisplayView::UpdateRollbackCountdown(int secondsLeft) {
    rollbackSecondsLeft_ = (std::clamp)(secondsLeft, 0, 15);
}

void DisplayView::HideRollbackModal() {
    rollbackModalOpen_ = false;
    rollbackSecondsLeft_ = 15;
    rollbackTargetDesc_.clear();
    hover_ = {};
    pressed_ = {};
}

const DisplayMonitorInfo* DisplayView::ActiveMonitor() const noexcept {
    if (monitors_.empty()) {
        return nullptr;
    }
    if (selectedMonitorIdx_ < 0 || static_cast<size_t>(selectedMonitorIdx_) >= monitors_.size()) {
        return &monitors_.front();
    }
    return &monitors_[static_cast<size_t>(selectedMonitorIdx_)];
}

const DisplayResolutionGroup* DisplayView::SelectedResGroup() const noexcept {
    const DisplayMonitorInfo* mon = ActiveMonitor();
    if (!mon) {
        return nullptr;
    }
    for (const auto& g : mon->resolutions) {
        if (g.width == selectedW_ && g.height == selectedH_) {
            return &g;
        }
    }
    if (!mon->resolutions.empty()) {
        return &mon->resolutions.front();
    }
    return nullptr;
}

std::wstring DisplayView::ActiveDeviceName() const {
    if (const DisplayMonitorInfo* mon = ActiveMonitor()) {
        return mon->deviceName;
    }
    return {};
}

bool DisplayView::HasPendingModeChange() const noexcept {
    const DisplayMonitorInfo* mon = ActiveMonitor();
    if (!mon || selectedW_ == 0 || selectedH_ == 0) {
        return false;
    }
    return selectedW_ != mon->currentW ||
           selectedH_ != mon->currentH ||
           selectedHz_ != mon->currentHz ||
           selectedScaling_ != mon->currentScaling;
}

bool DisplayView::HasNonDefaultColor() const noexcept {
    return !ColorSettingsNearEqual(colorSettings_, DisplayEngine::GetPreset(0));
}

void DisplayView::SyncSelectionFromActiveMonitor() {
    const DisplayMonitorInfo* mon = ActiveMonitor();
    if (!mon) {
        selectedW_ = 0;
        selectedH_ = 0;
        selectedHz_ = 60;
        selectedScaling_ = DisplayScalingMode::NoScaling;
        filteredResIndices_.clear();
        resScroll_.ResetToTop();
        return;
    }

    selectedW_ = mon->currentW;
    selectedH_ = mon->currentH;
    selectedHz_ = mon->currentHz;
    selectedScaling_ = mon->currentScaling;

    if ((selectedW_ == 0 || selectedH_ == 0) && !mon->resolutions.empty()) {
        const auto& nativeGrp = mon->resolutions.front();
        selectedW_ = nativeGrp.width;
        selectedH_ = nativeGrp.height;
        selectedHz_ = !nativeGrp.refreshRates.empty() ? nativeGrp.maxHz : 60U;
    }

    RebuildFilteredResolutions();
    resScroll_.ResetToTop();
}

void DisplayView::RebuildFilteredResolutions() {
    filteredResIndices_.clear();
    const DisplayMonitorInfo* mon = ActiveMonitor();
    if (!mon) {
        return;
    }
    filteredResIndices_.reserve(mon->resolutions.size());
    for (size_t i = 0; i < mon->resolutions.size(); ++i) {
        if (aspectFilter_ == AspectFilter::All || mon->resolutions[i].aspect == aspectFilter_) {
            filteredResIndices_.push_back(i);
        }
    }
}

D2D1_RECT_F DisplayView::ResolveActiveBounds() const noexcept {
    if (hasLastBounds_) {
        return lastBounds_;
    }
    return D2D1::RectF(
        Theme::CONTENT_PAD_X,
        Theme::TOPBAR_HEIGHT + 12.0f,
        Theme::WINDOW_DEFAULT_W - Theme::CONTENT_PAD_X,
        Theme::WINDOW_DEFAULT_H - 8.0f);
}

DisplayView::LayoutMetrics DisplayView::ComputeLayout(const D2D1_RECT_F& bounds) const {
    LayoutMetrics m{};
    m.fullScrimRect = D2D1::RectF(
        bounds.left - Theme::CONTENT_PAD_X,
        bounds.top - 12.0f,
        bounds.right + Theme::CONTENT_PAD_X,
        bounds.bottom + 8.0f);

    // Normalize horizontal outer margin to 22px from window edge whether caller passes
    // full client rect (bounds.left == 0) or MainWindow::GetContentBounds() (bounds.left == CONTENT_PAD_X = 20).
    // Strictly clears raised 8-tab BottomDock via bodyBottom = bounds.bottom - 100.0f at 1260x780 & clamped screens!
    constexpr float kMarginX = 22.0f;
    constexpr float kBottomClearance = 100.0f;
    const float extraInsetX = (bounds.left < 10.0f) ? kMarginX : (std::max)(0.0f, kMarginX - bounds.left);
    const float x0 = bounds.left + extraInsetX;
    const float x1 = (std::max)(x0 + 560.0f, bounds.right - extraInsetX);
    const float innerW = x1 - x0; // 1216px on 1260x780; scales dynamically on smaller clamped screens
    const float y0 = (std::max)(2.0f, bounds.top - 6.0f);
    const float yBottom = (std::max)(y0 + 380.0f, bounds.bottom - kBottomClearance);

    // 1. Unified Header (h = 44px)
    constexpr float kHeaderH = 44.0f;
    m.headerRect = D2D1::RectF(x0, y0, x1, y0 + kHeaderH);
    m.titleRect = D2D1::RectF(x0, y0, x0 + 98.0f, y0 + kHeaderH);

    const float pillH = 34.0f;
    const float pillTop = y0 + (kHeaderH - pillH) * 0.5f;
    const float tabW = (innerW < 920.0f) ? 142.0f : 158.0f;
    const float tab0Left = m.titleRect.right + 10.0f;
    m.subTabRects[0] = D2D1::RectF(tab0Left, pillTop, tab0Left + tabW, pillTop + pillH);
    m.subTabRects[1] = D2D1::RectF(m.subTabRects[0].right + 8.0f, pillTop, m.subTabRects[0].right + 8.0f + tabW, pillTop + pillH);

    // Right side of header (strictly anchored from x1 inward, clamped >= subTabRects[1].right + 12)
    const float refreshW = 104.0f;
    m.refreshBtnRect = D2D1::RectF(x1 - refreshW, pillTop, x1, pillTop + pillH);

    const float minRightX = m.subTabRects[1].right + 12.0f;
    float rightCursor = m.refreshBtnRect.left - 8.0f;

    if (monitors_.size() > 1) {
        const size_t count = (std::min)(monitors_.size(), static_cast<size_t>(4));
        const float swW = 62.0f;
        const float swGap = 6.0f;
        const float swGroupW = static_cast<float>(count) * swW + static_cast<float>(count - 1) * swGap;
        float px = (std::max)(minRightX, rightCursor - swGroupW);
        m.monitorPillRects.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const float pr = (std::min)(rightCursor, px + swW);
            m.monitorPillRects.push_back(D2D1::RectF(px, pillTop, pr, pillTop + pillH));
            px += swW + swGap;
        }
        rightCursor = m.monitorPillRects.front().left - 8.0f;
    }

    const float availChipW = rightCursor - minRightX;
    if (availChipW >= 150.0f) {
        const float maxChipW = (monitors_.size() > 1)
                                   ? (std::clamp)(innerW * 0.25f, 220.0f, 320.0f)
                                   : (std::clamp)(innerW * 0.36f, 320.0f, 450.0f);
        const float chipW = (std::min)(availChipW, maxChipW);
        m.monitorChipRect = D2D1::RectF(rightCursor - chipW, pillTop, rightCursor, pillTop + pillH);
    }

    // 2. Main Body (headerBottom + 10 .. yBottom)
    const float bodyTop = m.headerRect.bottom + 10.0f;
    const float availH = (std::max)(320.0f, yBottom - bodyTop);
    constexpr float kColGap = 14.0f;

    // --- Sub-Tab 0: REVERSED 2-Column VOLT Studio Display (100% proportional from innerW & availH) ---
    {
        // LEFT COLUMN: VOLT Viewport Monitor (~486px on 1260x780), RIGHT COLUMN: 01/02/03 (~716px on 1260x780)
        const float leftW = std::floor((innerW - kColGap) * 0.405f);
        const float lx0 = x0;
        const float lx1 = lx0 + leftW;
        const float rx0 = lx1 + kColGap;
        const float rx1 = x1;

        m.previewCardRect = D2D1::RectF(lx0, bodyTop, lx1, yBottom);
        const float pInL = m.previewCardRect.left + 16.0f;
        const float pInR = m.previewCardRect.right - 16.0f;

        const float btnH = 42.0f;
        const float btnTop = m.previewCardRect.bottom - 16.0f - btnH;
        const float restoreW = std::floor((pInR - pInL - 10.0f) * 0.41f);
        m.restoreNativeBtnRect = D2D1::RectF(pInL, btnTop, pInL + restoreW, btnTop + btnH);
        m.applyModeBtnRect = D2D1::RectF(m.restoreNativeBtnRect.right + 10.0f, btnTop, pInR, btnTop + btnH);

        m.modeHintRect = D2D1::RectF(pInL, btnTop - 22.0f, pInR, btnTop - 4.0f);

        const float cmpH = (availH >= 520.0f) ? 74.0f : 66.0f;
        const float cmpBot = m.modeHintRect.top - 6.0f;
        m.compareStripRect = D2D1::RectF(pInL, cmpBot - cmpH, pInR, cmpBot);

        m.previewCanvasRect = D2D1::RectF(
            pInL,
            m.previewCardRect.top + 50.0f,
            pInR,
            (std::max)(m.previewCardRect.top + 130.0f, m.compareStripRect.top - 12.0f));

        // RIGHT COLUMN: 3 Numbered Vertical Cards (01, 02, 03), gap = 12px
        constexpr float kCardGap = 12.0f;
        const float hzCardH = (availH >= 530.0f) ? 136.0f : ((availH >= 460.0f) ? 128.0f : 114.0f);
        const float scalingCardH = (availH >= 530.0f) ? 132.0f : ((availH >= 460.0f) ? 124.0f : 112.0f);
        const float resCardH = (std::max)(140.0f, availH - hzCardH - scalingCardH - kCardGap * 2.0f);

        m.resCardRect = D2D1::RectF(rx0, bodyTop, rx1, bodyTop + resCardH);
        m.hzCardRect = D2D1::RectF(rx0, m.resCardRect.bottom + kCardGap, rx1, m.resCardRect.bottom + kCardGap + hzCardH);
        m.scalingCardRect = D2D1::RectF(rx0, m.hzCardRect.bottom + kCardGap, rx1, yBottom);

        // Card 01 Aspect Filter Pills (right-aligned cleanly inside resCardRect)
        const std::array<float, kAspectCount> aspectWidths = {54.0f, 44.0f, 40.0f, 50.0f, 46.0f};
        float totalAspectW = 0.0f;
        for (float w : aspectWidths) {
            totalAspectW += w;
        }
        totalAspectW += static_cast<float>(kAspectCount - 1) * 5.0f;
        float ax = m.resCardRect.right - 14.0f - totalAspectW;
        const float ay = m.resCardRect.top + 11.0f;
        for (int i = 0; i < kAspectCount; ++i) {
            m.aspectPillRects[static_cast<size_t>(i)] = D2D1::RectF(ax, ay, ax + aspectWidths[static_cast<size_t>(i)], ay + 24.0f);
            ax += aspectWidths[static_cast<size_t>(i)] + 5.0f;
        }

        // Card 01 Scrollable 3-column resolution grid (gains extra visible rows on 780px height!)
        constexpr float kScrollTrackW = 6.0f;
        m.resGridViewport = D2D1::RectF(
            m.resCardRect.left + 14.0f,
            m.resCardRect.top + 48.0f,
            m.resCardRect.right - 22.0f,
            m.resCardRect.bottom - 12.0f);

        m.resCellGapX = 8.0f;
        m.resCellGapY = 8.0f;
        const float gridW = (std::max)(180.0f, m.resGridViewport.right - m.resGridViewport.left);
        m.resCellW = std::floor((gridW - m.resCellGapX * 2.0f) / 3.0f);
        m.resCellH = (availH >= 530.0f) ? 42.0f : 38.0f;

        const size_t itemCount = filteredResIndices_.size();
        const size_t rowCount = (itemCount + 2) / 3;
        m.resContentH = (rowCount > 0)
                            ? (static_cast<float>(rowCount) * m.resCellH + static_cast<float>(rowCount - 1) * m.resCellGapY + 2.0f)
                            : 0.0f;
        const float viewH = (std::max)(1.0f, m.resGridViewport.bottom - m.resGridViewport.top);
        m.resMaxScroll = (std::max)(0.0f, m.resContentH - viewH);

        m.resScrollTrack = D2D1::RectF(
            m.resCardRect.right - 13.0f,
            m.resGridViewport.top + 2.0f,
            m.resCardRect.right - 13.0f + kScrollTrackW,
            m.resGridViewport.bottom - 2.0f);
        if (m.resMaxScroll > 0.5f) {
            const float trackH = (std::max)(20.0f, m.resScrollTrack.bottom - m.resScrollTrack.top);
            const float thumbRatio = (std::clamp)(viewH / (std::max)(viewH, m.resContentH), 0.18f, 1.0f);
            const float thumbH = (std::max)(24.0f, trackH * thumbRatio);
            const float scrollFrac = (std::clamp)(resScroll_.CurrentY() / m.resMaxScroll, 0.0f, 1.0f);
            const float thumbTop = m.resScrollTrack.top + (trackH - thumbH) * scrollFrac;
            m.resScrollThumb = D2D1::RectF(m.resScrollTrack.left, thumbTop, m.resScrollTrack.right, thumbTop + thumbH);
        }

        // Card 02: Refresh Rate Hz pills (ALL real hardware Hz min -> max, 1 roomy row up to 5 or 2 compact rows)
        if (const DisplayResolutionGroup* grp = SelectedResGroup()) {
            const size_t nHz = (std::min)(grp->refreshRates.size(), static_cast<size_t>(12));
            if (nHz > 0) {
                const float areaL = m.hzCardRect.left + 14.0f;
                const float areaR = m.hzCardRect.right - 14.0f;
                const float areaTop = m.hzCardRect.top + 48.0f;
                const float areaBot = m.hzCardRect.bottom - 12.0f;
                const float areaW = areaR - areaL;
                const float areaH = areaBot - areaTop;
                m.hzTwoRows = (nHz > 5);
                const size_t perRow = m.hzTwoRows ? ((nHz + 1) / 2) : nHz;
                const float gapX = 10.0f;
                const float gapY = 6.0f;
                const float idealPillW = (areaW - gapX * static_cast<float>(perRow - 1)) / static_cast<float>(perRow);
                const float maxSingleW = m.hzTwoRows ? 138.0f : 168.0f;
                const float hzPillW = (std::clamp)(std::floor(idealPillW), 78.0f, maxSingleW);
                const float hzPillH = m.hzTwoRows ? std::floor((areaH - gapY) * 0.5f) : (std::min)(68.0f, areaH);
                const float startY = m.hzTwoRows ? areaTop : (areaTop + (areaH - hzPillH) * 0.5f);

                m.hzPillRects.reserve(nHz);
                for (size_t i = 0; i < nHz; ++i) {
                    const size_t r = i / perRow;
                    const size_t c = i % perRow;
                    const float px = areaL + static_cast<float>(c) * (hzPillW + gapX);
                    const float py = startY + static_cast<float>(r) * (hzPillH + gapY);
                    m.hzPillRects.push_back(D2D1::RectF(px, py, (std::min)(areaR, px + hzPillW), py + hzPillH));
                }
            }
        }

        // Card 03: Co giãn (GPU Scaling) 3-segment toggle + description
        {
            const float segL = m.scalingCardRect.left + 14.0f;
            const float segR = m.scalingCardRect.right - 14.0f;
            const float segTop = m.scalingCardRect.top + 46.0f;
            const float segH = (availH >= 460.0f) ? 38.0f : 34.0f;
            const float segGap = 10.0f;
            const float segW = std::floor((segR - segL - segGap * 2.0f) / 3.0f);
            for (int i = 0; i < kScalingCount; ++i) {
                const float sx = segL + static_cast<float>(i) * (segW + segGap);
                m.scalingBtnRects[static_cast<size_t>(i)] = D2D1::RectF(sx, segTop, (i == kScalingCount - 1) ? segR : (sx + segW), segTop + segH);
            }
            m.scalingDescRect = D2D1::RectF(segL, segTop + segH + 8.0f, segR, m.scalingCardRect.bottom - 10.0f);
        }
    }

    // --- Sub-Tab 1: Màu sắc & Gamma (100% proportional from innerW & availH) ---
    {
        const float leftW = std::floor((innerW - kColGap) * 0.585f);
        const float lx0 = x0;
        const float lx1 = lx0 + leftW;
        const float rx0 = lx1 + kColGap;
        const float rx1 = x1;

        m.colorLeftCardRect = D2D1::RectF(lx0, bodyTop, lx1, yBottom);
        m.colorRightCardRect = D2D1::RectF(rx0, bodyTop, rx1, yBottom);

        const float cL = m.colorLeftCardRect.left + 18.0f;
        const float cR = m.colorLeftCardRect.right - 18.0f;

        const float btnH = 42.0f;
        const float btnTop = m.colorLeftCardRect.bottom - 16.0f - btnH;
        const float resetW = (std::clamp)(std::floor((cR - cL - 10.0f) * 0.30f), 156.0f, 196.0f);
        m.resetColorBtnRect = D2D1::RectF(cL, btnTop, cL + resetW, btnTop + btnH);
        m.saveColorBtnRect = D2D1::RectF(cL + resetW + 10.0f, btnTop, cR, btnTop + btnH);

        const float slidersTop = m.colorLeftCardRect.top + 52.0f;
        const float rowH = (std::clamp)(std::floor((availH - 230.0f) / 4.0f), 46.0f, 60.0f);
        const float trackOffsetY = (std::min)(rowH - 16.0f, 34.0f);
        for (int i = 0; i < kSliderCount; ++i) {
            const float ry = slidersTop + static_cast<float>(i) * rowH;
            m.sliderRowRects[static_cast<size_t>(i)] = D2D1::RectF(cL, ry, cR, ry + rowH - 2.0f);
            m.sliderTrackRects[static_cast<size_t>(i)] = D2D1::RectF(cL + 2.0f, ry + trackOffsetY, cR - 2.0f, ry + trackOffsetY + 6.0f);
        }

        const float previewTop = slidersTop + static_cast<float>(kSliderCount) * rowH + 10.0f;
        const float previewBot = btnTop - 14.0f;
        m.colorPreviewPanelRect = D2D1::RectF(cL, previewTop, cR, (std::max)(previewTop + 72.0f, previewBot));

        // Right Column: 02 Quick Presets + Anti-Blackout Safety Card
        const float rL = m.colorRightCardRect.left + 16.0f;
        const float rR = m.colorRightCardRect.right - 16.0f;
        const float safeH = (availH >= 520.0f) ? 80.0f : 72.0f;
        const float safeBot = m.colorRightCardRect.bottom - 16.0f;
        m.safetyNoteRect = D2D1::RectF(rL, safeBot - safeH, rR, safeBot);

        const float presetTop = m.colorRightCardRect.top + 52.0f;
        const float presetAvailH = (std::max)(200.0f, m.safetyNoteRect.top - 12.0f - presetTop);
        const float presetGap = (availH >= 530.0f) ? 12.0f : 9.0f;
        const float presetH = std::floor((presetAvailH - presetGap * static_cast<float>(kPresetCount - 1)) / static_cast<float>(kPresetCount));
        for (int i = 0; i < kPresetCount; ++i) {
            const float py = presetTop + static_cast<float>(i) * (presetH + presetGap);
            m.presetCardRects[static_cast<size_t>(i)] = D2D1::RectF(rL, py, rR, py + presetH);
        }
    }

    // --- Mandatory 15-Second Rollback Confirmation Modal (centered dynamically in bounds) ---
    {
        const float modalW = (std::min)(480.0f, innerW - 40.0f);
        const float modalH = (std::min)(214.0f, (yBottom - y0) - 32.0f);
        const float cx = (x0 + x1) * 0.5f;
        const float cy = (y0 + yBottom) * 0.5f;
        m.modalCardRect = D2D1::RectF(
            std::floor(cx - modalW * 0.5f),
            std::floor(cy - modalH * 0.5f),
            std::floor(cx + modalW * 0.5f),
            std::floor(cy + modalH * 0.5f));
        m.modalProgressRect = D2D1::RectF(
            m.modalCardRect.left + 22.0f,
            m.modalCardRect.top + 124.0f,
            m.modalCardRect.right - 22.0f,
            m.modalCardRect.top + 132.0f);

        const float btnH = 40.0f;
        const float btnTop = m.modalCardRect.bottom - 20.0f - btnH;
        const float innerModalW = (m.modalCardRect.right - m.modalCardRect.left) - 44.0f;
        const float halfW = std::floor((innerModalW - 12.0f) * 0.5f);
        m.modalRevertBtnRect = D2D1::RectF(m.modalCardRect.left + 22.0f, btnTop, m.modalCardRect.left + 22.0f + halfW, btnTop + btnH);
        m.modalKeepBtnRect = D2D1::RectF(m.modalRevertBtnRect.right + 12.0f, btnTop, m.modalCardRect.right - 22.0f, btnTop + btnH);
    }

    return m;
}

D2D1_RECT_F DisplayView::ComputeResItemRect(const LayoutMetrics& m, size_t filteredPos) const noexcept {
    const size_t row = filteredPos / 3;
    const size_t col = filteredPos % 3;
    const float x = m.resGridViewport.left + static_cast<float>(col) * (m.resCellW + m.resCellGapX);
    const float y = m.resGridViewport.top + static_cast<float>(row) * (m.resCellH + m.resCellGapY) - resScroll_.CurrentY();
    return D2D1::RectF(x, y, x + m.resCellW, y + m.resCellH);
}

DisplayView::HitResult DisplayView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (x < 0.0f || y < 0.0f) {
        return {};
    }

    // Modal overlay blocks all background interaction
    if (rollbackModalOpen_) {
        if (PtInRectF(x, y, m.modalKeepBtnRect)) {
            return {HitKind::ModalKeepBtn, 0};
        }
        if (PtInRectF(x, y, m.modalRevertBtnRect)) {
            return {HitKind::ModalRevertBtn, 0};
        }
        return {HitKind::ModalBackdrop, 0};
    }

    for (int i = 0; i < kSubTabCount; ++i) {
        if (PtInRectF(x, y, m.subTabRects[static_cast<size_t>(i)])) {
            return {HitKind::SubTab, i};
        }
    }
    if (PtInRectF(x, y, m.refreshBtnRect)) {
        return {HitKind::RefreshBtn, 0};
    }
    for (size_t i = 0; i < m.monitorPillRects.size(); ++i) {
        if (PtInRectF(x, y, m.monitorPillRects[i])) {
            return {HitKind::MonitorPill, static_cast<int>(i)};
        }
    }

    if (subTab_ == 0) {
        for (int i = 0; i < kAspectCount; ++i) {
            if (PtInRectF(x, y, m.aspectPillRects[static_cast<size_t>(i)])) {
                return {HitKind::AspectPill, i};
            }
        }
        if (m.resMaxScroll > 0.5f) {
            D2D1_RECT_F hitThumb = m.resScrollThumb;
            hitThumb.left -= 4.0f;
            hitThumb.right += 4.0f;
            if (PtInRectF(x, y, hitThumb)) {
                return {HitKind::ResScrollThumb, 0};
            }
            D2D1_RECT_F hitTrack = m.resScrollTrack;
            hitTrack.left -= 4.0f;
            hitTrack.right += 4.0f;
            if (PtInRectF(x, y, hitTrack)) {
                return {HitKind::ResScrollTrack, 0};
            }
        }
        if (PtInRectF(x, y, m.resGridViewport)) {
            for (size_t i = 0; i < filteredResIndices_.size(); ++i) {
                const D2D1_RECT_F cell = ComputeResItemRect(m, i);
                if (cell.bottom < m.resGridViewport.top || cell.top > m.resGridViewport.bottom) {
                    continue;
                }
                if (PtInRectF(x, y, cell)) {
                    return {HitKind::ResItem, static_cast<int>(i)};
                }
            }
        }
        for (size_t i = 0; i < m.hzPillRects.size(); ++i) {
            if (PtInRectF(x, y, m.hzPillRects[i])) {
                return {HitKind::HzPill, static_cast<int>(i)};
            }
        }
        for (int i = 0; i < kScalingCount; ++i) {
            if (PtInRectF(x, y, m.scalingBtnRects[static_cast<size_t>(i)])) {
                return {HitKind::ScalingBtn, i};
            }
        }
        if (PtInRectF(x, y, m.restoreNativeBtnRect)) {
            return {HitKind::RestoreNativeBtn, 0};
        }
        if (PtInRectF(x, y, m.applyModeBtnRect)) {
            return {HitKind::ApplyModeBtn, 0};
        }
    } else {
        for (int i = 0; i < kSliderCount; ++i) {
            D2D1_RECT_F hit = m.sliderTrackRects[static_cast<size_t>(i)];
            hit.left -= 8.0f;
            hit.right += 8.0f;
            hit.top -= 10.0f;
            hit.bottom += 10.0f;
            if (PtInRectF(x, y, hit)) {
                return {HitKind::ColorSlider, i};
            }
        }
        if (PtInRectF(x, y, m.resetColorBtnRect)) {
            return {HitKind::ResetColorBtn, 0};
        }
        if (PtInRectF(x, y, m.saveColorBtnRect)) {
            return {HitKind::SaveColorBtn, 0};
        }
        for (int i = 0; i < kPresetCount; ++i) {
            if (PtInRectF(x, y, m.presetCardRects[static_cast<size_t>(i)])) {
                return {HitKind::PresetCard, i};
            }
        }
    }

    return {};
}

float DisplayView::SliderValueToNorm(int sliderIdx) const noexcept {
    switch (sliderIdx) {
        case 0: return (std::clamp)((colorSettings_.gamma - 0.60f) / 1.00f, 0.0f, 1.0f);
        case 1: return (std::clamp)((colorSettings_.brightness + 30.0f) / 60.0f, 0.0f, 1.0f);
        case 2: return (std::clamp)((colorSettings_.contrast + 30.0f) / 60.0f, 0.0f, 1.0f);
        case 3: return (std::clamp)((colorSettings_.colorTemp + 40.0f) / 60.0f, 0.0f, 1.0f);
        default: return 0.5f;
    }
}

void DisplayView::UpdateSliderFromMouseX(int sliderIdx, float mouseX, const D2D1_RECT_F& trackRect) {
    const float w = (std::max)(1.0f, trackRect.right - trackRect.left);
    const float t = (std::clamp)((mouseX - trackRect.left) / w, 0.0f, 1.0f);
    switch (sliderIdx) {
        case 0: {
            const float raw = 0.60f + t * 1.00f;
            colorSettings_.gamma = std::round(raw * 50.0f) / 50.0f; // 0.02 steps
            break;
        }
        case 1:
            colorSettings_.brightness = std::round(-30.0f + t * 60.0f);
            break;
        case 2:
            colorSettings_.contrast = std::round(-30.0f + t * 60.0f);
            break;
        case 3:
            colorSettings_.colorTemp = std::round(-40.0f + t * 60.0f);
            break;
        default:
            break;
    }
    colorSettings_ = DisplayEngine::ClampColorSettings(colorSettings_);
    DetectMatchingPreset();
}

void DisplayView::DetectMatchingPreset() noexcept {
    colorSettings_.presetIndex = -1;
    for (int i = 0; i < kPresetCount; ++i) {
        if (ColorSettingsNearEqual(colorSettings_, DisplayEngine::GetPreset(i))) {
            colorSettings_.presetIndex = i;
            break;
        }
    }
}

void DisplayView::MaybeDispatchColorPreview(bool force) {
    if (!callbacks_.onPreviewColor) {
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (!force && hasLastPreviewSent_) {
        if (ColorSettingsNearEqual(colorSettings_, lastPreviewSent_)) {
            return;
        }
        if (now - lastPreviewTickMs_ < 16ULL) {
            return;
        }
    }
    lastPreviewTickMs_ = now;
    lastPreviewSent_ = colorSettings_;
    hasLastPreviewSent_ = true;
    callbacks_.onPreviewColor(ActiveDeviceName(), colorSettings_);
}

// ---------------------------------------------------------------------------
// Direct2D / DirectWrite Resource Caching & Disposal
// ---------------------------------------------------------------------------

void DisplayView::EnsureResources(ID2D1RenderTarget* rt, IDWriteFactory* dw, ID2D1Factory* factory) noexcept {
    if (rt && cachedRt_ != rt) {
        ReleaseDeviceResources();
        cachedRt_ = rt;
    }
    if (rt) {
        if (!brSolid_) {
            rt->CreateSolidColorBrush(Theme::TEXT_PRIMARY, &brSolid_);
        }
        if (!brCardBg_) {
            brCardBg_ = CreateVertGradBrush(rt, Theme::BG_CARD_TOP, Theme::BG_CARD_BOTTOM);
        }
        if (!brCardActiveBg_) {
            brCardActiveBg_ = CreateVertGradBrush(rt, Theme::CARD_ON_TOP, Theme::CARD_ON_BOT);
        }
        if (!brPrimaryBtn_) {
            brPrimaryBtn_ = CreateVertGradBrush(rt, Theme::BTN_PRIMARY_TOP, Theme::BTN_PRIMARY_BOTTOM);
        }
        if (!brPrimaryBtnHover_) {
            brPrimaryBtnHover_ = CreateVertGradBrush(rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
        }
        if (!brPrimaryBtnPressed_) {
            brPrimaryBtnPressed_ = CreateVertGradBrush(rt, Theme::BTN_PRIMARY_PRESSED_TOP, Theme::BTN_PRIMARY_PRESSED_BOTTOM);
        }
    }

    if (factory && cachedFactory_ != factory) {
        SafeRelease(strokeRound_);
        SafeRelease(strokeDash_);
        cachedFactory_ = factory;
    }
    if (factory) {
        if (!strokeRound_) {
            const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
                D2D1_CAP_STYLE_ROUND,
                D2D1_CAP_STYLE_ROUND,
                D2D1_CAP_STYLE_ROUND,
                D2D1_LINE_JOIN_ROUND);
            factory->CreateStrokeStyle(props, nullptr, 0, &strokeRound_);
        }
        if (!strokeDash_) {
            const float dashes[2] = {3.0f, 3.0f};
            const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
                D2D1_CAP_STYLE_ROUND,
                D2D1_CAP_STYLE_ROUND,
                D2D1_CAP_STYLE_ROUND,
                D2D1_LINE_JOIN_ROUND,
                10.0f,
                D2D1_DASH_STYLE_CUSTOM,
                0.0f);
            factory->CreateStrokeStyle(props, dashes, 2, &strokeDash_);
        }
    }

    if (dw && cachedDw_ != dw) {
        SafeRelease(fmtPageTitle_);
        SafeRelease(fmtSubTab_);
        SafeRelease(fmtModuleNum_);
        SafeRelease(fmtCardTitle_);
        SafeRelease(fmtBody_);
        SafeRelease(fmtBodySemi_);
        SafeRelease(fmtSmall_);
        SafeRelease(fmtSmallSemi_);
        SafeRelease(fmtBadge_);
        SafeRelease(fmtMetric_);
        SafeRelease(fmtHzBig_);
        SafeRelease(fmtModalTitle_);
        SafeRelease(ellipsisTrim_);
        cachedDw_ = dw;
    }
    if (dw) {
        if (!fmtBody_) {
            fmtBody_ = CreateTextFmt(dw, Theme::FONT_SIZE_BODY, DWRITE_FONT_WEIGHT_REGULAR);
        }
        if (!ellipsisTrim_ && fmtBody_) {
            dw->CreateEllipsisTrimmingSign(fmtBody_, &ellipsisTrim_);
            if (ellipsisTrim_) {
                DWRITE_TRIMMING trim{};
                trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
                fmtBody_->SetTrimming(&trim, ellipsisTrim_);
            }
        }
        if (!fmtPageTitle_) {
            fmtPageTitle_ = CreateTextFmt(dw, Theme::FONT_SIZE_TITLE, DWRITE_FONT_WEIGHT_BOLD, ellipsisTrim_);
        }
        if (!fmtSubTab_) {
            fmtSubTab_ = CreateTextFmt(dw, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, ellipsisTrim_);
        }
        if (!fmtModuleNum_) {
            fmtModuleNum_ = CreateTextFmt(dw, 11.5f, DWRITE_FONT_WEIGHT_BOLD, ellipsisTrim_);
        }
        if (!fmtCardTitle_) {
            fmtCardTitle_ = CreateTextFmt(dw, 14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, ellipsisTrim_);
        }
        if (!fmtBodySemi_) {
            fmtBodySemi_ = CreateTextFmt(dw, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, ellipsisTrim_);
        }
        if (!fmtSmall_) {
            fmtSmall_ = CreateTextFmt(dw, 12.0f, DWRITE_FONT_WEIGHT_REGULAR, ellipsisTrim_);
        }
        if (!fmtSmallSemi_) {
            fmtSmallSemi_ = CreateTextFmt(dw, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, ellipsisTrim_);
        }
        if (!fmtBadge_) {
            fmtBadge_ = CreateTextFmt(dw, 11.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, ellipsisTrim_);
        }
        if (!fmtMetric_) {
            fmtMetric_ = CreateTextFmt(dw, 14.0f, DWRITE_FONT_WEIGHT_BOLD, ellipsisTrim_);
        }
        if (!fmtHzBig_) {
            fmtHzBig_ = CreateTextFmt(dw, 16.0f, DWRITE_FONT_WEIGHT_BOLD, ellipsisTrim_);
        }
        if (!fmtModalTitle_) {
            fmtModalTitle_ = CreateTextFmt(dw, 16.5f, DWRITE_FONT_WEIGHT_BOLD, ellipsisTrim_);
        }
    }
}

void DisplayView::ReleaseDeviceResources() noexcept {
    cachedRt_ = nullptr;
    SafeRelease(brSolid_);
    SafeRelease(brCardBg_);
    SafeRelease(brCardActiveBg_);
    SafeRelease(brPrimaryBtn_);
    SafeRelease(brPrimaryBtnHover_);
    SafeRelease(brPrimaryBtnPressed_);
}

void DisplayView::ReleaseIndependentResources() noexcept {
    cachedFactory_ = nullptr;
    SafeRelease(strokeRound_);
    SafeRelease(strokeDash_);

    cachedDw_ = nullptr;
    SafeRelease(fmtPageTitle_);
    SafeRelease(fmtSubTab_);
    SafeRelease(fmtModuleNum_);
    SafeRelease(fmtCardTitle_);
    SafeRelease(fmtBody_);
    SafeRelease(fmtBodySemi_);
    SafeRelease(fmtSmall_);
    SafeRelease(fmtSmallSemi_);
    SafeRelease(fmtBadge_);
    SafeRelease(fmtMetric_);
    SafeRelease(fmtHzBig_);
    SafeRelease(fmtModalTitle_);
    SafeRelease(ellipsisTrim_);
}

void DisplayView::DiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
}

void DisplayView::OnDiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
}

// ---------------------------------------------------------------------------
// Aero-Tech Drawing Helpers (100% Theme:: tokens, ZERO PushLayer)
// ---------------------------------------------------------------------------

void DisplayView::FillRR(ID2D1RenderTarget* rt,
                         const D2D1_RECT_F& r,
                         float rad,
                         const D2D1_COLOR_F& col,
                         float alpha) const noexcept {
    if (!rt || !brSolid_ || r.right <= r.left || r.bottom <= r.top) {
        return;
    }
    const D2D1_COLOR_F eff = Theme::WithAlpha(col, col.a * alpha);
    if (eff.a <= 0.001f) {
        return;
    }
    brSolid_->SetColor(eff);
    rt->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), brSolid_);
}

void DisplayView::DrawRR(ID2D1RenderTarget* rt,
                         const D2D1_RECT_F& r,
                         float rad,
                         const D2D1_COLOR_F& col,
                         float alpha,
                         float strokeW) const noexcept {
    if (!rt || !brSolid_ || r.right <= r.left || r.bottom <= r.top || strokeW <= 0.0f) {
        return;
    }
    const D2D1_COLOR_F eff = Theme::WithAlpha(col, col.a * alpha);
    if (eff.a <= 0.001f) {
        return;
    }
    const float half = strokeW * 0.5f;
    const D2D1_RECT_F inset = D2D1::RectF(r.left + half, r.top + half, r.right - half, r.bottom - half);
    if (inset.right <= inset.left || inset.bottom <= inset.top) {
        return;
    }
    const float radAdj = (std::max)(0.0f, rad - half);
    brSolid_->SetColor(eff);
    rt->DrawRoundedRectangle(D2D1::RoundedRect(inset, radAdj, radAdj), brSolid_, strokeW);
}

void DisplayView::DrawCard(ID2D1RenderTarget* rt,
                           const D2D1_RECT_F& r,
                           float rad,
                           float alpha,
                           bool highlighted) const noexcept {
    if (!rt || r.right <= r.left || r.bottom <= r.top) {
        return;
    }
    ID2D1LinearGradientBrush* grad = highlighted ? brCardActiveBg_ : brCardBg_;
    if (grad) {
        grad->SetStartPoint(D2D1::Point2F(r.left, r.top));
        grad->SetEndPoint(D2D1::Point2F(r.left, r.bottom));
        grad->SetOpacity(alpha);
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), grad);
    } else {
        FillRR(rt, r, rad, highlighted ? Theme::CARD_ON_TOP : Theme::BG_CARD_TOP, alpha);
    }
    DrawRR(rt, r, rad, highlighted ? Theme::CARD_ON_BORDER : Theme::BORDER_DEFAULT, alpha, 1.0f);
}

void DisplayView::DrawTechBrackets(ID2D1RenderTarget* rt,
                                   const D2D1_RECT_F& r,
                                   bool active,
                                   float alpha) const noexcept {
    if (!rt || !brSolid_) {
        return;
    }
    constexpr float kInset = 6.0f;
    constexpr float kArm = 10.0f;
    const float l = r.left + kInset;
    const float t = r.top + kInset;
    const float ri = r.right - kInset;
    const float b = r.bottom - kInset;
    if (ri <= l + kArm * 2.0f || b <= t + kArm * 2.0f) {
        return;
    }
    const D2D1_COLOR_F col = active ? Theme::TECH_BRACKET_ACTIVE : Theme::TECH_BRACKET_IDLE;
    brSolid_->SetColor(Theme::WithAlpha(col, col.a * alpha));

    // Top-left
    rt->DrawLine(D2D1::Point2F(l, t + kArm), D2D1::Point2F(l, t), brSolid_, 1.25f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(l, t), D2D1::Point2F(l + kArm, t), brSolid_, 1.25f, strokeRound_);
    // Top-right
    rt->DrawLine(D2D1::Point2F(ri - kArm, t), D2D1::Point2F(ri, t), brSolid_, 1.25f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(ri, t), D2D1::Point2F(ri, t + kArm), brSolid_, 1.25f, strokeRound_);
    // Bottom-left
    rt->DrawLine(D2D1::Point2F(l, b - kArm), D2D1::Point2F(l, b), brSolid_, 1.25f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(l, b), D2D1::Point2F(l + kArm, b), brSolid_, 1.25f, strokeRound_);
    // Bottom-right
    rt->DrawLine(D2D1::Point2F(ri - kArm, b), D2D1::Point2F(ri, b), brSolid_, 1.25f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(ri, b), D2D1::Point2F(ri, b - kArm), brSolid_, 1.25f, strokeRound_);
}

void DisplayView::DrawActiveVerticalBar(ID2D1RenderTarget* rt,
                                        const D2D1_RECT_F& r,
                                        float alpha) const noexcept {
    if (!rt || r.bottom <= r.top + 12.0f) {
        return;
    }
    const D2D1_RECT_F bar = D2D1::RectF(r.left + 4.0f, r.top + 6.0f, r.left + 7.0f, r.bottom - 6.0f);
    FillRR(rt, bar, 1.5f, Theme::VERTICAL_BAR_ACTIVE, alpha);
}

void DisplayView::DrawModuleHeader(ID2D1RenderTarget* rt,
                                   float x,
                                   float y,
                                   float maxRight,
                                   std::wstring_view numStr,
                                   std::wstring_view titleStr,
                                   float alpha) const noexcept {
    const D2D1_RECT_F numPill = D2D1::RectF(x, y + 3.0f, x + 26.0f, y + 23.0f);
    FillRR(rt, numPill, 6.0f, Theme::BG_SURFACE_SUBTLE, alpha);
    DrawTextStr(rt, numStr, fmtModuleNum_, numPill, Theme::MODULE_NUM_TEXT, alpha,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    DrawTextStr(rt, titleStr, fmtCardTitle_,
                D2D1::RectF(numPill.right + 8.0f, y, maxRight, y + 26.0f),
                Theme::TEXT_PRIMARY, alpha);
}

void DisplayView::DrawPrimaryBtn(ID2D1RenderTarget* rt,
                                 const D2D1_RECT_F& r,
                                 std::wstring_view text,
                                 bool hovered,
                                 bool pressed,
                                 bool disabled,
                                 float alpha) const noexcept {
    const float effAlpha = disabled ? (alpha * 0.48f) : alpha;
    ID2D1LinearGradientBrush* grad = brPrimaryBtn_;
    if (!disabled) {
        if (pressed && brPrimaryBtnPressed_) {
            grad = brPrimaryBtnPressed_;
        } else if (hovered && brPrimaryBtnHover_) {
            grad = brPrimaryBtnHover_;
        }
    }
    if (grad) {
        grad->SetStartPoint(D2D1::Point2F(r.left, r.top));
        grad->SetEndPoint(D2D1::Point2F(r.left, r.bottom));
        grad->SetOpacity(effAlpha);
        rt->FillRoundedRectangle(D2D1::RoundedRect(r, Theme::RADIUS_PRIMARY_BTN, Theme::RADIUS_PRIMARY_BTN), grad);
    } else {
        FillRR(rt, r, Theme::RADIUS_PRIMARY_BTN, Theme::ACCENT_PRIMARY, effAlpha);
    }
    DrawTextStr(rt, text, fmtBodySemi_, r, Theme::TEXT_ON_ACCENT, effAlpha,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
}

void DisplayView::DrawSecondaryBtn(ID2D1RenderTarget* rt,
                                   const D2D1_RECT_F& r,
                                   std::wstring_view text,
                                   bool hovered,
                                   bool pressed,
                                   bool disabled,
                                   float alpha) const noexcept {
    const float effAlpha = disabled ? (alpha * 0.50f) : alpha;
    const D2D1_COLOR_F bg = (!disabled && pressed)
                                ? Theme::ACCENT_SOFT_BG
                                : ((!disabled && hovered) ? Theme::BTN_SEC_HOVER_BG : Theme::BTN_SEC_BG);
    const D2D1_COLOR_F bd = (!disabled && (hovered || pressed)) ? Theme::BORDER_ACTIVE : Theme::BTN_SEC_BORDER;
    FillRR(rt, r, Theme::RADIUS_PRIMARY_BTN, bg, effAlpha);
    DrawRR(rt, r, Theme::RADIUS_PRIMARY_BTN, bd, effAlpha, 1.0f);
    DrawTextStr(rt, text, fmtBodySemi_, r, Theme::BTN_SEC_TEXT, effAlpha,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
}

void DisplayView::DrawTextStr(ID2D1RenderTarget* rt,
                              std::wstring_view text,
                              IDWriteTextFormat* fmt,
                              const D2D1_RECT_F& rect,
                              const D2D1_COLOR_F& col,
                              float alpha,
                              DWRITE_TEXT_ALIGNMENT hAlign,
                              DWRITE_PARAGRAPH_ALIGNMENT vAlign,
                              bool wordWrap) const noexcept {
    if (!rt || !brSolid_ || !fmt || text.empty() || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const D2D1_COLOR_F eff = Theme::WithAlpha(col, col.a * alpha);
    if (eff.a <= 0.001f) {
        return;
    }

    if (cachedDw_) {
        ComScoped<IDWriteTextLayout> layout;
        const HRESULT hr = cachedDw_->CreateTextLayout(
            text.data(),
            static_cast<UINT32>(text.size()),
            fmt,
            rect.right - rect.left,
            rect.bottom - rect.top,
            &layout.ptr);
        if (SUCCEEDED(hr) && layout.ptr) {
            layout.ptr->SetTextAlignment(hAlign);
            layout.ptr->SetParagraphAlignment(vAlign);
            layout.ptr->SetWordWrapping(wordWrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
            draw::ApplyEllipsisTrimming(cachedDw_, layout.ptr);
            brSolid_->SetColor(eff);
            rt->DrawTextLayout(
                D2D1::Point2F(rect.left, rect.top),
                layout.ptr,
                brSolid_,
                D2D1_DRAW_TEXT_OPTIONS_CLIP);
            return;
        }
    }

    const DWRITE_TEXT_ALIGNMENT prevH = fmt->GetTextAlignment();
    const DWRITE_PARAGRAPH_ALIGNMENT prevV = fmt->GetParagraphAlignment();
    const DWRITE_WORD_WRAPPING prevW = fmt->GetWordWrapping();

    fmt->SetTextAlignment(hAlign);
    fmt->SetParagraphAlignment(vAlign);
    fmt->SetWordWrapping(wordWrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);

    brSolid_->SetColor(eff);
    rt->DrawText(
        text.data(),
        static_cast<UINT32>(text.size()),
        fmt,
        rect,
        brSolid_,
        D2D1_DRAW_TEXT_OPTIONS_CLIP);

    fmt->SetTextAlignment(prevH);
    fmt->SetParagraphAlignment(prevV);
    fmt->SetWordWrapping(prevW);
}

// ---------------------------------------------------------------------------
// Crisp Vector Icons (1.65px round cap/join — ZERO lightning icons)
// ---------------------------------------------------------------------------

void DisplayView::DrawMonitorIcon(ID2D1RenderTarget* rt,
                                  float cx,
                                  float cy,
                                  float size,
                                  const D2D1_COLOR_F& col,
                                  float alpha) const noexcept {
    if (!rt || !brSolid_) {
        return;
    }
    brSolid_->SetColor(Theme::WithAlpha(col, col.a * alpha));
    const float hw = size * 0.50f;
    const float hh = size * 0.34f;
    const D2D1_RECT_F screen = D2D1::RectF(cx - hw, cy - hh - size * 0.08f, cx + hw, cy + hh - size * 0.08f);
    rt->DrawRoundedRectangle(D2D1::RoundedRect(screen, 2.2f, 2.2f), brSolid_, 1.65f, strokeRound_);
    const float neckTop = screen.bottom;
    const float baseY = cy + size * 0.44f;
    rt->DrawLine(D2D1::Point2F(cx, neckTop), D2D1::Point2F(cx, baseY), brSolid_, 1.65f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(cx - size * 0.24f, baseY), D2D1::Point2F(cx + size * 0.24f, baseY), brSolid_, 1.65f, strokeRound_);
}

void DisplayView::DrawRefreshIcon(ID2D1RenderTarget* rt,
                                  float cx,
                                  float cy,
                                  float size,
                                  const D2D1_COLOR_F& col,
                                  float alpha) const noexcept {
    if (!rt || !brSolid_) {
        return;
    }
    brSolid_->SetColor(Theme::WithAlpha(col, col.a * alpha));
    const float r = size * 0.36f;
    constexpr int kSegs = 14;
    const float startRad = -0.35f * kPi;
    const float sweepRad = 1.55f * kPi;
    D2D1_POINT_2F prev = D2D1::Point2F(cx + r * std::cos(startRad), cy + r * std::sin(startRad));
    for (int i = 1; i <= kSegs; ++i) {
        const float ang = startRad + sweepRad * (static_cast<float>(i) / static_cast<float>(kSegs));
        const D2D1_POINT_2F pt = D2D1::Point2F(cx + r * std::cos(ang), cy + r * std::sin(ang));
        rt->DrawLine(prev, pt, brSolid_, 1.55f, strokeRound_);
        prev = pt;
    }
    const D2D1_POINT_2F tip = D2D1::Point2F(cx + r * std::cos(startRad), cy + r * std::sin(startRad));
    rt->DrawLine(tip, D2D1::Point2F(tip.x - 3.6f, tip.y - 0.6f), brSolid_, 1.55f, strokeRound_);
    rt->DrawLine(tip, D2D1::Point2F(tip.x - 0.5f, tip.y + 3.6f), brSolid_, 1.55f, strokeRound_);
}

void DisplayView::DrawSlidersIcon(ID2D1RenderTarget* rt,
                                  float cx,
                                  float cy,
                                  float size,
                                  const D2D1_COLOR_F& col,
                                  float alpha) const noexcept {
    if (!rt || !brSolid_) {
        return;
    }
    brSolid_->SetColor(Theme::WithAlpha(col, col.a * alpha));
    const float hw = size * 0.44f;
    const float dy = size * 0.28f;
    const float knobOffsets[3] = {-hw * 0.35f, hw * 0.35f, -hw * 0.10f};
    for (int i = 0; i < 3; ++i) {
        const float y = cy + static_cast<float>(i - 1) * dy;
        rt->DrawLine(D2D1::Point2F(cx - hw, y), D2D1::Point2F(cx + hw, y), brSolid_, 1.5f, strokeRound_);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + knobOffsets[i], y), 2.3f, 2.3f), brSolid_);
    }
}

void DisplayView::DrawShieldCheckIcon(ID2D1RenderTarget* rt,
                                      float cx,
                                      float cy,
                                      float size,
                                      const D2D1_COLOR_F& col,
                                      float alpha) const noexcept {
    if (!rt || !brSolid_) {
        return;
    }
    brSolid_->SetColor(Theme::WithAlpha(col, col.a * alpha));
    const float hw = size * 0.38f;
    const float top = cy - size * 0.44f;
    const float mid = cy + size * 0.02f;
    const float bot = cy + size * 0.46f;
    rt->DrawLine(D2D1::Point2F(cx, top), D2D1::Point2F(cx + hw, top + size * 0.14f), brSolid_, 1.6f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(cx + hw, top + size * 0.14f), D2D1::Point2F(cx + hw * 0.85f, mid), brSolid_, 1.6f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(cx + hw * 0.85f, mid), D2D1::Point2F(cx, bot), brSolid_, 1.6f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(cx, bot), D2D1::Point2F(cx - hw * 0.85f, mid), brSolid_, 1.6f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(cx - hw * 0.85f, mid), D2D1::Point2F(cx - hw, top + size * 0.14f), brSolid_, 1.6f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(cx - hw, top + size * 0.14f), D2D1::Point2F(cx, top), brSolid_, 1.6f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(cx - size * 0.16f, cy + size * 0.02f), D2D1::Point2F(cx - size * 0.03f, cy + size * 0.16f), brSolid_, 1.6f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(cx - size * 0.03f, cy + size * 0.16f), D2D1::Point2F(cx + size * 0.19f, cy - size * 0.10f), brSolid_, 1.6f, strokeRound_);
}

void DisplayView::DrawRightArrowIcon(ID2D1RenderTarget* rt,
                                     float cx,
                                     float cy,
                                     float size,
                                     const D2D1_COLOR_F& col,
                                     float alpha) const noexcept {
    if (!rt || !brSolid_) {
        return;
    }
    brSolid_->SetColor(Theme::WithAlpha(col, col.a * alpha));
    const float hw = size * 0.42f;
    const float head = size * 0.28f;
    rt->DrawLine(D2D1::Point2F(cx - hw, cy), D2D1::Point2F(cx + hw, cy), brSolid_, 1.7f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(cx + hw - head, cy - head), D2D1::Point2F(cx + hw, cy), brSolid_, 1.7f, strokeRound_);
    rt->DrawLine(D2D1::Point2F(cx + hw - head, cy + head), D2D1::Point2F(cx + hw, cy), brSolid_, 1.7f, strokeRound_);
}

// ---------------------------------------------------------------------------
// Section Renderers — VOLT Studio Display (Aero-Tech Ice-White / Sky-Blue)
// ---------------------------------------------------------------------------

void DisplayView::RenderUnifiedHeader(ID2D1RenderTarget* rt, const LayoutMetrics& m, float alpha) const {
    // Left: Page Title "Màn hình" (20px Bold)
    DrawTextStr(rt, L"Màn hình", fmtPageTitle_, m.titleRect, Theme::HEADER_TITLE_DEEP, alpha);

    // 2 Crisp Sub-Tab Pills: "Hiển thị & Tần số" | "Màu sắc & Gamma"
    const std::array<std::wstring_view, kSubTabCount> labels = {
        L"Hiển thị & Tần số",
        L"Màu sắc & Gamma"
    };
    for (int i = 0; i < kSubTabCount; ++i) {
        const D2D1_RECT_F& r = m.subTabRects[static_cast<size_t>(i)];
        const bool active = (subTab_ == i);
        const bool hovered = (hover_.kind == HitKind::SubTab && hover_.index == i);

        if (active) {
            FillRR(rt, r, 10.0f, Theme::ACCENT_SOFT_BG, alpha);
            DrawRR(rt, r, 10.0f, Theme::SEG_ACTIVE_BORDER, alpha, 1.0f);
            const D2D1_RECT_F accentBar = D2D1::RectF(r.left + 16.0f, r.bottom - 2.6f, r.right - 16.0f, r.bottom);
            FillRR(rt, accentBar, 1.3f, Theme::VERTICAL_BAR_ACTIVE, alpha);
        } else if (hovered) {
            FillRR(rt, r, 10.0f, Theme::BG_SURFACE_HOVER, alpha);
            DrawRR(rt, r, 10.0f, Theme::BORDER_DEFAULT, alpha, 1.0f);
        } else {
            FillRR(rt, r, 10.0f, Theme::BG_CARD_TOP, alpha * 0.80f);
            DrawRR(rt, r, 10.0f, Theme::BORDER_DEFAULT, alpha * 0.90f, 1.0f);
        }

        const D2D1_COLOR_F iconCol = active ? Theme::VERTICAL_BAR_ACTIVE : Theme::TEXT_SECONDARY;
        if (i == 0) {
            DrawMonitorIcon(rt, r.left + 18.0f, (r.top + r.bottom) * 0.5f, 14.0f, iconCol, alpha);
        } else {
            DrawSlidersIcon(rt, r.left + 18.0f, (r.top + r.bottom) * 0.5f, 14.0f, iconCol, alpha);
        }

        DrawTextStr(rt, labels[static_cast<size_t>(i)], fmtSubTab_,
                    D2D1::RectF(r.left + 31.0f, r.top, r.right - 8.0f, r.bottom),
                    active ? Theme::ACCENT_TEXT : Theme::TEXT_SECONDARY, alpha,
                    DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }

    // Right: Compact Monitor Hardware Chip (strictly clamped inside x <= bounds.right - 20)
    const DisplayMonitorInfo* mon = ActiveMonitor();
    if (m.monitorChipRect.right > m.monitorChipRect.left + 40.0f) {
        const D2D1_RECT_F& cr = m.monitorChipRect;
        FillRR(rt, cr, 10.0f, Theme::BG_CARD_TOP, alpha * 0.92f);
        DrawRR(rt, cr, 10.0f, Theme::BORDER_DEFAULT, alpha, 1.0f);

        DrawMonitorIcon(rt, cr.left + 16.0f, (cr.top + cr.bottom) * 0.5f, 14.0f, Theme::ICON_STROKE, alpha);

        std::wstring chipText;
        if (mon) {
            const std::wstring name = mon->friendlyName.empty() ? mon->deviceName : mon->friendlyName;
            chipText = name + L" • " + std::to_wstring(mon->currentW) + L"×" +
                       std::to_wstring(mon->currentH) + L" @ " + std::to_wstring(mon->currentHz) + L"Hz";
            if (!mon->gpuName.empty() && mon->gpuName != name && (cr.right - cr.left) >= 300.0f) {
                chipText += L" • " + mon->gpuName;
            }
        } else {
            chipText = busy_ ? L"Đang đọc thông số màn hình..." : L"Chưa phát hiện màn hình";
        }

        const float textR = (mon && mon->isPrimary && (cr.right - cr.left) >= 240.0f) ? (cr.right - 20.0f) : (cr.right - 10.0f);
        DrawTextStr(rt, chipText, fmtSmallSemi_,
                    D2D1::RectF(cr.left + 29.0f, cr.top, textR, cr.bottom),
                    Theme::TEXT_PRIMARY, alpha);

        if (mon && mon->isPrimary && brSolid_ && (cr.right - cr.left) >= 240.0f) {
            brSolid_->SetColor(Theme::WithAlpha(Theme::TURBO_DOT_ACTIVE, alpha));
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cr.right - 11.0f, (cr.top + cr.bottom) * 0.5f), 3.2f, 3.2f), brSolid_);
        }
    }

    // Multi-monitor switcher pills ("Màn 1", "Màn 2"...) when > 1 display connected
    for (size_t i = 0; i < m.monitorPillRects.size(); ++i) {
        const D2D1_RECT_F& pr = m.monitorPillRects[i];
        const bool active = (static_cast<int>(i) == selectedMonitorIdx_);
        const bool hovered = (hover_.kind == HitKind::MonitorPill && hover_.index == static_cast<int>(i));
        const D2D1_COLOR_F bg = active ? Theme::VERTICAL_BAR_ACTIVE : (hovered ? Theme::BTN_SEC_HOVER_BG : Theme::BG_CARD_TOP);
        const D2D1_COLOR_F bd = active ? Theme::VERTICAL_BAR_ACTIVE : (hovered ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);
        const D2D1_COLOR_F fg = active ? Theme::TEXT_ON_ACCENT : Theme::BTN_SEC_TEXT;
        FillRR(rt, pr, 9.0f, bg, alpha);
        DrawRR(rt, pr, 9.0f, bd, alpha, 1.0f);
        DrawTextStr(rt, L"Màn " + std::to_wstring(i + 1), fmtSmallSemi_, pr, fg, alpha,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }

    // Rightmost: "Làm mới" button
    const bool refHover = (hover_.kind == HitKind::RefreshBtn);
    const bool refPress = (pressed_.kind == HitKind::RefreshBtn);
    const D2D1_RECT_F& rr = m.refreshBtnRect;
    const D2D1_COLOR_F refBg = refPress ? Theme::ACCENT_SOFT_BG : (refHover ? Theme::BTN_SEC_HOVER_BG : Theme::BG_CARD_TOP);
    const D2D1_COLOR_F refBd = (refHover || refPress) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT;
    FillRR(rt, rr, 10.0f, refBg, alpha);
    DrawRR(rt, rr, 10.0f, refBd, alpha, 1.0f);
    DrawRefreshIcon(rt, rr.left + 18.0f, (rr.top + rr.bottom) * 0.5f, 13.5f, Theme::ICON_STROKE, alpha);
    DrawTextStr(rt, busy_ ? L"Đang tải..." : L"Làm mới", fmtSmallSemi_,
                D2D1::RectF(rr.left + 30.0f, rr.top, rr.right - 8.0f, rr.bottom),
                Theme::TURBO_REFRESH_TEXT, alpha);
}

void DisplayView::RenderViewportMonitorCard(ID2D1RenderTarget* rt, const LayoutMetrics& m, float alpha) const {
    const DisplayMonitorInfo* mon = ActiveMonitor();
    const bool hasDiff = HasPendingModeChange();

    DrawCard(rt, m.previewCardRect, Theme::RADIUS_CARD, alpha, false);
    DrawTechBrackets(rt, m.previewCardRect, hasDiff, alpha);

    // Header: "Sora Viewport Monitor" left | "Native W×H" pill right
    DrawTextStr(rt, L"Sora Viewport Monitor", fmtCardTitle_,
                D2D1::RectF(m.previewCardRect.left + 18.0f, m.previewCardRect.top + 13.0f, m.previewCardRect.right - 140.0f, m.previewCardRect.top + 37.0f),
                Theme::TEXT_PRIMARY, alpha);

    const std::wstring nativeStr = mon
                                       ? (L"Native " + std::to_wstring(mon->nativeW) + L"×" + std::to_wstring(mon->nativeH))
                                       : L"Chưa có tín hiệu";
    const D2D1_RECT_F nativePill = D2D1::RectF(
        m.previewCardRect.right - 134.0f,
        m.previewCardRect.top + 14.0f,
        m.previewCardRect.right - 16.0f,
        m.previewCardRect.top + 36.0f);
    FillRR(rt, nativePill, 7.0f, Theme::HEADER_PILL_BG, alpha);
    DrawRR(rt, nativePill, 7.0f, Theme::HEADER_PILL_BORDER, alpha, 1.0f);
    DrawTextStr(rt, nativeStr, fmtBadge_, nativePill, Theme::HEADER_PILL_TEXT, alpha,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    if (brSolid_) {
        brSolid_->SetColor(Theme::WithAlpha(Theme::DIVIDER_SOFT, alpha));
        rt->DrawLine(D2D1::Point2F(m.previewCardRect.left + 16.0f, m.previewCardRect.top + 43.0f),
                     D2D1::Point2F(m.previewCardRect.right - 16.0f, m.previewCardRect.top + 43.0f),
                     brSolid_, 1.0f);
    }

    // Blueprint Dot Grid Canvas
    RenderBlueprintPreviewCanvas(rt, m, alpha);

    // 1-Row Arrow Comparison Strip (Hiện tại -> Mới)
    {
        const D2D1_RECT_F& sr = m.compareStripRect;
        FillRR(rt, sr, 11.0f, hasDiff ? Theme::POWER_SEL_BG : Theme::BG_CARD_TINT, alpha);
        DrawRR(rt, sr, 11.0f, hasDiff ? Theme::CARD_ON_BORDER : Theme::BORDER_DEFAULT, alpha, hasDiff ? 1.25f : 1.0f);

        const float midX = (sr.left + sr.right) * 0.5f;
        const float midY = (sr.top + sr.bottom) * 0.5f;
        const float arrowZoneHalf = 18.0f;

        const D2D1_RECT_F leftBox = D2D1::RectF(sr.left + 12.0f, sr.top + 6.0f, midX - arrowZoneHalf, sr.bottom - 6.0f);
        const D2D1_RECT_F rightBox = D2D1::RectF(midX + arrowZoneHalf, sr.top + 6.0f, sr.right - 12.0f, sr.bottom - 6.0f);

        // Left: Hiện tại
        DrawTextStr(rt, L"HIỆN TẠI", fmtBadge_,
                    D2D1::RectF(leftBox.left, leftBox.top + 1.0f, leftBox.right, leftBox.top + 16.0f),
                    Theme::TEXT_MUTED, alpha);
        const std::wstring curMain = mon
                                         ? (std::to_wstring(mon->currentW) + L"×" + std::to_wstring(mon->currentH))
                                         : L"--";
        const std::wstring curSub = mon
                                        ? (std::to_wstring(mon->currentHz) + L" Hz • " + ScalingShortLabel(mon->currentScaling))
                                        : L"Đang quét...";
        DrawTextStr(rt, curMain, fmtMetric_,
                    D2D1::RectF(leftBox.left, leftBox.top + 16.0f, leftBox.right, leftBox.top + 37.0f),
                    Theme::TEXT_PRIMARY, alpha);
        DrawTextStr(rt, curSub, fmtBadge_,
                    D2D1::RectF(leftBox.left, leftBox.top + 38.0f, leftBox.right, leftBox.bottom),
                    Theme::TEXT_SECONDARY, alpha);

        // Center arrow badge
        if (brSolid_) {
            const D2D1_COLOR_F circleBg = hasDiff ? Theme::ACCENT_SOFT_BG : Theme::BG_CARD_TOP;
            brSolid_->SetColor(Theme::WithAlpha(circleBg, alpha));
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(midX, midY), 12.5f, 12.5f), brSolid_);
            brSolid_->SetColor(Theme::WithAlpha(hasDiff ? Theme::CARD_ON_BORDER : Theme::BORDER_DEFAULT, alpha));
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(midX, midY), 12.5f, 12.5f), brSolid_, 1.0f);
        }
        DrawRightArrowIcon(rt, midX, midY, 13.0f, hasDiff ? Theme::VERTICAL_BAR_ACTIVE : Theme::TEXT_MUTED, alpha);

        // Right: Mới
        DrawTextStr(rt, L"MỚI", fmtBadge_,
                    D2D1::RectF(rightBox.left, rightBox.top + 1.0f, rightBox.right, rightBox.top + 16.0f),
                    hasDiff ? Theme::ACCENT_TEXT : Theme::TEXT_MUTED, alpha);
        const std::wstring tgtMain = (mon && hasDiff)
                                         ? (std::to_wstring(selectedW_) + L"×" + std::to_wstring(selectedH_))
                                         : L"Không thay đổi";
        const std::wstring tgtSub = (mon && hasDiff)
                                        ? (std::to_wstring(selectedHz_) + L" Hz • " + ScalingShortLabel(selectedScaling_))
                                        : L"Khớp cấu hình hiện tại";
        DrawTextStr(rt, tgtMain, fmtMetric_,
                    D2D1::RectF(rightBox.left, rightBox.top + 16.0f, rightBox.right, rightBox.top + 37.0f),
                    hasDiff ? Theme::ACCENT_TEXT : Theme::TEXT_SECONDARY, alpha);
        DrawTextStr(rt, tgtSub, fmtBadge_,
                    D2D1::RectF(rightBox.left, rightBox.top + 38.0f, rightBox.right, rightBox.bottom),
                    hasDiff ? Theme::ACCENT_TEXT : Theme::TEXT_MUTED, alpha);
    }

    // Safety reminder line
    DrawTextStr(rt, L"An toàn tuyệt đối: Tự động hoàn tác sau 15 giây nếu không xác nhận.", fmtBadge_,
                m.modeHintRect, Theme::TEXT_SECONDARY, alpha,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    // Bottom buttons: Khôi phục gốc + Áp dụng cài đặt
    const bool noMon = (mon == nullptr) || busy_;
    DrawSecondaryBtn(rt, m.restoreNativeBtnRect, L"Khôi phục gốc",
                     hover_.kind == HitKind::RestoreNativeBtn,
                     pressed_.kind == HitKind::RestoreNativeBtn,
                     noMon, alpha);
    DrawPrimaryBtn(rt, m.applyModeBtnRect,
                   busy_ ? L"Đang áp dụng..." : L"Áp dụng cài đặt",
                   hover_.kind == HitKind::ApplyModeBtn,
                   pressed_.kind == HitKind::ApplyModeBtn,
                   noMon || selectedW_ == 0, alpha);
}

void DisplayView::RenderBlueprintPreviewCanvas(ID2D1RenderTarget* rt, const LayoutMetrics& m, float alpha) const {
    const D2D1_RECT_F& canvas = m.previewCanvasRect;
    FillRR(rt, canvas, 12.0f, Theme::DISP_PREVIEW_BG, alpha);

    // Subtle Blueprint Coordinate Dot Grid (14px pitch, 1.1px radius — ZERO checkerboard, ZERO PushLayer!)
    rt->PushAxisAlignedClip(canvas, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if (brSolid_) {
        brSolid_->SetColor(Theme::WithAlpha(Theme::BLUEPRINT_DOT, alpha));
        constexpr float kPitch = 14.0f;
        constexpr float kDotR = 1.1f;
        for (float y = canvas.top + 10.0f; y < canvas.bottom - 6.0f; y += kPitch) {
            for (float x = canvas.left + 10.0f; x < canvas.right - 6.0f; x += kPitch) {
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), kDotR, kDotR), brSolid_);
            }
        }
    }
    rt->PopAxisAlignedClip();
    DrawRR(rt, canvas, 12.0f, Theme::BORDER_DEFAULT, alpha, 1.0f);

    const DisplayMonitorInfo* mon = ActiveMonitor();
    const uint32_t natW = (mon && mon->nativeW > 0) ? mon->nativeW : 1920U;
    const uint32_t natH = (mon && mon->nativeH > 0) ? mon->nativeH : 1080U;
    const uint32_t selW = (selectedW_ > 0) ? selectedW_ : natW;
    const uint32_t selH = (selectedH_ > 0) ? selectedH_ : natH;

    const float panelAspect = (std::clamp)(static_cast<float>(natW) / static_cast<float>(natH), 1.15f, 2.60f);
    const float canvasW = canvas.right - canvas.left;
    const float canvasH = canvas.bottom - canvas.top;

    // Fit proportional physical monitor bezel nicely inside Blueprint canvas
    const float availW = (std::max)(120.0f, canvasW - 56.0f);
    const float availH = (std::max)(80.0f, canvasH - 76.0f);
    float screenW = availW;
    float screenH = screenW / panelAspect;
    if (screenH > availH) {
        screenH = availH;
        screenW = screenH * panelAspect;
    }

    const float cx = (canvas.left + canvas.right) * 0.5f;
    const float monitorCenterY = canvas.top + 16.0f + availH * 0.5f;
    const D2D1_RECT_F screenRect = D2D1::RectF(
        std::floor(cx - screenW * 0.5f),
        std::floor(monitorCenterY - screenH * 0.5f),
        std::floor(cx + screenW * 0.5f),
        std::floor(monitorCenterY + screenH * 0.5f));

    // Sleek monitor bezel, neck & flat pedestal base
    const D2D1_RECT_F bezelRect = D2D1::RectF(
        screenRect.left - 7.0f,
        screenRect.top - 7.0f,
        screenRect.right + 7.0f,
        screenRect.bottom + 10.0f);
    const D2D1_RECT_F neckRect = D2D1::RectF(cx - 11.0f, bezelRect.bottom - 1.0f, cx + 11.0f, bezelRect.bottom + 11.0f);
    const D2D1_RECT_F baseRect = D2D1::RectF(cx - 38.0f, neckRect.bottom - 1.0f, cx + 38.0f, neckRect.bottom + 5.0f);

    FillRR(rt, neckRect, 2.0f, Theme::DISP_PREVIEW_BEZEL, alpha * 0.85f);
    FillRR(rt, baseRect, 3.0f, Theme::DISP_PREVIEW_BEZEL, alpha);
    FillRR(rt, bezelRect, 9.0f, Theme::DISP_PREVIEW_BEZEL, alpha);

    // Power LED indicator dot on bottom bezel
    if (brSolid_) {
        brSolid_->SetColor(Theme::WithAlpha(Theme::TURBO_DOT_READY, alpha));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bezelRect.right - 13.0f, bezelRect.bottom - 5.0f), 1.8f, 1.8f), brSolid_);
    }

    // Physical LCD surface (unlit border area for Aspect Ratio / No Scaling)
    FillRR(rt, screenRect, 3.0f, Theme::WithAlpha(Theme::DISP_PREVIEW_BEZEL, 0.92f), alpha);

    // Inner rendered image rectangle reflecting selectedScaling_
    const float selAspect = (std::clamp)(static_cast<float>(selW) / static_cast<float>(selH), 0.75f, 3.5f);
    float imgW = screenW;
    float imgH = screenH;
    float circleScaleX = 1.0f;
    float circleScaleY = 1.0f;

    if (selectedScaling_ == DisplayScalingMode::Stretched) {
        imgW = screenW;
        imgH = screenH;
        const float stretchRatio = panelAspect / selAspect;
        if (stretchRatio > 1.0f) {
            circleScaleX = (std::min)(stretchRatio, 1.55f);
        } else {
            circleScaleY = (std::min)(1.0f / (std::max)(stretchRatio, 0.5f), 1.55f);
        }
    } else if (selectedScaling_ == DisplayScalingMode::AspectRatio) {
        if (selAspect > panelAspect) {
            imgW = screenW;
            imgH = screenW / selAspect;
        } else {
            imgH = screenH;
            imgW = screenH * selAspect;
        }
    } else {
        const float ratioW = (std::clamp)(static_cast<float>(selW) / static_cast<float>(natW), 0.28f, 1.0f);
        const float ratioH = (std::clamp)(static_cast<float>(selH) / static_cast<float>(natH), 0.28f, 1.0f);
        imgW = screenW * ratioW;
        imgH = screenH * ratioH;
    }

    const float scx = (screenRect.left + screenRect.right) * 0.5f;
    const float scy = (screenRect.top + screenRect.bottom) * 0.5f;
    const D2D1_RECT_F imgRect = D2D1::RectF(
        scx - imgW * 0.5f,
        scy - imgH * 0.5f,
        scx + imgW * 0.5f,
        scy + imgH * 0.5f);

    FillRR(rt, imgRect, 2.5f, Theme::DISP_PREVIEW_FRAME_BG, alpha);
    DrawRR(rt, imgRect, 2.5f, Theme::DISP_PREVIEW_FRAME_BORDER, alpha, 1.6f);

    // Crosshair & proportion circle inside simulated screen
    if (brSolid_ && imgW >= 46.0f && imgH >= 32.0f) {
        brSolid_->SetColor(Theme::WithAlpha(Theme::DISP_PREVIEW_FRAME_BORDER, 0.26f * alpha));
        rt->DrawLine(D2D1::Point2F(imgRect.left + 6.0f, scy), D2D1::Point2F(imgRect.right - 6.0f, scy), brSolid_, 1.0f, strokeDash_);
        rt->DrawLine(D2D1::Point2F(scx, imgRect.top + 6.0f), D2D1::Point2F(scx, imgRect.bottom - 6.0f), brSolid_, 1.0f, strokeDash_);

        const float baseR = (std::min)(imgW, imgH) * 0.27f;
        const float rx = (std::min)(imgW * 0.44f, baseR * circleScaleX);
        const float ry = (std::min)(imgH * 0.44f, baseR * circleScaleY);
        brSolid_->SetColor(Theme::WithAlpha(Theme::DISP_PREVIEW_FRAME_BORDER, 0.34f * alpha));
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(scx, scy), rx, ry), brSolid_, 1.25f);
    }

    if (imgW >= 68.0f && imgH >= 24.0f) {
        const std::wstring innerLabel = std::to_wstring(selW) + L" × " + std::to_wstring(selH);
        DrawTextStr(rt, innerLabel, fmtSmallSemi_, imgRect, Theme::ACCENT_TEXT, alpha,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }

    // Bottom caption pill inside canvas
    const std::wstring caption = std::to_wstring(selW) + L" × " + std::to_wstring(selH) +
                                 L"  •  " + std::to_wstring(selectedHz_) + L" Hz  •  " +
                                 ScalingShortLabel(selectedScaling_);
    const D2D1_RECT_F capPill = D2D1::RectF(
        canvas.left + 20.0f,
        canvas.bottom - 30.0f,
        canvas.right - 20.0f,
        canvas.bottom - 8.0f);
    FillRR(rt, capPill, 8.0f, Theme::BG_CARD_TOP, alpha * 0.94f);
    DrawRR(rt, capPill, 8.0f, Theme::BORDER_DEFAULT, alpha, 1.0f);
    DrawTextStr(rt, caption, fmtBadge_, capPill, Theme::TEXT_PRIMARY, alpha,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
}

void DisplayView::RenderResolutionTab(ID2D1RenderTarget* rt, const LayoutMetrics& m, float alpha) const {
    const DisplayMonitorInfo* mon = ActiveMonitor();

    // LEFT COLUMN: VOLT Viewport Monitor
    RenderViewportMonitorCard(rt, m, alpha);

    // RIGHT COLUMN — Card 01: Độ phân giải
    DrawCard(rt, m.resCardRect, Theme::RADIUS_CARD, alpha, false);
    DrawModuleHeader(rt, m.resCardRect.left + 14.0f, m.resCardRect.top + 10.0f,
                     m.aspectPillRects[0].left - 8.0f, L"01", L"Độ phân giải", alpha);

    // Aspect Filter Pills
    for (int i = 0; i < kAspectCount; ++i) {
        const D2D1_RECT_F& pr = m.aspectPillRects[static_cast<size_t>(i)];
        const bool active = (static_cast<int>(aspectFilter_) == i);
        const bool hovered = (hover_.kind == HitKind::AspectPill && hover_.index == i);
        const D2D1_COLOR_F bg = active ? Theme::VERTICAL_BAR_ACTIVE : (hovered ? Theme::BG_SURFACE_HOVER : Theme::BG_SURFACE_SUBTLE);
        const D2D1_COLOR_F fg = active ? Theme::TEXT_ON_ACCENT : Theme::TEXT_SECONDARY;
        FillRR(rt, pr, 7.0f, bg, alpha);
        if (!active && hovered) {
            DrawRR(rt, pr, 7.0f, Theme::BORDER_ACTIVE, alpha, 1.0f);
        }
        DrawTextStr(rt, AspectFilterLabel(static_cast<AspectFilter>(i)), fmtBadge_, pr, fg, alpha,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }

    if (brSolid_) {
        brSolid_->SetColor(Theme::WithAlpha(Theme::DIVIDER_SOFT, alpha));
        rt->DrawLine(D2D1::Point2F(m.resCardRect.left + 14.0f, m.resCardRect.top + 42.0f),
                     D2D1::Point2F(m.resCardRect.right - 14.0f, m.resCardRect.top + 42.0f),
                     brSolid_, 1.0f);
    }

    // Smooth-scrollable 3-column resolution grid (PushAxisAlignedClip ONLY, ZERO PushLayer)
    rt->PushAxisAlignedClip(m.resGridViewport, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if (!mon || filteredResIndices_.empty()) {
        DrawTextStr(rt, L"Không có độ phân giải phù hợp bộ lọc này.", fmtSmall_, m.resGridViewport,
                    Theme::TEXT_MUTED, alpha, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    } else {
        for (size_t i = 0; i < filteredResIndices_.size(); ++i) {
            const D2D1_RECT_F cell = ComputeResItemRect(m, i);
            if (cell.bottom < m.resGridViewport.top - 2.0f || cell.top > m.resGridViewport.bottom + 2.0f) {
                continue;
            }
            const auto& grp = mon->resolutions[filteredResIndices_[i]];
            const bool isSel = (grp.width == selectedW_ && grp.height == selectedH_);
            const bool isNative = (grp.width == mon->nativeW && grp.height == mon->nativeH);
            const bool isCurrent = (grp.width == mon->currentW && grp.height == mon->currentH);
            const bool hovered = (hover_.kind == HitKind::ResItem && hover_.index == static_cast<int>(i));

            const D2D1_COLOR_F bg = isSel
                                        ? Theme::ACCENT_SOFT_BG
                                        : (hovered ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD_TINT);
            const D2D1_COLOR_F bd = isSel
                                        ? Theme::CARD_ON_BORDER
                                        : (hovered ? Theme::CARD_HOVER_BORDER : Theme::BORDER_DEFAULT);
            FillRR(rt, cell, 9.0f, bg, alpha);
            DrawRR(rt, cell, 9.0f, bd, alpha, isSel ? 1.35f : 1.0f);
            if (isSel) {
                DrawActiveVerticalBar(rt, cell, alpha);
            }

            const float textLeft = isSel ? (cell.left + 13.0f) : (cell.left + 10.0f);
            const float rightReserve = isNative ? 44.0f : (isCurrent ? 22.0f : 10.0f);
            const std::wstring resStr = std::to_wstring(grp.width) + L" × " + std::to_wstring(grp.height);

            DrawTextStr(rt, resStr, fmtSmallSemi_,
                        D2D1::RectF(textLeft, cell.top, cell.right - rightReserve, cell.bottom),
                        isSel ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY, alpha,
                        (isNative || isSel || isCurrent) ? DWRITE_TEXT_ALIGNMENT_LEADING : DWRITE_TEXT_ALIGNMENT_CENTER,
                        DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

            if (isNative) {
                const D2D1_RECT_F tagR = D2D1::RectF(cell.right - 40.0f, cell.top + 10.0f, cell.right - 7.0f, cell.bottom - 10.0f);
                FillRR(rt, tagR, 5.0f, Theme::STATUS_OK_BG, alpha);
                DrawTextStr(rt, L"Gốc", fmtBadge_, tagR, Theme::STATUS_OK, alpha,
                            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
            } else if (isCurrent && brSolid_) {
                brSolid_->SetColor(Theme::WithAlpha(Theme::TURBO_DOT_ACTIVE, alpha));
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cell.right - 13.0f, (cell.top + cell.bottom) * 0.5f), 3.0f, 3.0f), brSolid_);
            }
        }
    }
    rt->PopAxisAlignedClip();

    if (m.resMaxScroll > 0.5f) {
        FillRR(rt, m.resScrollTrack, 3.0f, Theme::BG_SURFACE_SUBTLE, alpha);
        const bool thumbActive = draggingResScrollbar_ || (hover_.kind == HitKind::ResScrollThumb);
        const D2D1_COLOR_F thumbCol = draggingResScrollbar_
                                          ? Theme::SCROLL_THUMB_DRAG
                                          : (thumbActive ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
        FillRR(rt, m.resScrollThumb, 3.0f, thumbCol, alpha);
    }

    // RIGHT COLUMN — Card 02: Tần số quét (Hz) (ALL real hardware Hz ascending min -> max)
    DrawCard(rt, m.hzCardRect, Theme::RADIUS_CARD, alpha, false);
    const DisplayResolutionGroup* selGrp = SelectedResGroup();
    const size_t hzCount = selGrp ? selGrp->refreshRates.size() : 0;

    const D2D1_RECT_F hzBadgeR = D2D1::RectF(m.hzCardRect.right - 156.0f, m.hzCardRect.top + 11.0f, m.hzCardRect.right - 14.0f, m.hzCardRect.top + 34.0f);
    DrawModuleHeader(rt, m.hzCardRect.left + 14.0f, m.hzCardRect.top + 10.0f,
                     hzBadgeR.left - 8.0f, L"02", L"Tần số quét (Hz)", alpha);

    const std::wstring hzBadge = std::to_wstring(hzCount) + L" mức phần cứng thật";
    FillRR(rt, hzBadgeR, 7.0f, Theme::HEADER_PILL_BG, alpha);
    DrawTextStr(rt, hzBadge, fmtBadge_, hzBadgeR, Theme::HEADER_PILL_TEXT, alpha,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    if (brSolid_) {
        brSolid_->SetColor(Theme::WithAlpha(Theme::DIVIDER_SOFT, alpha));
        rt->DrawLine(D2D1::Point2F(m.hzCardRect.left + 14.0f, m.hzCardRect.top + 41.0f),
                     D2D1::Point2F(m.hzCardRect.right - 14.0f, m.hzCardRect.top + 41.0f),
                     brSolid_, 1.0f);
    }

    if (selGrp && !m.hzPillRects.empty()) {
        const uint32_t maxHzForRes = selGrp->maxHz;
        const bool isCurrentRes = (mon && selectedW_ == mon->currentW && selectedH_ == mon->currentH);

        for (size_t i = 0; i < m.hzPillRects.size() && i < selGrp->refreshRates.size(); ++i) {
            const uint32_t hz = selGrp->refreshRates[i]; // Ascending: min -> max
            const D2D1_RECT_F& pr = m.hzPillRects[i];
            const bool isSel = (hz == selectedHz_);
            const bool isMax = (hz == maxHzForRes);
            const bool isActiveHw = (isCurrentRes && mon && hz == mon->currentHz);
            const bool hovered = (hover_.kind == HitKind::HzPill && hover_.index == static_cast<int>(i));

            const D2D1_COLOR_F bg = isSel
                                        ? Theme::ACCENT_SOFT_BG
                                        : (hovered ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD_TINT);
            const D2D1_COLOR_F bd = isSel
                                        ? Theme::VERTICAL_BAR_ACTIVE
                                        : (hovered ? Theme::CARD_HOVER_BORDER : Theme::BORDER_DEFAULT);
            FillRR(rt, pr, 10.0f, bg, alpha);
            DrawRR(rt, pr, 10.0f, bd, alpha, isSel ? 1.5f : 1.0f);
            if (isSel) {
                DrawActiveVerticalBar(rt, pr, alpha);
            }

            const std::wstring hzText = std::to_wstring(hz) + L" Hz";
            const float inL = isSel ? (pr.left + 13.0f) : (pr.left + 11.0f);

            if (!m.hzTwoRows) {
                // Spacious 1-row tactile card (h = 64px): Bold Hz + "Tối đa" micro-pill top; emerald dot + "Đang dùng" / hint bottom
                const float pillW = pr.right - pr.left;
                const float maxTagW = (isMax && pillW >= 106.0f) ? 46.0f : 0.0f;
                DrawTextStr(rt, hzText, fmtHzBig_,
                            D2D1::RectF(inL, pr.top + 8.0f, pr.right - (maxTagW > 0.0f ? (maxTagW + 10.0f) : 8.0f), pr.top + 33.0f),
                            isSel ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY, alpha);

                if (maxTagW > 0.0f) {
                    const D2D1_RECT_F maxPill = D2D1::RectF(pr.right - maxTagW - 7.0f, pr.top + 10.0f, pr.right - 7.0f, pr.top + 28.0f);
                    FillRR(rt, maxPill, 5.0f, isSel ? Theme::BG_CARD_TOP : Theme::HEADER_PILL_BG, alpha);
                    DrawRR(rt, maxPill, 5.0f, Theme::HEADER_PILL_BORDER, alpha, 1.0f);
                    DrawTextStr(rt, L"Tối đa", fmtBadge_, maxPill, Theme::HEADER_PILL_TEXT, alpha,
                                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
                }

                // Bottom micro-status line
                const float subY = pr.top + 36.0f;
                if (isActiveHw) {
                    if (brSolid_) {
                        brSolid_->SetColor(Theme::WithAlpha(Theme::TURBO_DOT_ACTIVE, alpha));
                        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(inL + 3.5f, subY + 9.0f), 3.1f, 3.1f), brSolid_);
                    }
                    DrawTextStr(rt, L"Đang dùng", fmtBadge_,
                                D2D1::RectF(inL + 10.0f, subY, pr.right - 7.0f, pr.bottom - 6.0f),
                                Theme::STATUS_OK, alpha);
                } else {
                    DrawTextStr(rt, RefreshRateHintLabel(hz, maxHzForRes), fmtBadge_,
                                D2D1::RectF(inL, subY, pr.right - 7.0f, pr.bottom - 6.0f),
                                isSel ? Theme::ACCENT_TEXT : Theme::TEXT_MUTED, alpha);
                }
            } else {
                // Compact 2-row pill (6..12 real hardware rates)
                float textStart = inL;
                if (isActiveHw && brSolid_) {
                    brSolid_->SetColor(Theme::WithAlpha(Theme::TURBO_DOT_ACTIVE, alpha));
                    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(textStart + 3.0f, (pr.top + pr.bottom) * 0.5f), 2.8f, 2.8f), brSolid_);
                    textStart += 9.0f;
                }
                const float pillW = pr.right - pr.left;
                const float maxTagW = (isMax && pillW >= 96.0f) ? 40.0f : 0.0f;
                DrawTextStr(rt, hzText, fmtSmallSemi_,
                            D2D1::RectF(textStart, pr.top, pr.right - (maxTagW > 0.0f ? (maxTagW + 8.0f) : 6.0f), pr.bottom),
                            isSel ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY, alpha);
                if (maxTagW > 0.0f) {
                    const D2D1_RECT_F maxPill = D2D1::RectF(pr.right - maxTagW - 5.0f, pr.top + 7.0f, pr.right - 5.0f, pr.bottom - 7.0f);
                    FillRR(rt, maxPill, 5.0f, isSel ? Theme::BG_CARD_TOP : Theme::HEADER_PILL_BG, alpha);
                    DrawTextStr(rt, L"Tối đa", fmtBadge_, maxPill, Theme::HEADER_PILL_TEXT, alpha,
                                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
                }
            }
        }
    } else {
        DrawTextStr(rt, L"Chọn độ phân giải để xem tất cả tần số quét phần cứng thật.", fmtSmall_,
                    D2D1::RectF(m.hzCardRect.left + 16.0f, m.hzCardRect.top + 48.0f, m.hzCardRect.right - 16.0f, m.hzCardRect.bottom - 10.0f),
                    Theme::TEXT_MUTED, alpha);
    }

    // RIGHT COLUMN — Card 03: Co giãn (GPU Scaling)
    DrawCard(rt, m.scalingCardRect, Theme::RADIUS_CARD, alpha, false);
    DrawModuleHeader(rt, m.scalingCardRect.left + 14.0f, m.scalingCardRect.top + 10.0f,
                     m.scalingCardRect.right - 14.0f, L"03", L"Co giãn (GPU Scaling)", alpha);

    for (int i = 0; i < kScalingCount; ++i) {
        const D2D1_RECT_F& sr = m.scalingBtnRects[static_cast<size_t>(i)];
        const bool active = (static_cast<int>(selectedScaling_) == i);
        const bool hovered = (hover_.kind == HitKind::ScalingBtn && hover_.index == i);

        const D2D1_COLOR_F bg = active
                                    ? Theme::ACCENT_SOFT_BG
                                    : (hovered ? Theme::BG_SURFACE_HOVER : Theme::BG_SURFACE_SUBTLE);
        const D2D1_COLOR_F bd = active
                                    ? Theme::VERTICAL_BAR_ACTIVE
                                    : (hovered ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);
        FillRR(rt, sr, 9.0f, bg, alpha);
        DrawRR(rt, sr, 9.0f, bd, alpha, active ? 1.5f : 1.0f);
        if (active) {
            DrawActiveVerticalBar(rt, sr, alpha);
        }
        DrawTextStr(rt, ScalingShortLabel(static_cast<DisplayScalingMode>(i)), fmtSmallSemi_, sr,
                    active ? Theme::ACCENT_TEXT : Theme::TEXT_SECONDARY, alpha,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }

    DrawTextStr(rt, ScalingDescText(selectedScaling_), fmtSmall_, m.scalingDescRect,
                Theme::TEXT_SECONDARY, alpha, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
}

void DisplayView::RenderColorTab(ID2D1RenderTarget* rt, const LayoutMetrics& m, float alpha) const {
    // ---- Left Card: 01 Tinh chỉnh màu sắc trực tiếp ----
    DrawCard(rt, m.colorLeftCardRect, Theme::RADIUS_CARD, alpha, false);
    DrawTechBrackets(rt, m.colorLeftCardRect, HasNonDefaultColor(), alpha);

    const D2D1_RECT_F modeBadge = D2D1::RectF(
        m.colorLeftCardRect.right - 146.0f,
        m.colorLeftCardRect.top + 12.0f,
        m.colorLeftCardRect.right - 18.0f,
        m.colorLeftCardRect.top + 35.0f);
    DrawModuleHeader(rt, m.colorLeftCardRect.left + 16.0f, m.colorLeftCardRect.top + 11.0f,
                     modeBadge.left - 8.0f, L"01", L"Tinh chỉnh màu sắc trực tiếp", alpha);

    FillRR(rt, modeBadge, 7.0f, Theme::HEADER_PILL_BG, alpha);
    DrawTextStr(rt, DisplayEngine::GetPresetName(colorSettings_.presetIndex), fmtBadge_, modeBadge,
                Theme::HEADER_PILL_TEXT, alpha, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    if (brSolid_) {
        brSolid_->SetColor(Theme::WithAlpha(Theme::DIVIDER_SOFT, alpha));
        rt->DrawLine(D2D1::Point2F(m.colorLeftCardRect.left + 16.0f, m.colorLeftCardRect.top + 43.0f),
                     D2D1::Point2F(m.colorLeftCardRect.right - 16.0f, m.colorLeftCardRect.top + 43.0f),
                     brSolid_, 1.0f);
    }

    const std::array<std::wstring_view, kSliderCount> sliderTitles = {
        L"Gamma",
        L"Độ sáng hiển thị",
        L"Độ tương phản",
        L"Nhiệt độ màu"
    };
    const std::array<std::wstring_view, kSliderCount> sliderHints = {
        L"0.60 – 1.60 (chuẩn 1.00)",
        L"-30% – +30%",
        L"-30% – +30%",
        L"-40 Ấm – +20 Lạnh"
    };
    const std::array<std::wstring, kSliderCount> sliderReadouts = {
        FormatGamma(colorSettings_.gamma),
        FormatSignedPct(colorSettings_.brightness),
        FormatSignedPct(colorSettings_.contrast),
        FormatColorTemp(colorSettings_.colorTemp)
    };
    const std::array<float, kSliderCount> neutralNorms = {0.40f, 0.50f, 0.50f, 40.0f / 60.0f};

    for (int i = 0; i < kSliderCount; ++i) {
        const D2D1_RECT_F& rowR = m.sliderRowRects[static_cast<size_t>(i)];
        const D2D1_RECT_F& trackR = m.sliderTrackRects[static_cast<size_t>(i)];
        const bool isDrag = (draggingSliderIdx_ == i);
        const bool isHover = (hover_.kind == HitKind::ColorSlider && hover_.index == i);

        DrawTextStr(rt, sliderTitles[static_cast<size_t>(i)], fmtBodySemi_,
                    D2D1::RectF(rowR.left, rowR.top + 2.0f, rowR.left + 165.0f, rowR.top + 24.0f),
                    Theme::TEXT_PRIMARY, alpha);
        DrawTextStr(rt, sliderHints[static_cast<size_t>(i)], fmtBadge_,
                    D2D1::RectF(rowR.left + 168.0f, rowR.top + 3.0f, rowR.right - 92.0f, rowR.top + 23.0f),
                    Theme::TEXT_MUTED, alpha);

        const D2D1_RECT_F valPill = D2D1::RectF(rowR.right - 84.0f, rowR.top + 2.0f, rowR.right, rowR.top + 23.0f);
        FillRR(rt, valPill, 6.0f, (isDrag || isHover) ? Theme::ACCENT_SOFT_BG : Theme::BG_SURFACE_SUBTLE, alpha);
        DrawTextStr(rt, sliderReadouts[static_cast<size_t>(i)], fmtSmallSemi_, valPill,
                    (isDrag || isHover) ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY, alpha,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        const float trackW = trackR.right - trackR.left;
        const float norm = SliderValueToNorm(i);
        const float thumbX = trackR.left + trackW * norm;
        const float thumbY = (trackR.top + trackR.bottom) * 0.5f;
        const float neutralX = trackR.left + trackW * neutralNorms[static_cast<size_t>(i)];

        FillRR(rt, trackR, 3.0f, Theme::DISP_SLIDER_TRACK, alpha);

        const float fillL = (i == 0) ? trackR.left : (std::min)(neutralX, thumbX);
        const float fillR = (i == 0) ? thumbX : (std::max)(neutralX, thumbX);
        if (fillR > fillL + 1.0f) {
            FillRR(rt, D2D1::RectF(fillL, trackR.top, fillR, trackR.bottom), 3.0f, Theme::DISP_SLIDER_FILL, alpha);
        }

        if (brSolid_) {
            brSolid_->SetColor(Theme::WithAlpha(Theme::TEXT_MUTED, 0.60f * alpha));
            rt->DrawLine(D2D1::Point2F(neutralX, trackR.top - 2.5f), D2D1::Point2F(neutralX, trackR.bottom + 2.5f), brSolid_, 1.2f);
        }

        if (brSolid_) {
            const float rThumb = (isDrag || isHover) ? 8.5f : 7.5f;
            if (isDrag || isHover) {
                brSolid_->SetColor(Theme::WithAlpha(Theme::DISP_SLIDER_FILL, 0.18f * alpha));
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, thumbY), rThumb + 4.5f, rThumb + 4.5f), brSolid_);
            }
            brSolid_->SetColor(Theme::WithAlpha(Theme::TEXT_ON_ACCENT, alpha));
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, thumbY), rThumb, rThumb), brSolid_);
            brSolid_->SetColor(Theme::WithAlpha(Theme::DISP_SLIDER_FILL, alpha));
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, thumbY), rThumb, rThumb), brSolid_, 2.2f);
        }
    }

    // Live Color-Tone & Gamma LUT Curve Preview Panel
    RenderColorToneAndLutPreview(rt, m.colorPreviewPanelRect, alpha);

    // Bottom buttons: Đặt lại màu gốc + Lưu cấu hình màu
    DrawSecondaryBtn(rt, m.resetColorBtnRect, L"Đặt lại màu gốc",
                     hover_.kind == HitKind::ResetColorBtn,
                     pressed_.kind == HitKind::ResetColorBtn,
                     busy_, alpha);
    DrawPrimaryBtn(rt, m.saveColorBtnRect, L"Lưu cấu hình màu",
                   hover_.kind == HitKind::SaveColorBtn,
                   pressed_.kind == HitKind::SaveColorBtn,
                   busy_, alpha);

    // ---- Right Card: 02 Hồ sơ màu nhanh ----
    DrawCard(rt, m.colorRightCardRect, Theme::RADIUS_CARD, alpha, false);
    DrawModuleHeader(rt, m.colorRightCardRect.left + 16.0f, m.colorRightCardRect.top + 11.0f,
                     m.colorRightCardRect.right - 16.0f, L"02", L"Hồ sơ màu nhanh", alpha);

    if (brSolid_) {
        brSolid_->SetColor(Theme::WithAlpha(Theme::DIVIDER_SOFT, alpha));
        rt->DrawLine(D2D1::Point2F(m.colorRightCardRect.left + 16.0f, m.colorRightCardRect.top + 43.0f),
                     D2D1::Point2F(m.colorRightCardRect.right - 16.0f, m.colorRightCardRect.top + 43.0f),
                     brSolid_, 1.0f);
    }

    for (int i = 0; i < kPresetCount; ++i) {
        const D2D1_RECT_F& pr = m.presetCardRects[static_cast<size_t>(i)];
        const bool active = (colorSettings_.presetIndex == i);
        const bool hovered = (hover_.kind == HitKind::PresetCard && hover_.index == i);

        const D2D1_COLOR_F bg = active
                                    ? Theme::CARD_ON_TOP
                                    : (hovered ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD_TINT);
        const D2D1_COLOR_F bd = active
                                    ? Theme::CARD_ON_BORDER
                                    : (hovered ? Theme::CARD_HOVER_BORDER : Theme::BORDER_DEFAULT);
        FillRR(rt, pr, 11.0f, bg, alpha);
        DrawRR(rt, pr, 11.0f, bd, alpha, active ? 1.4f : 1.0f);
        if (active) {
            DrawActiveVerticalBar(rt, pr, alpha);
        }

        // Left visual tone swatch reflecting the preset's real LUT transformation
        const DisplayColorSettings presetCfg = DisplayEngine::GetPreset(i);
        const float swLeft = active ? (pr.left + 15.0f) : (pr.left + 12.0f);
        const D2D1_RECT_F swatchOuter = D2D1::RectF(swLeft, pr.top + 13.0f, swLeft + 38.0f, pr.bottom - 13.0f);
        const D2D1_COLOR_F swSky = ApplyLutToSwatch(Theme::ACCENT_PRIMARY, presetCfg);
        const D2D1_COLOR_F swWarm = ApplyLutToSwatch(Theme::DISK_SEG_JUNK, presetCfg);
        FillRR(rt, swatchOuter, 9.0f, swSky, alpha);
        const D2D1_RECT_F swatchInner = D2D1::RectF(swatchOuter.left + 17.0f, swatchOuter.top + 4.0f, swatchOuter.right - 4.0f, swatchOuter.bottom - 4.0f);
        FillRR(rt, swatchInner, 6.0f, swWarm, alpha);
        DrawRR(rt, swatchOuter, 9.0f, Theme::BORDER_DEFAULT, alpha, 1.0f);

        const float tL = swatchOuter.right + 12.0f;
        const float tR = active ? (pr.right - 84.0f) : (pr.right - 12.0f);
        DrawTextStr(rt, DisplayEngine::GetPresetName(i), fmtBodySemi_,
                    D2D1::RectF(tL, pr.top + 11.0f, tR, pr.top + 33.0f),
                    active ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY, alpha);
        DrawTextStr(rt, PresetSubtitle(i), fmtSmall_,
                    D2D1::RectF(tL, pr.top + 33.0f, pr.right - 12.0f, pr.bottom - 9.0f),
                    Theme::TEXT_SECONDARY, alpha);

        if (active) {
            const D2D1_RECT_F actBadge = D2D1::RectF(pr.right - 78.0f, pr.top + 12.0f, pr.right - 12.0f, pr.top + 32.0f);
            FillRR(rt, actBadge, 6.0f, Theme::STATUS_OK_BG, alpha);
            DrawTextStr(rt, L"Đang bật", fmtBadge_, actBadge, Theme::STATUS_OK, alpha,
                        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        }
    }

    // Bottom Safety Note Card
    const D2D1_RECT_F& sr = m.safetyNoteRect;
    FillRR(rt, sr, 11.0f, Theme::STATUS_OK_BG, alpha);
    DrawRR(rt, sr, 11.0f, Theme::BTN_OK_BORDER, alpha, 1.0f);
    DrawShieldCheckIcon(rt, sr.left + 22.0f, sr.top + 23.0f, 18.0f, Theme::STATUS_OK, alpha);
    DrawTextStr(rt, L"Bảo vệ chống tối đen & hoàn tác LUT gốc 100%", fmtSmallSemi_,
                D2D1::RectF(sr.left + 38.0f, sr.top + 11.0f, sr.right - 12.0f, sr.top + 29.0f),
                Theme::STATUS_OK, alpha);
    DrawTextStr(rt, L"Giới hạn sàn an toàn ngăn đen màn hình tuyệt đối. Nhấn \"Đặt lại màu gốc\" bất cứ lúc nào để khôi phục bảng màu ban đầu.",
                fmtBadge_,
                D2D1::RectF(sr.left + 38.0f, sr.top + 30.0f, sr.right - 12.0f, sr.bottom - 8.0f),
                Theme::TEXT_SECONDARY, alpha, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
}

void DisplayView::RenderColorToneAndLutPreview(ID2D1RenderTarget* rt,
                                               const D2D1_RECT_F& panelRect,
                                               float alpha) const {
    FillRR(rt, panelRect, 11.0f, Theme::BG_CARD_TINT, alpha);
    DrawRR(rt, panelRect, 11.0f, Theme::BORDER_DEFAULT, alpha, 1.0f);

    const float inL = panelRect.left + 12.0f;
    const float inR = panelRect.right - 12.0f;
    const float inT = panelRect.top + 8.0f;
    const float inB = panelRect.bottom - 10.0f;
    const float splitX = inL + std::floor((inR - inL) * 0.58f);

    DrawTextStr(rt, L"Xem trước tông màu & dải sáng", fmtBadge_,
                D2D1::RectF(inL, inT, splitX - 8.0f, inT + 16.0f),
                Theme::TEXT_SECONDARY, alpha);

    const std::array<D2D1_COLOR_F, 7> baseSwatches = {
        Theme::TEXT_PRIMARY,
        Theme::TEXT_SECONDARY,
        Theme::DISK_SEG_SYSTEM,
        Theme::DISK_SEG_APPS,
        Theme::RISK_SAFE_TEXT,
        Theme::DISK_SEG_JUNK,
        Theme::RISK_DANGER_TEXT
    };
    const float swGap = 5.0f;
    const float swAvailW = (splitX - 12.0f) - inL;
    const float swW = std::floor((swAvailW - swGap * 6.0f) / 7.0f);
    const float swTop = inT + 20.0f;
    const float swH = (std::clamp)(std::floor((inB - swTop - 16.0f) * 0.50f), 18.0f, 38.0f);
    for (size_t i = 0; i < baseSwatches.size(); ++i) {
        const float sx = inL + static_cast<float>(i) * (swW + swGap);
        const D2D1_RECT_F sr = D2D1::RectF(sx, swTop, sx + swW, swTop + swH);
        const D2D1_COLOR_F transformed = ApplyLutToSwatch(baseSwatches[i], colorSettings_);
        FillRR(rt, sr, 6.0f, transformed, alpha);
        DrawRR(rt, sr, 6.0f, Theme::WithAlpha(Theme::TEXT_PRIMARY, 0.10f), alpha, 1.0f);
    }

    // 16-step live luminance-and-temperature ramp bar
    const D2D1_RECT_F rampBar = D2D1::RectF(inL, swTop + swH + 8.0f, splitX - 12.0f, inB);
    if (brSolid_ && rampBar.bottom > rampBar.top + 4.0f) {
        rt->PushAxisAlignedClip(rampBar, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        constexpr int kSteps = 16;
        const float segW = (rampBar.right - rampBar.left) / static_cast<float>(kSteps);
        for (int s = 0; s < kSteps; ++s) {
            const float xNorm = static_cast<float>(s) / static_cast<float>(kSteps - 1);
            float r = 0.0f, g = 0.0f, b = 0.0f;
            EvalColorLutSample(colorSettings_, xNorm, r, g, b);
            brSolid_->SetColor(D2D1_COLOR_F{r, g, b, alpha});
            rt->FillRectangle(D2D1::RectF(rampBar.left + static_cast<float>(s) * segW,
                                          rampBar.top,
                                          rampBar.left + static_cast<float>(s + 1) * segW + 0.5f,
                                          rampBar.bottom),
                              brSolid_);
        }
        rt->PopAxisAlignedClip();
        DrawRR(rt, rampBar, 5.0f, Theme::BORDER_DEFAULT, alpha, 1.0f);
    }

    // Right: Real-time RGB LUT response curve graph
    const float gL = splitX + 4.0f;
    DrawTextStr(rt, L"Đường cong LUT (RGB)", fmtBadge_,
                D2D1::RectF(gL, inT, inR, inT + 16.0f),
                Theme::TEXT_SECONDARY, alpha);
    const D2D1_RECT_F graphR = D2D1::RectF(gL, inT + 20.0f, inR, inB);
    FillRR(rt, graphR, 7.0f, Theme::BG_CARD_TOP, alpha);
    DrawRR(rt, graphR, 7.0f, Theme::BORDER_DEFAULT, alpha, 1.0f);

    if (brSolid_ && graphR.right > graphR.left + 16.0f && graphR.bottom > graphR.top + 16.0f) {
        const float pad = 6.0f;
        const float x0 = graphR.left + pad;
        const float x1 = graphR.right - pad;
        const float y0 = graphR.top + pad;
        const float y1 = graphR.bottom - pad;
        const float gw = x1 - x0;
        const float gh = y1 - y0;

        brSolid_->SetColor(Theme::WithAlpha(Theme::HOME_GRAPH_GRID, alpha));
        rt->DrawLine(D2D1::Point2F(x0, y0 + gh * 0.5f), D2D1::Point2F(x1, y0 + gh * 0.5f), brSolid_, 1.0f);
        rt->DrawLine(D2D1::Point2F(x0 + gw * 0.5f, y0), D2D1::Point2F(x0 + gw * 0.5f, y1), brSolid_, 1.0f);
        rt->DrawLine(D2D1::Point2F(x0, y1), D2D1::Point2F(x1, y0), brSolid_, 1.0f, strokeDash_);

        const std::array<D2D1_COLOR_F, 3> chColors = {
            Theme::RISK_DANGER_TEXT,
            Theme::RISK_SAFE_TEXT,
            Theme::DISP_SLIDER_FILL
        };

        constexpr int kSamples = 20;
        for (int ch = 0; ch < 3; ++ch) {
            brSolid_->SetColor(Theme::WithAlpha(chColors[static_cast<size_t>(ch)], 0.85f * alpha));
            D2D1_POINT_2F prev{};
            for (int s = 0; s <= kSamples; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(kSamples);
                float rv = 0.0f, gv = 0.0f, bv = 0.0f;
                EvalColorLutSample(colorSettings_, t, rv, gv, bv);
                const float yVal = (ch == 0) ? rv : ((ch == 1) ? gv : bv);
                const D2D1_POINT_2F pt = D2D1::Point2F(x0 + t * gw, y1 - yVal * gh);
                if (s > 0) {
                    rt->DrawLine(prev, pt, brSolid_, 1.5f, strokeRound_);
                }
                prev = pt;
            }
        }
    }
}

void DisplayView::RenderRollbackModal(ID2D1RenderTarget* rt, const LayoutMetrics& m, float alpha) const {
    // Solid translucent scrim (ZERO PushLayer)
    if (brSolid_) {
        brSolid_->SetColor(Theme::WithAlpha(Theme::MODAL_SCRIM_LIGHT, Theme::MODAL_SCRIM_LIGHT.a * alpha));
        rt->FillRectangle(m.fullScrimRect, brSolid_);
    }

    const D2D1_RECT_F& cr = m.modalCardRect;
    DrawCard(rt, cr, 16.0f, alpha, false);
    DrawRR(rt, cr, 16.0f, Theme::BORDER_ACTIVE, alpha, 1.25f);

    const D2D1_RECT_F iconR = D2D1::RectF(cr.left + 22.0f, cr.top + 20.0f, cr.left + 58.0f, cr.top + 56.0f);
    FillRR(rt, iconR, 10.0f, Theme::STATUS_WARN_BG, alpha);
    DrawMonitorIcon(rt, (iconR.left + iconR.right) * 0.5f, (iconR.top + iconR.bottom) * 0.5f, 18.0f, Theme::STATUS_WARN, alpha);

    DrawTextStr(rt, L"Giữ cài đặt màn hình mới?", fmtModalTitle_,
                D2D1::RectF(iconR.right + 12.0f, cr.top + 18.0f, cr.right - 22.0f, cr.top + 42.0f),
                Theme::TEXT_PRIMARY, alpha);

    const std::wstring desc = !rollbackTargetDesc_.empty()
                                  ? rollbackTargetDesc_
                                  : L"Chế độ hiển thị mới đã được áp dụng.";
    DrawTextStr(rt, desc, fmtSmallSemi_,
                D2D1::RectF(iconR.right + 12.0f, cr.top + 42.0f, cr.right - 22.0f, cr.top + 62.0f),
                Theme::ACCENT_TEXT, alpha);

    const std::wstring countStr = L"Tự động hoàn tác về cấu hình trước sau " +
                                  std::to_wstring(rollbackSecondsLeft_) + L" giây nếu bạn không xác nhận.";
    DrawTextStr(rt, countStr, fmtBody_,
                D2D1::RectF(cr.left + 22.0f, cr.top + 80.0f, cr.right - 22.0f, cr.top + 114.0f),
                Theme::TEXT_SECONDARY, alpha, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);

    const D2D1_RECT_F& pr = m.modalProgressRect;
    FillRR(rt, pr, 4.0f, Theme::DISP_SLIDER_TRACK, alpha);
    const float frac = (std::clamp)(static_cast<float>(rollbackSecondsLeft_) / 15.0f, 0.0f, 1.0f);
    const float fillW = (pr.right - pr.left) * frac;
    if (fillW > 2.0f) {
        const D2D1_COLOR_F barCol = (rollbackSecondsLeft_ <= 5) ? Theme::STATUS_WARN : Theme::DISP_SLIDER_FILL;
        FillRR(rt, D2D1::RectF(pr.left, pr.top, pr.left + fillW, pr.bottom), 4.0f, barCol, alpha);
    }

    DrawSecondaryBtn(rt, m.modalRevertBtnRect, L"Hoàn tác ngay",
                     hover_.kind == HitKind::ModalRevertBtn,
                     pressed_.kind == HitKind::ModalRevertBtn,
                     false, alpha);
    DrawPrimaryBtn(rt, m.modalKeepBtnRect, L"Giữ cài đặt mới",
                   hover_.kind == HitKind::ModalKeepBtn,
                   pressed_.kind == HitKind::ModalKeepBtn,
                   false, alpha);
}

// ---------------------------------------------------------------------------
// Public Render & Input Dispatch (ViewBase + Standalone Overloads)
// ---------------------------------------------------------------------------

void DisplayView::RenderInternal(ID2D1RenderTarget* rt,
                                 IDWriteFactory* dwFactory,
                                 ID2D1Factory* factory,
                                 float contentAlpha,
                                 const D2D1_RECT_F& bounds) {
    if (!rt || !dwFactory) {
        return;
    }

    lastBounds_ = bounds;
    hasLastBounds_ = true;

    ID2D1Factory* resolvedFactory = factory;
    if (!resolvedFactory) {
        rt->GetFactory(&resolvedFactory);
    }
    EnsureResources(rt, dwFactory, resolvedFactory);

    const float alpha = (std::clamp)(contentAlpha, 0.0f, 1.0f);
    if (alpha <= 0.001f) {
        return;
    }

    const LayoutMetrics m = ComputeLayout(bounds);
    resScroll_.SetMaxScroll(m.resMaxScroll);

    RenderUnifiedHeader(rt, m, alpha);
    if (subTab_ == 0) {
        RenderResolutionTab(rt, m, alpha);
    } else {
        RenderColorTab(rt, m, alpha);
    }

    if (rollbackModalOpen_) {
        RenderRollbackModal(rt, m, alpha);
    }
}

void DisplayView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    RenderInternal(static_cast<ID2D1RenderTarget*>(ui.rt), ui.dw, ui.factory, ui.contentAlpha, bounds);
}

void DisplayView::Render(ID2D1RenderTarget* rt, IDWriteFactory* dwFactory, float width, float height) {
    const D2D1_RECT_F bounds = D2D1::RectF(
        22.0f,
        Theme::TOPBAR_HEIGHT + 12.0f,
        (std::max)(23.0f, width - 22.0f),
        (std::max)(Theme::TOPBAR_HEIGHT + 13.0f, height - 8.0f));
    RenderInternal(rt, dwFactory, nullptr, 1.0f, bounds);
}

bool DisplayView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    const LayoutMetrics m = ComputeLayout(bounds);
    resScroll_.SetMaxScroll(m.resMaxScroll);

    if (x < 0.0f || y < 0.0f) {
        lastMouseX_ = -1.0f;
        lastMouseY_ = -1.0f;
        if (draggingSliderIdx_ < 0 && !draggingResScrollbar_) {
            const bool changed = (hover_.kind != HitKind::None);
            hover_ = {};
            return changed;
        }
        return false;
    }

    lastMouseX_ = x;
    lastMouseY_ = y;

    if (draggingSliderIdx_ >= 0 && draggingSliderIdx_ < kSliderCount && !rollbackModalOpen_) {
        UpdateSliderFromMouseX(draggingSliderIdx_, x, m.sliderTrackRects[static_cast<size_t>(draggingSliderIdx_)]);
        MaybeDispatchColorPreview(false);
        return true;
    }

    if (draggingResScrollbar_ && m.resMaxScroll > 0.5f && !rollbackModalOpen_) {
        const float trackH = (std::max)(1.0f, m.resScrollTrack.bottom - m.resScrollTrack.top);
        const float thumbH = m.resScrollThumb.bottom - m.resScrollThumb.top;
        const float usable = (std::max)(1.0f, trackH - thumbH);
        const float frac = (std::clamp)((y - resScrollDragOffsetY_ - m.resScrollTrack.top) / usable, 0.0f, 1.0f);
        resScroll_.SetDragTarget(frac * m.resMaxScroll);
        return true;
    }

    const HitResult newHover = HitTest(x, y, m);
    if (newHover != hover_) {
        hover_ = newHover;
        return true;
    }
    return false;
}

bool DisplayView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(bounds);
    resScroll_.SetMaxScroll(m.resMaxScroll);

    const HitResult hit = HitTest(x, y, m);
    hover_ = hit;
    pressed_ = hit;

    if (hit.kind == HitKind::None) {
        return false;
    }

    if (hit.kind == HitKind::ColorSlider && hit.index >= 0 && hit.index < kSliderCount) {
        draggingSliderIdx_ = hit.index;
        UpdateSliderFromMouseX(hit.index, x, m.sliderTrackRects[static_cast<size_t>(hit.index)]);
        MaybeDispatchColorPreview(true);
        return true;
    }

    if (hit.kind == HitKind::ResScrollThumb && m.resMaxScroll > 0.5f) {
        draggingResScrollbar_ = true;
        resScrollDragOffsetY_ = y - m.resScrollThumb.top;
        return true;
    }

    if (hit.kind == HitKind::ResScrollTrack && m.resMaxScroll > 0.5f) {
        const float trackH = (std::max)(1.0f, m.resScrollTrack.bottom - m.resScrollTrack.top);
        const float thumbH = m.resScrollThumb.bottom - m.resScrollThumb.top;
        const float usable = (std::max)(1.0f, trackH - thumbH);
        const float frac = (std::clamp)((y - m.resScrollTrack.top - thumbH * 0.5f) / usable, 0.0f, 1.0f);
        resScroll_.JumpTo(frac * m.resMaxScroll);
        return true;
    }

    return true;
}

bool DisplayView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    const LayoutMetrics m = ComputeLayout(bounds);
    resScroll_.SetMaxScroll(m.resMaxScroll);

    if (draggingSliderIdx_ >= 0) {
        const int finishedIdx = draggingSliderIdx_;
        draggingSliderIdx_ = -1;
        pressed_ = {};
        if (x >= 0.0f && finishedIdx < kSliderCount) {
            UpdateSliderFromMouseX(finishedIdx, x, m.sliderTrackRects[static_cast<size_t>(finishedIdx)]);
        }
        if (callbacks_.onCommitColor) {
            callbacks_.onCommitColor(ActiveDeviceName(), colorSettings_);
        }
        hover_ = HitTest(x, y, m);
        return true;
    }

    if (draggingResScrollbar_) {
        draggingResScrollbar_ = false;
        pressed_ = {};
        hover_ = HitTest(x, y, m);
        return true;
    }

    const HitResult wasPressed = pressed_;
    pressed_ = {};
    const HitResult hit = HitTest(x, y, m);
    hover_ = hit;

    if (wasPressed.kind == HitKind::None || hit != wasPressed) {
        return wasPressed.kind != HitKind::None;
    }

    if (rollbackModalOpen_) {
        if (hit.kind == HitKind::ModalKeepBtn) {
            if (callbacks_.onConfirmKeepMode) {
                callbacks_.onConfirmKeepMode();
            }
            return true;
        }
        if (hit.kind == HitKind::ModalRevertBtn) {
            if (callbacks_.onRevertMode) {
                callbacks_.onRevertMode();
            }
            return true;
        }
        return true;
    }

    switch (hit.kind) {
        case HitKind::SubTab:
            SetSubTab(hit.index);
            return true;

        case HitKind::RefreshBtn:
            if (!busy_ && callbacks_.onRefreshDisplays) {
                callbacks_.onRefreshDisplays();
            }
            return true;

        case HitKind::MonitorPill:
            if (hit.index >= 0 && static_cast<size_t>(hit.index) < monitors_.size() && hit.index != selectedMonitorIdx_) {
                selectedMonitorIdx_ = hit.index;
                SyncSelectionFromActiveMonitor();
            }
            return true;

        case HitKind::AspectPill:
            if (hit.index >= 0 && hit.index < kAspectCount) {
                const auto nextAspect = static_cast<AspectFilter>(hit.index);
                if (aspectFilter_ != nextAspect) {
                    aspectFilter_ = nextAspect;
                    RebuildFilteredResolutions();
                    resScroll_.ResetToTop();
                }
            }
            return true;

        case HitKind::ResItem:
            if (const DisplayMonitorInfo* mon = ActiveMonitor()) {
                if (hit.index >= 0 && static_cast<size_t>(hit.index) < filteredResIndices_.size()) {
                    const auto& grp = mon->resolutions[filteredResIndices_[static_cast<size_t>(hit.index)]];
                    selectedW_ = grp.width;
                    selectedH_ = grp.height;
                    if (!grp.refreshRates.empty()) {
                        const bool hasCurHz = std::find(grp.refreshRates.begin(), grp.refreshRates.end(), selectedHz_) != grp.refreshRates.end();
                        if (!hasCurHz) {
                            selectedHz_ = grp.maxHz;
                        }
                    }
                }
            }
            return true;

        case HitKind::HzPill:
            if (const DisplayResolutionGroup* grp = SelectedResGroup()) {
                if (hit.index >= 0 && static_cast<size_t>(hit.index) < grp->refreshRates.size()) {
                    selectedHz_ = grp->refreshRates[static_cast<size_t>(hit.index)];
                }
            }
            return true;

        case HitKind::ScalingBtn:
            if (hit.index >= 0 && hit.index < kScalingCount) {
                selectedScaling_ = static_cast<DisplayScalingMode>(hit.index);
            }
            return true;

        case HitKind::RestoreNativeBtn:
            if (!busy_) {
                if (const DisplayMonitorInfo* mon = ActiveMonitor()) {
                    selectedW_ = mon->nativeW;
                    selectedH_ = mon->nativeH;
                    selectedHz_ = mon->nativeMaxHz;
                    selectedScaling_ = DisplayScalingMode::NoScaling;
                    if (aspectFilter_ != AspectFilter::All) {
                        aspectFilter_ = AspectFilter::All;
                        RebuildFilteredResolutions();
                        resScroll_.ResetToTop();
                    }
                    const bool currentlyDifferent =
                        (mon->currentW != mon->nativeW) ||
                        (mon->currentH != mon->nativeH) ||
                        (mon->currentHz != mon->nativeMaxHz) ||
                        (mon->currentScaling != DisplayScalingMode::NoScaling);
                    if (currentlyDifferent && callbacks_.onApplyDisplayMode) {
                        callbacks_.onApplyDisplayMode(
                            mon->deviceName,
                            mon->nativeW,
                            mon->nativeH,
                            mon->nativeMaxHz,
                            DisplayScalingMode::NoScaling);
                    }
                }
            }
            return true;

        case HitKind::ApplyModeBtn:
            if (!busy_ && selectedW_ > 0 && selectedH_ > 0 && callbacks_.onApplyDisplayMode) {
                if (const DisplayMonitorInfo* mon = ActiveMonitor()) {
                    callbacks_.onApplyDisplayMode(
                        mon->deviceName,
                        selectedW_,
                        selectedH_,
                        selectedHz_,
                        selectedScaling_);
                }
            }
            return true;

        case HitKind::ResetColorBtn:
            if (!busy_) {
                colorSettings_ = DisplayEngine::GetPreset(0);
                if (callbacks_.onResetColor) {
                    callbacks_.onResetColor(ActiveDeviceName());
                }
            }
            return true;

        case HitKind::SaveColorBtn:
            if (!busy_ && callbacks_.onCommitColor) {
                callbacks_.onCommitColor(ActiveDeviceName(), colorSettings_);
            }
            return true;

        case HitKind::PresetCard:
            if (!busy_ && hit.index >= 0 && hit.index < kPresetCount) {
                colorSettings_ = DisplayEngine::GetPreset(hit.index);
                if (callbacks_.onCommitColor) {
                    callbacks_.onCommitColor(ActiveDeviceName(), colorSettings_);
                }
            }
            return true;

        default:
            break;
    }

    return true;
}

bool DisplayView::OnMouseWheel(float delta, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    if (rollbackModalOpen_ || subTab_ != 0) {
        return false;
    }

    const LayoutMetrics m = ComputeLayout(bounds);
    resScroll_.SetMaxScroll(m.resMaxScroll);
    if (m.resMaxScroll <= 0.5f) {
        return false;
    }

    if (lastMouseX_ >= 0.0f && lastMouseY_ >= 0.0f && !PtInRectF(lastMouseX_, lastMouseY_, m.resCardRect)) {
        return false;
    }

    const float notches = (std::fabs(delta) >= 20.0f) ? (delta / 120.0f) : delta;
    resScroll_.OnWheelNotches(notches);
    return true;
}

bool DisplayView::OnKeyDown(WPARAM vk) {
    if (rollbackModalOpen_ && vk == VK_ESCAPE) {
        if (callbacks_.onRevertMode) {
            callbacks_.onRevertMode();
        }
        return true;
    }
    return false;
}

void DisplayView::OnDeactivate() {
    OnMouseLeave();
}

bool DisplayView::WantsHandCursor() const noexcept {
    if (draggingSliderIdx_ >= 0 || draggingResScrollbar_) {
        return true;
    }
    return hover_.kind != HitKind::None && hover_.kind != HitKind::ModalBackdrop;
}

bool DisplayView::UpdateAnimation(float dtSeconds) {
    return resScroll_.Update(dtSeconds);
}

bool DisplayView::NeedsAnimation() const noexcept {
    return resScroll_.IsAnimating();
}

// Standalone convenience overloads
bool DisplayView::OnMouseMove(float x, float y) {
    return OnMouseMove(x, y, ResolveActiveBounds());
}

bool DisplayView::OnMouseDown(float x, float y) {
    return OnMouseDown(x, y, ResolveActiveBounds());
}

bool DisplayView::OnMouseUp(float x, float y) {
    return OnMouseUp(x, y, ResolveActiveBounds());
}

bool DisplayView::OnMouseWheel(float x, float y, float delta) {
    lastMouseX_ = x;
    lastMouseY_ = y;
    return OnMouseWheel(delta, ResolveActiveBounds());
}

bool DisplayView::OnMouseWheel(float delta) {
    return OnMouseWheel(delta, ResolveActiveBounds());
}

void DisplayView::OnMouseLeave() {
    hover_ = {};
    pressed_ = {};
    draggingSliderIdx_ = -1;
    draggingResScrollbar_ = false;
    lastMouseX_ = -1.0f;
    lastMouseY_ = -1.0f;
}

} // namespace volt
