#include "views/HealthCheckSubView.h"

#include "ui/Theme.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace volt {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDetailSlideDurSec = 0.22f;
constexpr float kTopBarH = 78.0f;
constexpr float kSectionGap = 10.0f;
constexpr float kScrollbarW = 5.0f;

constexpr std::array<const wchar_t*, kHealthPartCount> kDefaultPartTitles = {
    L"Ổ cứng",
    L"Pin",
    L"Bộ nhớ",
    L"Nhiệt",
    L"Ổn định",
    L"Driver",
    L"Khởi động",
    L"Mạng",
    L"An ninh",
};

float EaseOutCubic(float t) noexcept {
    const float u = 1.0f - (std::clamp)(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

IDWriteTextFormat* CreateFmt(IDWriteFactory* dw,
                             float sizePx,
                             DWRITE_FONT_WEIGHT weight) noexcept {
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
        sizePx,
        L"vi-VN",
        &fmt
    );
    if (FAILED(hr) || !fmt) {
        hr = dw->CreateTextFormat(
            Theme::FONT_FAMILY_FALLBACK,
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            sizePx,
            L"vi-VN",
            &fmt
        );
    }
    if (SUCCEEDED(hr) && fmt) {
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteInlineObject* ellipsis = nullptr;
        if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(fmt, &ellipsis)) && ellipsis) {
            DWRITE_TRIMMING trim{};
            trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
            (void)fmt->SetTrimming(&trim, ellipsis);
            ellipsis->Release();
        }
    }
    return fmt;
}

ID2D1LinearGradientBrush* CreateVertGrad(ID2D1RenderTarget* rt,
                                         const D2D1_COLOR_F& topCol,
                                         const D2D1_COLOR_F& botCol) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, topCol},
        {1.0f, botCol},
    };
    ID2D1GradientStopCollection* coll = nullptr;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &coll)) || !coll) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(0.0f, 1.0f)
    );
    (void)rt->CreateLinearGradientBrush(props, coll, &br);
    coll->Release();
    return br;
}

void FillGradRoundRect(const UiResources& ui,
                       ID2D1LinearGradientBrush* br,
                       const D2D1_RECT_F& r,
                       float radius,
                       const D2D1_COLOR_F& fallback) noexcept {
    if (!ui.rt || r.right <= r.left || r.bottom <= r.top) {
        return;
    }
    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }
    if (br) {
        br->SetStartPoint(D2D1::Point2F(r.left, r.top));
        br->SetEndPoint(D2D1::Point2F(r.left, r.bottom));
        br->SetOpacity(op);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), br);
    } else {
        draw::FillRoundRect(ui, r, radius, fallback);
    }
}

void AddLineSeg(ID2D1GeometrySink* sink, float x1, float y1, float x2, float y2) noexcept {
    sink->BeginFigure(D2D1::Point2F(x1, y1), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(x2, y2));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
}

void AddRectWire(ID2D1GeometrySink* sink, float l, float t, float r, float b) noexcept {
    sink->BeginFigure(D2D1::Point2F(l, t), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(r, t));
    sink->AddLine(D2D1::Point2F(r, b));
    sink->AddLine(D2D1::Point2F(l, b));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
}

const wchar_t* HealthStateLabelVi(HealthState s) noexcept {
    switch (s) {
    case HealthState::Good:         return L"Tốt";
    case HealthState::Attention:    return L"Chú ý";
    case HealthState::ActionNeeded: return L"Cần xử lý";
    case HealthState::Unreadable:
    default:                        return L"Không đọc được";
    }
}

D2D1_COLOR_F HealthStateAccentColor(HealthState s) noexcept {
    switch (s) {
    case HealthState::Good:         return Theme::W53_HEALTH_OK;
    case HealthState::Attention:    return Theme::W53_HEALTH_WARN;
    case HealthState::ActionNeeded: return Theme::W53_HEALTH_CRIT;
    case HealthState::Unreadable:
    default:                        return Theme::W53_HEALTH_UNKNOWN;
    }
}

D2D1_COLOR_F HealthStatePillBg(HealthState s) noexcept {
    switch (s) {
    case HealthState::Good:         return Theme::RISK49_SAFE_BG;
    case HealthState::Attention:    return Theme::HC52_WARN_BG;
    case HealthState::ActionNeeded: return Theme::HC52_RISK_BG;
    case HealthState::Unreadable:
    default:                        return Theme::HC52_DRAWER_ROW_LOCKED;
    }
}

D2D1_COLOR_F HealthStatePillBorder(HealthState s) noexcept {
    switch (s) {
    case HealthState::Good:         return Theme::RISK49_SAFE_BORDER;
    case HealthState::Attention:    return Theme::HC52_WARN_BORDER;
    case HealthState::ActionNeeded: return Theme::HC52_RISK_BORDER;
    case HealthState::Unreadable:
    default:                        return Theme::HC52_CANVAS_BORDER;
    }
}

float EstimateWrappedTextHeight(std::wstring_view text, float availW, float lineH, float minH) noexcept {
    if (text.empty() || availW <= 40.0f) {
        return minH;
    }
    const float charsPerLine = (std::max)(14.0f, availW / 6.8f);
    int lines = 1;
    int curLen = 0;
    for (wchar_t ch : text) {
        if (ch == L'\n') {
            ++lines;
            curLen = 0;
        } else {
            ++curLen;
            if (static_cast<float>(curLen) >= charsPerLine) {
                ++lines;
                curLen = 0;
            }
        }
    }
    return (std::max)(minH, static_cast<float>((std::clamp)(lines, 1, 5)) * lineH + 14.0f);
}

} // namespace

HealthCheckSubView::HealthCheckSubView() {
    for (size_t i = 0; i < kHealthPartCount; ++i) {
        report_.parts[i].id = static_cast<HealthPartId>(i);
        report_.parts[i].title = kDefaultPartTitles[i];
        report_.parts[i].state = HealthState::Unreadable;
    }
}

HealthCheckSubView::~HealthCheckSubView() {
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

void HealthCheckSubView::SetCallbacks(HealthCheckSubViewCallbacks cb) {
    callbacks_ = std::move(cb);
}

void HealthCheckSubView::SetReport(const HealthCheckReport& report) {
    report_ = report;
    for (size_t i = 0; i < kHealthPartCount; ++i) {
        if (report_.parts[i].title.empty()) {
            report_.parts[i].title = kDefaultPartTitles[i];
        }
    }
    focusedActionIdx_ = -1;
}

void HealthCheckSubView::SetBusy(bool scanning,
                                 int step,
                                 int total,
                                 const std::wstring& stepLabel) {
    scanning_ = scanning;
    scanStep_ = step;
    scanTotal_ = total;
    scanStepLabel_ = stepLabel;
}

void HealthCheckSubView::SetShow30DayReminder(bool show) noexcept {
    show30DayReminder_ = show;
}

void HealthCheckSubView::SetShowNewBadge(bool show) noexcept {
    showNewBadge_ = show;
}

void HealthCheckSubView::EnsureIndependentResources(const UiResources& ui) noexcept {
    if (ui.factory && ui.factory != cachedFactory_) {
        ReleaseIndependentResources();
        cachedFactory_ = ui.factory;

        const D2D1_STROKE_STYLE_PROPERTIES solidProps = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND,
            2.0f,
            D2D1_DASH_STYLE_SOLID,
            0.0f
        );
        (void)cachedFactory_->CreateStrokeStyle(solidProps, nullptr, 0, &solidRoundStroke_);

        const float dashes[2] = {3.5f, 3.0f};
        const D2D1_STROKE_STYLE_PROPERTIES dashProps = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND,
            2.0f,
            D2D1_DASH_STYLE_CUSTOM,
            0.0f
        );
        (void)cachedFactory_->CreateStrokeStyle(dashProps, dashes, 2, &dashedStroke_);

        BuildPartGlyphGeometries(cachedFactory_);
    }

    if (ui.dw && ui.dw != cachedDw_) {
        SafeRelease(fmtTitle_);
        SafeRelease(fmtBody_);
        SafeRelease(fmtBodyBold_);
        SafeRelease(fmtSmall_);
        SafeRelease(fmtSmallBold_);
        cachedDw_ = ui.dw;

        fmtTitle_     = CreateFmt(cachedDw_, 15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fmtBody_      = CreateFmt(cachedDw_, 13.0f, DWRITE_FONT_WEIGHT_REGULAR);
        fmtBodyBold_  = CreateFmt(cachedDw_, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fmtSmall_     = CreateFmt(cachedDw_, 12.0f, DWRITE_FONT_WEIGHT_REGULAR);
        fmtSmallBold_ = CreateFmt(cachedDw_, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    }
}

void HealthCheckSubView::EnsureDeviceResources(const UiResources& ui) noexcept {
    if (!ui.rt) {
        return;
    }
    if (ui.rt == cachedRt_ && brPrimaryBtn_ && brPrimaryBtnHover_) {
        return;
    }
    ReleaseDeviceResources();
    cachedRt_ = ui.rt;
    brPrimaryBtn_      = CreateVertGrad(ui.rt, Theme::BTN_PRIMARY_TOP, Theme::BTN_PRIMARY_BOTTOM);
    brPrimaryBtnHover_ = CreateVertGrad(ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
}

void HealthCheckSubView::ReleaseIndependentResources() noexcept {
    for (auto*& g : partGlyphs_) {
        SafeRelease(g);
    }
    SafeRelease(solidRoundStroke_);
    SafeRelease(dashedStroke_);
    cachedFactory_ = nullptr;

    SafeRelease(fmtTitle_);
    SafeRelease(fmtBody_);
    SafeRelease(fmtBodyBold_);
    SafeRelease(fmtSmall_);
    SafeRelease(fmtSmallBold_);
    cachedDw_ = nullptr;
}

void HealthCheckSubView::ReleaseDeviceResources() noexcept {
    SafeRelease(brPrimaryBtn_);
    SafeRelease(brPrimaryBtnHover_);
    cachedRt_ = nullptr;
}

void HealthCheckSubView::BuildPartGlyphGeometries(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return;
    }
    for (size_t i = 0; i < kHealthPartCount; ++i) {
        SafeRelease(partGlyphs_[i]);
        ID2D1PathGeometry* geo = nullptr;
        if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
            continue;
        }
        ID2D1GeometrySink* sink = nullptr;
        if (FAILED(geo->Open(&sink)) || !sink) {
            geo->Release();
            continue;
        }

        switch (static_cast<HealthPartId>(i)) {
        case HealthPartId::Disk:
            // Stacked NVMe/SSD wafer deck (ZERO lightning)
            sink->BeginFigure(D2D1::Point2F(-6.5f, -2.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(0.0f, -6.0f));
            sink->AddLine(D2D1::Point2F(6.5f, -2.0f));
            sink->AddLine(D2D1::Point2F(0.0f, 2.0f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->BeginFigure(D2D1::Point2F(-6.5f, 2.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(0.0f, 5.8f));
            sink->AddLine(D2D1::Point2F(6.5f, 2.0f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            break;

        case HealthPartId::Battery:
            // Precision battery cell + terminal cap + charge bars (ZERO lightning)
            AddRectWire(sink, -6.8f, -4.0f, 4.8f, 4.0f);
            AddRectWire(sink, 4.8f, -1.8f, 7.0f, 1.8f);
            AddLineSeg(sink, -4.0f, -1.6f, -4.0f, 1.6f);
            AddLineSeg(sink, -1.0f, -1.6f, -1.0f, 1.6f);
            AddLineSeg(sink, 2.0f, -1.6f, 2.0f, 1.6f);
            break;

        case HealthPartId::MemoryHw:
            // Horizontal DIMM module + IC blocks + bottom contacts
            AddRectWire(sink, -7.2f, -3.6f, 7.2f, 2.6f);
            AddRectWire(sink, -4.8f, -1.6f, -2.2f, 0.8f);
            AddRectWire(sink, 2.2f, -1.6f, 4.8f, 0.8f);
            AddLineSeg(sink, -4.6f, 2.6f, -4.6f, 5.4f);
            AddLineSeg(sink, 0.0f, 2.6f, 0.0f, 5.4f);
            AddLineSeg(sink, 4.6f, 2.6f, 4.6f, 5.4f);
            break;

        case HealthPartId::Thermal:
            // Precision thermometer stem + bulb + scale ticks
            AddLineSeg(sink, -1.4f, -6.4f, -1.4f, 1.8f);
            AddLineSeg(sink, 1.4f, -6.4f, 1.4f, 1.8f);
            sink->BeginFigure(D2D1::Point2F(-1.4f, -6.4f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(1.4f, -6.4f), D2D1::SizeF(1.4f, 1.4f), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->BeginFigure(D2D1::Point2F(-2.8f, 3.6f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(2.8f, 3.6f), D2D1::SizeF(2.8f, 2.8f), 0.0f,
                D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
            sink->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(-2.8f, 3.6f), D2D1::SizeF(2.8f, 2.8f), 0.0f,
                D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            AddLineSeg(sink, 3.4f, -4.0f, 5.6f, -4.0f);
            AddLineSeg(sink, 3.4f, -1.2f, 5.6f, -1.2f);
            break;

        case HealthPartId::Stability:
            // Heartbeat / telemetry stability wave
            sink->BeginFigure(D2D1::Point2F(-7.2f, 0.5f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(-3.8f, 0.5f));
            sink->AddLine(D2D1::Point2F(-2.0f, -5.2f));
            sink->AddLine(D2D1::Point2F(0.6f, 5.2f));
            sink->AddLine(D2D1::Point2F(2.6f, -2.0f));
            sink->AddLine(D2D1::Point2F(4.0f, 0.5f));
            sink->AddLine(D2D1::Point2F(7.2f, 0.5f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            break;

        case HealthPartId::Drivers:
            // Processor/device silicon die + pins
            AddRectWire(sink, -4.5f, -4.5f, 4.5f, 4.5f);
            AddRectWire(sink, -1.8f, -1.8f, 1.8f, 1.8f);
            AddLineSeg(sink, -2.0f, -7.0f, -2.0f, -4.5f);
            AddLineSeg(sink, 2.0f, -7.0f, 2.0f, -4.5f);
            AddLineSeg(sink, -2.0f, 4.5f, -2.0f, 7.0f);
            AddLineSeg(sink, 2.0f, 4.5f, 2.0f, 7.0f);
            AddLineSeg(sink, -7.0f, 0.0f, -4.5f, 0.0f);
            AddLineSeg(sink, 4.5f, 0.0f, 7.0f, 0.0f);
            break;

        case HealthPartId::Boot:
            // Precision boot stopwatch dial + hands
            sink->BeginFigure(D2D1::Point2F(0.0f, -6.2f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(0.0f, 6.2f), D2D1::SizeF(6.2f, 6.2f), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
            sink->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(0.0f, -6.2f), D2D1::SizeF(6.2f, 6.2f), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            AddLineSeg(sink, 0.0f, -3.2f, 0.0f, 0.4f);
            AddLineSeg(sink, 0.0f, 0.4f, 2.8f, 1.8f);
            break;

        case HealthPartId::Network:
            // Concentric radio signal arcs + base point
            sink->BeginFigure(D2D1::Point2F(-6.4f, -1.4f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(6.4f, -1.4f), D2D1::SizeF(8.0f, 8.0f), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->BeginFigure(D2D1::Point2F(-3.8f, 1.6f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(3.8f, 1.6f), D2D1::SizeF(4.8f, 4.8f), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            AddRectWire(sink, -1.2f, 4.0f, 1.2f, 6.2f);
            break;

        case HealthPartId::SecurityInfo:
        default:
            // Architectural hexagonal shield + inner checkmark
            sink->BeginFigure(D2D1::Point2F(0.0f, -6.8f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(5.8f, -3.8f));
            sink->AddLine(D2D1::Point2F(5.2f, 1.8f));
            sink->AddLine(D2D1::Point2F(0.0f, 6.8f));
            sink->AddLine(D2D1::Point2F(-5.2f, 1.8f));
            sink->AddLine(D2D1::Point2F(-5.8f, -3.8f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->BeginFigure(D2D1::Point2F(-2.4f, 0.2f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(-0.6f, 2.2f));
            sink->AddLine(D2D1::Point2F(2.8f, -1.8f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }

        if (SUCCEEDED(sink->Close())) {
            partGlyphs_[i] = geo;
        } else {
            geo->Release();
        }
        sink->Release();
    }
}

void HealthCheckSubView::SelectPart(int partIndex, bool animateSlide) noexcept {
    const int clamped = (std::clamp)(partIndex, 0, static_cast<int>(kHealthPartCount) - 1);
    const bool changed = (clamped != selectedPartIndex_);
    selectedPartIndex_ = clamped;
    focusedActionIdx_ = -1;
    rightScroll_.ResetToTop();
    if (animateSlide && changed) {
        detailSlideActive_ = true;
        detailSlideElapsed_ = 0.0f;
    }
}

HealthCheckSubView::LayoutMetrics HealthCheckSubView::ComputeLayout(const D2D1_RECT_F& bounds) const {
    LayoutMetrics m{};
    const float x0 = bounds.left;
    const float x1 = (std::max)(x0 + 540.0f, bounds.right);
    const float y0 = bounds.top;
    const float y1 = (std::max)(y0 + 340.0f, bounds.bottom);
    const float totalW = x1 - x0;

    // 1. Top Summary Strip (~78px)
    m.topBarRect = D2D1::RectF(x0, y0, x1, y0 + kTopBarH);
    const float padX = 14.0f;
    const float btnH = 30.0f;
    const float btnY = y0 + (kTopBarH - btnH) * 0.5f;
    const float btnGap = 6.0f;
    const float wFolder = (totalW < 760.0f) ? 76.0f : 88.0f;
    const float wExport = (totalW < 760.0f) ? 84.0f : 96.0f;
    const float wRun    = (totalW < 760.0f) ? 122.0f : 142.0f;

    float rx = x1 - padX;
    m.btnOpenFolderRect  = D2D1::RectF(rx - wFolder, btnY, rx, btnY + btnH);
    rx = m.btnOpenFolderRect.left - btnGap;
    m.btnExportRect      = D2D1::RectF(rx - wExport, btnY, rx, btnY + btnH);
    rx = m.btnExportRect.left - btnGap;
    m.btnRunOrCancelRect = D2D1::RectF(rx - wRun, btnY, rx, btnY + btnH);

    const float textRight = (std::max)(x0 + padX + 120.0f, m.btnRunOrCancelRect.left - 12.0f);
    m.summaryLine1Rect = D2D1::RectF(x0 + padX, y0 + 12.0f, textRight, y0 + 38.0f);
    m.summaryLine2Rect = D2D1::RectF(x0 + padX, y0 + 40.0f, textRight, y0 + kTopBarH - 10.0f);

    // 2. Asymmetric 2-Column Split (~38% Left / ~62% Right)
    const float midTop = m.topBarRect.bottom + kSectionGap;
    const float midBot = (std::max)(midTop + 220.0f, y1);
    const float leftW = (std::clamp)(std::floor((totalW - kSectionGap) * 0.38f), 236.0f, 336.0f);
    m.leftPaneRect  = D2D1::RectF(x0, midTop, x0 + leftW, midBot);
    m.rightPaneRect = D2D1::RectF(m.leftPaneRect.right + kSectionGap, midTop, x1, midBot);

    // Left 9-Part Column
    {
        m.leftHeaderRect = D2D1::RectF(m.leftPaneRect.left, m.leftPaneRect.top, m.leftPaneRect.right, m.leftPaneRect.top + 34.0f);
        m.leftViewportRect = D2D1::RectF(
            m.leftPaneRect.left + 1.0f,
            m.leftHeaderRect.bottom + 1.0f,
            m.leftPaneRect.right - 10.0f,
            m.leftPaneRect.bottom - 2.0f
        );
        const float vpH = (std::max)(80.0f, m.leftViewportRect.bottom - m.leftViewportRect.top);
        const float rowGap = 4.0f;
        const float padY = 6.0f;
        const float rawRowH = std::floor((vpH - padY * 2.0f - rowGap * static_cast<float>(kHealthPartCount - 1)) /
                                         static_cast<float>(kHealthPartCount));
        const float rowH = (std::clamp)(rawRowH, 42.0f, 54.0f);
        const float scrollY = leftScroll_.CurrentY();

        float cy = m.leftViewportRect.top + padY - scrollY;
        const float startY = cy;
        const float rL = m.leftViewportRect.left + 8.0f;
        const float rR = m.leftViewportRect.right - 4.0f;
        for (size_t i = 0; i < kHealthPartCount; ++i) {
            m.partRowRects[i] = D2D1::RectF(rL, cy, rR, cy + rowH);
            cy += rowH + rowGap;
        }
        m.leftContentHeight = (std::max)(40.0f, (cy - startY) + padY);
        m.leftMaxScroll = (std::max)(0.0f, m.leftContentHeight - vpH);

        const float stR = m.leftPaneRect.right - 3.0f;
        const float stL = stR - kScrollbarW;
        m.leftScrollTrack = D2D1::RectF(stL, m.leftViewportRect.top + 4.0f, stR, m.leftViewportRect.bottom - 4.0f);
        if (m.leftMaxScroll > 0.5f) {
            const float trH = m.leftScrollTrack.bottom - m.leftScrollTrack.top;
            const float visR = (std::clamp)(vpH / m.leftContentHeight, 0.16f, 1.0f);
            const float thH = (std::max)(24.0f, trH * visR);
            const float sRatio = (std::clamp)(scrollY / m.leftMaxScroll, 0.0f, 1.0f);
            const float thTop = m.leftScrollTrack.top + (trH - thH) * sRatio;
            m.leftScrollThumb = D2D1::RectF(stL, thTop, stR, thTop + thH);
        }
    }

    // Right Detail Column
    {
        m.rightHeaderRect = D2D1::RectF(m.rightPaneRect.left, m.rightPaneRect.top, m.rightPaneRect.right, m.rightPaneRect.top + 54.0f);
        m.rightViewportRect = D2D1::RectF(
            m.rightPaneRect.left + 1.0f,
            m.rightHeaderRect.bottom + 1.0f,
            m.rightPaneRect.right - 12.0f,
            m.rightPaneRect.bottom - 2.0f
        );
        const float vpH = (std::max)(80.0f, m.rightViewportRect.bottom - m.rightViewportRect.top);
        const float scrollY = rightScroll_.CurrentY();
        const float cL = m.rightViewportRect.left + 14.0f;
        const float cR = m.rightViewportRect.right - 6.0f;
        const float cW = (std::max)(180.0f, cR - cL);

        const auto& part = report_.parts[static_cast<size_t>(selectedPartIndex_)];
        const std::wstring& bodyText = (part.state == HealthState::Unreadable && !part.unreadableReasonVi.empty())
            ? part.unreadableReasonVi
            : part.explanationVi;

        float cy = m.rightViewportRect.top + 12.0f - scrollY;
        const float startY = cy;

        // 1. Plain Explanation Card
        const float expH = EstimateWrappedTextHeight(
            bodyText.empty() ? L"Chưa có dữ liệu kiểm tra." : bodyText,
            cW - 24.0f,
            19.0f,
            48.0f
        );
        m.explainCardRect = D2D1::RectF(cL, cy, cR, cy + expH);
        cy += expH + 12.0f;

        // 2. Evidence Table Header + Rows
        m.evidenceHeaderRect = D2D1::RectF(cL, cy, cR, cy + 28.0f);
        cy += 28.0f;

        if (part.evidence.empty()) {
            cy += 42.0f;
        } else {
            m.evidenceRows.reserve(part.evidence.size());
            const float valColW = cW * 0.34f;
            for (size_t i = 0; i < part.evidence.size(); ++i) {
                const auto& ev = part.evidence[i];
                const bool tall = (ev.value.size() > 28u || ev.metric.size() > 30u || valColW < 110.0f);
                const float rh = tall ? 40.0f : 32.0f;
                m.evidenceRows.push_back({D2D1::RectF(cL, cy, cR, cy + rh), i});
                cy += rh;
            }
        }
        cy += 14.0f;

        // 3. C3 Action Chips
        if (!part.actions.empty()) {
            m.actionsSectionHeaderRect = D2D1::RectF(cL, cy, cR, cy + 20.0f);
            cy += 24.0f;

            float chipX = cL;
            const float chipH = 28.0f;
            const float chipGapX = 8.0f;
            const float chipGapY = 6.0f;
            for (size_t i = 0; i < part.actions.size(); ++i) {
                const auto& act = part.actions[i];
                const float estW = (std::clamp)(static_cast<float>(act.label.size()) * 7.2f + 26.0f, 88.0f, cW);
                if (chipX > cL && chipX + estW > cR) {
                    chipX = cL;
                    cy += chipH + chipGapY;
                }
                const float w = (std::min)(estW, cR - chipX);
                ActionChipRect acr{};
                acr.rect = D2D1::RectF(chipX, cy, chipX + w, cy + chipH);
                acr.kind = act.kind;
                acr.actionIndex = i;
                acr.clickable = (act.kind != HealthActionKind::AdviceOnly);
                m.actionChips.push_back(acr);
                chipX += w + chipGapX;
            }
            cy += chipH + 12.0f;
        }

        m.rightContentHeight = (std::max)(40.0f, (cy - startY) + 16.0f);
        m.rightMaxScroll = (std::max)(0.0f, m.rightContentHeight - vpH);

        const float stR = m.rightPaneRect.right - 3.0f;
        const float stL = stR - kScrollbarW;
        m.rightScrollTrack = D2D1::RectF(stL, m.rightViewportRect.top + 4.0f, stR, m.rightViewportRect.bottom - 4.0f);
        if (m.rightMaxScroll > 0.5f) {
            const float trH = m.rightScrollTrack.bottom - m.rightScrollTrack.top;
            const float visR = (std::clamp)(vpH / m.rightContentHeight, 0.14f, 1.0f);
            const float thH = (std::max)(26.0f, trH * visR);
            const float sRatio = (std::clamp)(scrollY / m.rightMaxScroll, 0.0f, 1.0f);
            const float thTop = m.rightScrollTrack.top + (trH - thH) * sRatio;
            m.rightScrollThumb = D2D1::RectF(stL, thTop, stR, thTop + thH);
        }
    }

    return m;
}

HealthCheckSubView::HitTarget HealthCheckSubView::HitTest(float x, float y, const LayoutMetrics& m) const {
    if (draw::PointInRect(x, y, m.topBarRect)) {
        if (draw::PointInRect(x, y, m.btnRunOrCancelRect)) {
            return {HitKind::BtnRunOrCancel, 0};
        }
        if (report_.valid && !scanning_ && draw::PointInRect(x, y, m.btnExportRect)) {
            return {HitKind::BtnExportReport, 0};
        }
        if (draw::PointInRect(x, y, m.btnOpenFolderRect)) {
            return {HitKind::BtnOpenReportsFolder, 0};
        }
        return {};
    }

    if (draw::PointInRect(x, y, m.leftPaneRect)) {
        if (m.leftMaxScroll > 0.5f) {
            const D2D1_RECT_F thumbHit = D2D1::RectF(
                m.leftScrollThumb.left - 4.0f, m.leftScrollThumb.top,
                m.leftScrollThumb.right + 3.0f, m.leftScrollThumb.bottom);
            if (draw::PointInRect(x, y, thumbHit)) {
                return {HitKind::LeftScrollbarThumb, 0};
            }
            const D2D1_RECT_F trackHit = D2D1::RectF(
                m.leftScrollTrack.left - 4.0f, m.leftScrollTrack.top,
                m.leftScrollTrack.right + 3.0f, m.leftScrollTrack.bottom);
            if (draw::PointInRect(x, y, trackHit)) {
                return {HitKind::LeftScrollbarTrack, 0};
            }
        }
        if (draw::PointInRect(x, y, m.leftViewportRect)) {
            for (int i = 0; i < static_cast<int>(kHealthPartCount); ++i) {
                if (draw::PointInRect(x, y, m.partRowRects[static_cast<size_t>(i)])) {
                    return {HitKind::PartRow, i};
                }
            }
        }
        return {};
    }

    if (draw::PointInRect(x, y, m.rightPaneRect)) {
        if (m.rightMaxScroll > 0.5f) {
            const D2D1_RECT_F thumbHit = D2D1::RectF(
                m.rightScrollThumb.left - 4.0f, m.rightScrollThumb.top,
                m.rightScrollThumb.right + 3.0f, m.rightScrollThumb.bottom);
            if (draw::PointInRect(x, y, thumbHit)) {
                return {HitKind::RightScrollbarThumb, 0};
            }
            const D2D1_RECT_F trackHit = D2D1::RectF(
                m.rightScrollTrack.left - 4.0f, m.rightScrollTrack.top,
                m.rightScrollTrack.right + 3.0f, m.rightScrollTrack.bottom);
            if (draw::PointInRect(x, y, trackHit)) {
                return {HitKind::RightScrollbarTrack, 0};
            }
        }
        if (draw::PointInRect(x, y, m.rightViewportRect)) {
            for (size_t i = 0; i < m.actionChips.size(); ++i) {
                if (m.actionChips[i].clickable && draw::PointInRect(x, y, m.actionChips[i].rect)) {
                    return {HitKind::ActionChip, static_cast<int>(i)};
                }
            }
        }
    }

    return {};
}

void HealthCheckSubView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }
    EnsureIndependentResources(ui);
    EnsureDeviceResources(ui);

    lastBounds_ = bounds;
    hasLastBounds_ = true;

    LayoutMetrics m = ComputeLayout(bounds);
    leftScroll_.SetMaxScroll(m.leftMaxScroll);
    rightScroll_.SetMaxScroll(m.rightMaxScroll);
    m = ComputeLayout(bounds);

    ui.rt->PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_ALIASED);

    RenderTopBar(ui, m);
    RenderLeftPartList(ui, m);
    RenderRightDetail(ui, m);

    ui.rt->PopAxisAlignedClip();
}

void HealthCheckSubView::RenderTopBar(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.topBarRect;
    draw::FillRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BG);
    draw::DrawRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_CANVAS_BORDER, 1.0f);

    // Line 1: Plain Vietnamese summary sentence (ZERO fake score!) + optional "Mới" chip
    std::wstring line1;
    if (scanning_) {
        line1 = L"Đang khám sức khỏe hệ thống (" + std::to_wstring(scanStep_) + L"/" +
                std::to_wstring((std::max)(1, scanTotal_)) + L")...";
    } else if (report_.valid && !report_.summarySentenceVi.empty()) {
        line1 = report_.summarySentenceVi;
    } else {
        line1 = L"Chưa có kết quả khám máy — bấm \"Khám sức khỏe máy\" để kiểm tra 9 thành phần thật.";
    }

    constexpr float kNewChipW = 36.0f;
    constexpr float kNewChipGap = 8.0f;
    const float line1MaxR = showNewBadge_
        ? (std::max)(m.summaryLine1Rect.left + 80.0f, m.summaryLine1Rect.right - kNewChipW - kNewChipGap)
        : m.summaryLine1Rect.right;
    DrawTextNoSnap(
        ui,
        line1,
        fmtTitle_,
        D2D1::RectF(m.summaryLine1Rect.left, m.summaryLine1Rect.top, line1MaxR, m.summaryLine1Rect.bottom),
        Theme::TEXT_PRIMARY
    );

    if (showNewBadge_) {
        const float availW = (std::max)(1.0f, line1MaxR - m.summaryLine1Rect.left);
        const float measuredW = (std::min)(
            availW,
            draw::MeasureTextWidth(ui, line1, fmtTitle_ ? fmtTitle_ : ui.fontHeading, availW)
        );
        const float chipL = (std::min)(m.summaryLine1Rect.right - kNewChipW,
                                       m.summaryLine1Rect.left + measuredW + kNewChipGap);
        const float cy = (m.summaryLine1Rect.top + m.summaryLine1Rect.bottom) * 0.5f;
        const D2D1_RECT_F chipR = D2D1::RectF(chipL, cy - 9.0f, chipL + kNewChipW, cy + 9.0f);
        draw::FillRoundRect(ui, chipR, 6.0f, Theme::W53_NEW_BG);
        draw::DrawRoundRect(ui, chipR, 6.0f, Theme::W53_NEW_BORDER, 1.0f);
        DrawTextNoSnap(ui, L"Mới", fmtSmallBold_, chipR, Theme::W53_NEW_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    // Line 2: Step label OR last scan timestamp + trend + 30-day reminder
    std::wstring line2;
    D2D1_COLOR_F line2Col = Theme::TEXT_SECONDARY;
    if (scanning_) {
        line2 = scanStepLabel_.empty()
            ? L"Đang đọc cảm biến, SMART ổ đĩa và nhật ký sự cố từ Windows (100% chỉ đọc)..."
            : scanStepLabel_;
        line2Col = Theme::ACCENT_TEXT;
    } else if (report_.valid) {
        if (!report_.scannedAt.empty()) {
            line2 = L"Lần quét gần nhất: " + report_.scannedAt;
        }
        if (!report_.trendNoteVi.empty()) {
            if (!line2.empty()) {
                line2 += L"  •  ";
            }
            line2 += report_.trendNoteVi;
        }
        if (show30DayReminder_) {
            if (!line2.empty()) {
                line2 += L"  •  ";
            }
            line2 += L"Đã hơn 30 ngày chưa kiểm tra định kỳ";
            line2Col = Theme::W53_HEALTH_WARN;
        }
        if (line2.empty()) {
            line2 = L"Tốt: " + std::to_wstring(report_.goodCount) +
                    L"  •  Chú ý: " + std::to_wstring(report_.attentionCount) +
                    L"  •  Cần xử lý: " + std::to_wstring(report_.actionCount);
        }
    } else if (show30DayReminder_) {
        line2 = L"Gợi ý: nên khám sức khỏe máy định kỳ mỗi 30 ngày để phát hiện sớm lỗi ổ đĩa hoặc pin.";
        line2Col = Theme::W53_HEALTH_WARN;
    } else {
        line2 = L"100% chỉ đọc — không tự sửa máy, không chấm điểm ảo, báo trung thực cảm biến.";
    }
    DrawTextNoSnap(ui, line2, fmtSmall_, m.summaryLine2Rect, line2Col);

    // Action buttons
    if (scanning_) {
        const bool hov = (hover_.kind == HitKind::BtnRunOrCancel);
        draw::FillRoundRect(ui, m.btnRunOrCancelRect, 8.0f, hov ? Theme::HC52_RISK_BG : Theme::BG_CARD);
        draw::DrawRoundRect(ui, m.btnRunOrCancelRect, 8.0f, Theme::HC52_RISK_BORDER, 1.0f);
        DrawTextNoSnap(ui, L"Hủy kiểm tra", fmtSmallBold_, m.btnRunOrCancelRect,
                       Theme::HC52_RISK_ACCENT, DWRITE_TEXT_ALIGNMENT_CENTER);
    } else {
        const bool hov = (hover_.kind == HitKind::BtnRunOrCancel);
        FillGradRoundRect(
            ui,
            hov ? brPrimaryBtnHover_ : brPrimaryBtn_,
            m.btnRunOrCancelRect,
            8.0f,
            Theme::ACCENT_PRIMARY
        );
        DrawTextNoSnap(ui, L"Khám sức khỏe máy", fmtSmallBold_, m.btnRunOrCancelRect,
                       Theme::TEXT_ON_ACCENT, DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    const bool canExport = (report_.valid && !scanning_);
    if (canExport) {
        draw::DrawSecondaryButton(
            ui, m.btnExportRect, L"Xuất báo cáo",
            hover_.kind == HitKind::BtnExportReport,
            pressed_.kind == HitKind::BtnExportReport,
            8.0f
        );
    } else {
        draw::FillRoundRect(ui, m.btnExportRect, 8.0f, Theme::HC52_DRAWER_ROW_LOCKED);
        draw::DrawRoundRect(ui, m.btnExportRect, 8.0f, Theme::HC52_CANVAS_BORDER, 1.0f);
        DrawTextNoSnap(ui, L"Xuất báo cáo", fmtSmall_, m.btnExportRect, Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    draw::DrawSecondaryButton(
        ui, m.btnOpenFolderRect, L"Mở thư mục",
        hover_.kind == HitKind::BtnOpenReportsFolder,
        pressed_.kind == HitKind::BtnOpenReportsFolder,
        8.0f
    );
}

void HealthCheckSubView::RenderLeftPartList(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.leftPaneRect;
    draw::FillRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_CANVAS_BG);
    draw::DrawRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_CANVAS_BORDER, 1.0f);

    // Header
    const std::wstring hdrTxt = report_.valid
        ? (L"9 thành phần  •  " + std::to_wstring(report_.goodCount) + L" tốt")
        : L"9 thành phần hệ thống";
    DrawTextNoSnap(
        ui, hdrTxt, fmtSmallBold_,
        D2D1::RectF(m.leftHeaderRect.left + 12.0f, m.leftHeaderRect.top, m.leftHeaderRect.right - 12.0f, m.leftHeaderRect.bottom),
        Theme::W53_SPEC_KEY_TEXT
    );
    draw::DrawLine(ui, r.left + 10.0f, m.leftHeaderRect.bottom, r.right - 10.0f, m.leftHeaderRect.bottom, Theme::W53_SPEC_DIVIDER, 1.0f);

    ui.rt->PushAxisAlignedClip(m.leftViewportRect, D2D1_ANTIALIAS_MODE_ALIASED);

    for (size_t i = 0; i < kHealthPartCount; ++i) {
        const D2D1_RECT_F& rowR = m.partRowRects[i];
        if (rowR.bottom < m.leftViewportRect.top - 2.0f || rowR.top > m.leftViewportRect.bottom + 2.0f) {
            continue;
        }
        const auto& part = report_.parts[i];
        const bool isSel = (selectedPartIndex_ == static_cast<int>(i));
        const bool isHov = (hover_.kind == HitKind::PartRow && hover_.index == static_cast<int>(i));
        const bool isKeyFoc = (keyboardFocusArea_ == 1 && isSel);

        D2D1_COLOR_F rowBg = Theme::HC52_DRAWER_BG;
        if (isSel) {
            rowBg = Theme::HC52_NODE_BG_SELECTED;
        } else if (isHov) {
            rowBg = Theme::HC52_DRAWER_ROW_HOVER;
        }
        draw::FillRoundRect(ui, rowR, 9.0f, rowBg);
        draw::DrawRoundRect(
            ui, rowR, 9.0f,
            isKeyFoc ? Theme::HC52_FOCUS_RING : (isSel ? Theme::HC52_CHIP_ACTIVE_BORDER : Theme::W53_SPEC_DIVIDER),
            isKeyFoc ? 1.8f : 1.0f
        );

        if (isSel) {
            draw::FillRoundRect(
                ui,
                D2D1::RectF(rowR.left + 2.0f, rowR.top + 8.0f, rowR.left + 5.0f, rowR.bottom - 8.0f),
                1.5f,
                Theme::VERTICAL_BAR_ACTIVE
            );
        }

        // Line-style state ring + bespoke cached vector glyph
        const float cy = (rowR.top + rowR.bottom) * 0.5f;
        const float cx = rowR.left + 25.0f;
        constexpr float ringR = 13.5f;
        const D2D1_COLOR_F stateCol = HealthStateAccentColor(part.state);

        draw::FillCircle(ui, cx, cy, ringR, Theme::HC52_DRAWER_BG);
        if (part.state == HealthState::Good) {
            draw::DrawCircle(ui, cx, cy, ringR, stateCol, 2.0f);
        } else if (part.state == HealthState::Attention) {
            draw::DrawCircle(ui, cx, cy, ringR, Theme::HC52_STROKE_IDLE, 1.2f);
            DrawArcSegment(ui, cx, cy, ringR, -90.0f, 220.0f, stateCol, 2.0f);
        } else if (part.state == HealthState::ActionNeeded) {
            const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, stateCol);
            if (eff.a > 0.001f) {
                ui.brush->SetColor(eff);
                ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), ringR, ringR), ui.brush, 1.9f, dashedStroke_);
            }
            const float dx = cx + ringR * 0.72f;
            const float dy = cy - ringR * 0.72f;
            draw::FillCircle(ui, dx, dy, 4.2f, Theme::HC52_DRAWER_BG);
            draw::FillCircle(ui, dx, dy, 2.8f, stateCol);
        } else {
            draw::DrawCircle(ui, cx, cy, ringR, stateCol, 1.0f);
        }

        if (partGlyphs_[i]) {
            const D2D1_COLOR_F glyphEff = draw::ApplyContentAlpha(
                ui,
                (part.state == HealthState::Unreadable) ? Theme::HC52_GLYPH_MUTED : (isSel ? Theme::HC52_GLYPH_ACTIVE : Theme::HC52_GLYPH_IDLE)
            );
            if (glyphEff.a > 0.001f) {
                D2D1::Matrix3x2F prevTx{};
                ui.rt->GetTransform(&prevTx);
                ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * prevTx);
                ui.brush->SetColor(glyphEff);
                ui.rt->DrawGeometry(partGlyphs_[i], ui.brush, 1.5f, solidRoundStroke_);
                ui.rt->SetTransform(prevTx);
            }
        }

        // Right mandatory Vietnamese state text label
        const wchar_t* stateLbl = HealthStateLabelVi(part.state);
        const float lblW = (part.state == HealthState::Unreadable) ? 94.0f : 68.0f;
        const D2D1_RECT_F stateR = D2D1::RectF(rowR.right - 8.0f - lblW, rowR.top, rowR.right - 8.0f, rowR.bottom);
        DrawTextNoSnap(ui, stateLbl, fmtSmallBold_, stateR, stateCol, DWRITE_TEXT_ALIGNMENT_TRAILING);

        // Part title
        const D2D1_RECT_F titleR = D2D1::RectF(cx + ringR + 10.0f, rowR.top, stateR.left - 6.0f, rowR.bottom);
        DrawTextNoSnap(
            ui,
            part.title.empty() ? std::wstring_view(kDefaultPartTitles[i]) : std::wstring_view(part.title),
            isSel ? fmtBodyBold_ : fmtBody_,
            titleR,
            isSel ? Theme::HC52_CHIP_ACTIVE_TEXT : Theme::TEXT_PRIMARY
        );
    }

    ui.rt->PopAxisAlignedClip();

    if (m.leftMaxScroll > 0.5f) {
        const bool activeBar = draggingLeftScroll_ || hover_.kind == HitKind::LeftScrollbarThumb;
        draw::FillRoundRect(ui, m.leftScrollThumb, kScrollbarW * 0.5f,
                            activeBar ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
    }
}

void HealthCheckSubView::RenderRightDetail(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.rightPaneRect;
    draw::FillRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BG);
    draw::DrawRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BORDER, 1.0f);

    float slideX = 0.0f;
    if (detailSlideActive_) {
        const float t = EaseOutCubic(detailSlideElapsed_ / kDetailSlideDurSec);
        slideX = (1.0f - t) * 16.0f;
    }

    const auto& part = report_.parts[static_cast<size_t>(selectedPartIndex_)];

    ui.rt->PushAxisAlignedClip(
        D2D1::RectF(r.left + 1.0f, r.top + 1.0f, r.right - 1.0f, r.bottom - 1.0f),
        D2D1_ANTIALIAS_MODE_ALIASED
    );

    // Header: Selected part title + status text badge
    const D2D1_RECT_F& hdr = m.rightHeaderRect;
    const wchar_t* stLbl = HealthStateLabelVi(part.state);
    const float badgeW = (part.state == HealthState::Unreadable) ? 108.0f : 82.0f;
    const D2D1_RECT_F stBadgeR = D2D1::RectF(
        hdr.right - 14.0f - badgeW,
        hdr.top + 15.0f,
        hdr.right - 14.0f,
        hdr.top + 39.0f
    );
    draw::FillRoundRect(ui, stBadgeR, 7.0f, HealthStatePillBg(part.state));
    draw::DrawRoundRect(ui, stBadgeR, 7.0f, HealthStatePillBorder(part.state), 1.0f);
    DrawTextNoSnap(ui, stLbl, fmtSmallBold_, stBadgeR, HealthStateAccentColor(part.state), DWRITE_TEXT_ALIGNMENT_CENTER);

    DrawTextNoSnap(
        ui,
        part.title.empty() ? std::wstring_view(kDefaultPartTitles[static_cast<size_t>(selectedPartIndex_)])
                           : std::wstring_view(part.title),
        fmtTitle_,
        D2D1::RectF(hdr.left + 14.0f + slideX, hdr.top + 8.0f, stBadgeR.left - 10.0f, hdr.top + 32.0f),
        Theme::TEXT_PRIMARY
    );
    DrawTextNoSnap(
        ui,
        L"Chi tiết bằng chứng đo thực tế từ hệ thống",
        fmtSmall_,
        D2D1::RectF(hdr.left + 14.0f + slideX, hdr.top + 32.0f, stBadgeR.left - 10.0f, hdr.bottom - 4.0f),
        Theme::W53_SPEC_KEY_TEXT
    );
    draw::DrawLine(ui, hdr.left + 10.0f, hdr.bottom, hdr.right - 10.0f, hdr.bottom, Theme::W53_SPEC_DIVIDER, 1.0f);

    // Scrollable Detail Body
    ui.rt->PushAxisAlignedClip(m.rightViewportRect, D2D1_ANTIALIAS_MODE_ALIASED);

    // 1. Plain Vietnamese explanation card
    {
        D2D1_RECT_F er = m.explainCardRect;
        er.left += slideX;
        er.right += slideX;
        draw::FillRoundRect(ui, er, 10.0f, Theme::W53_SPEC_GROUP_BG);
        draw::DrawRoundRect(ui, er, 10.0f, Theme::W53_SPEC_DIVIDER, 1.0f);

        std::wstring expText;
        if (!report_.valid) {
            expText = L"Bấm \"Khám sức khỏe máy\" ở thanh trên để kiểm tra trực tiếp phần cứng và Windows.";
        } else if (part.state == HealthState::Unreadable && !part.unreadableReasonVi.empty()) {
            expText = part.unreadableReasonVi;
        } else if (!part.explanationVi.empty()) {
            expText = part.explanationVi;
        } else {
            expText = L"Không phát hiện dấu hiệu bất thường trên thành phần này.";
        }

        DrawTextNoSnap(
            ui, expText, fmtBody_,
            D2D1::RectF(er.left + 12.0f, er.top + 8.0f, er.right - 12.0f, er.bottom - 8.0f),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            true
        );
    }

    // 2. Structured Evidence Table (Chỉ số | Giá trị | Ngưỡng)
    {
        D2D1_RECT_F th = m.evidenceHeaderRect;
        th.left += slideX;
        th.right += slideX;
        draw::FillRoundRect(ui, th, 7.0f, Theme::W53_SPEC_GROUP_BG);

        const float tw = (std::max)(120.0f, th.right - th.left);
        const float col0 = th.left + 10.0f;
        const float col1 = th.left + tw * 0.38f;
        const float col2 = th.left + tw * 0.72f;
        const float colR = th.right - 10.0f;

        DrawTextNoSnap(ui, L"Chỉ số", fmtSmallBold_, D2D1::RectF(col0, th.top, col1 - 6.0f, th.bottom), Theme::W53_SPEC_KEY_TEXT);
        DrawTextNoSnap(ui, L"Giá trị", fmtSmallBold_, D2D1::RectF(col1, th.top, col2 - 6.0f, th.bottom), Theme::W53_SPEC_KEY_TEXT);
        DrawTextNoSnap(ui, L"Ngưỡng", fmtSmallBold_, D2D1::RectF(col2, th.top, colR, th.bottom), Theme::W53_SPEC_KEY_TEXT);

        if (part.evidence.empty()) {
            const D2D1_RECT_F emptyR = D2D1::RectF(col0, th.bottom + 4.0f, colR, th.bottom + 40.0f);
            DrawTextNoSnap(
                ui,
                L"Chưa có dữ liệu bằng chứng cho thành phần này.",
                fmtSmall_,
                emptyR,
                Theme::TEXT_MUTED
            );
        } else {
            for (const auto& evLayout : m.evidenceRows) {
                D2D1_RECT_F rr = evLayout.rect;
                rr.left += slideX;
                rr.right += slideX;
                if (rr.bottom < m.rightViewportRect.top - 4.0f || rr.top > m.rightViewportRect.bottom + 4.0f) {
                    continue;
                }
                const auto& ev = part.evidence[evLayout.evidenceIndex];
                const D2D1_COLOR_F valCol = (ev.state == HealthState::Good)
                    ? Theme::TEXT_PRIMARY
                    : HealthStateAccentColor(ev.state);

                DrawTextNoSnap(
                    ui, ev.metric, fmtSmall_,
                    D2D1::RectF(col0, rr.top + 2.0f, col1 - 6.0f, rr.bottom - 2.0f),
                    Theme::W53_SPEC_KEY_TEXT,
                    DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true
                );
                DrawTextNoSnap(
                    ui, ev.value, fmtSmallBold_,
                    D2D1::RectF(col1, rr.top + 2.0f, col2 - 6.0f, rr.bottom - 2.0f),
                    valCol,
                    DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true
                );
                DrawTextNoSnap(
                    ui, ev.threshold.empty() ? std::wstring_view(L"—") : std::wstring_view(ev.threshold),
                    fmtSmall_,
                    D2D1::RectF(col2, rr.top + 2.0f, colR, rr.bottom - 2.0f),
                    Theme::TEXT_SECONDARY,
                    DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true
                );
                draw::DrawLine(ui, rr.left + 4.0f, rr.bottom, rr.right - 4.0f, rr.bottom, Theme::W53_SPEC_DIVIDER, 1.0f);
            }
        }
    }

    // 3. C3 Action Chips (clickable jump chips + plain advice chips; ZERO fake auto-fix!)
    if (!m.actionChips.empty()) {
        D2D1_RECT_F ah = m.actionsSectionHeaderRect;
        ah.left += slideX;
        ah.right += slideX;
        DrawTextNoSnap(ui, L"Gợi ý tiếp theo", fmtSmallBold_, ah, Theme::W53_SPEC_KEY_TEXT);

        for (size_t i = 0; i < m.actionChips.size(); ++i) {
            const auto& chip = m.actionChips[i];
            D2D1_RECT_F cr = chip.rect;
            cr.left += slideX;
            cr.right += slideX;
            const std::wstring& lbl = part.actions[chip.actionIndex].label;

            if (chip.clickable) {
                const bool hov = (hover_.kind == HitKind::ActionChip && hover_.index == static_cast<int>(i));
                const bool prs = (pressed_.kind == HitKind::ActionChip && pressed_.index == static_cast<int>(i));
                const bool keyFoc = (keyboardFocusArea_ == 2 && focusedActionIdx_ == static_cast<int>(i));
                draw::FillRoundRect(
                    ui, cr, 8.0f,
                    prs ? Theme::HC52_CHIP_ACTIVE_BG : (hov ? Theme::HC52_DRAWER_ROW_HOVER : Theme::W53_BANNER_BG)
                );
                draw::DrawRoundRect(
                    ui, cr, 8.0f,
                    keyFoc ? Theme::HC52_FOCUS_RING : Theme::W53_BANNER_BORDER,
                    keyFoc ? 1.8f : 1.0f
                );
                DrawTextNoSnap(ui, lbl, fmtSmallBold_, cr, Theme::W53_BANNER_ACCENT, DWRITE_TEXT_ALIGNMENT_CENTER);
            } else {
                draw::FillRoundRect(ui, cr, 8.0f, Theme::W53_SPEC_GROUP_BG);
                draw::DrawRoundRect(ui, cr, 8.0f, Theme::W53_SPEC_DIVIDER, 1.0f);
                DrawTextNoSnap(ui, lbl, fmtSmall_, cr, Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER);
            }
        }
    }

    ui.rt->PopAxisAlignedClip();

    if (m.rightMaxScroll > 0.5f) {
        const bool activeBar = draggingRightScroll_ || hover_.kind == HitKind::RightScrollbarThumb;
        draw::FillRoundRect(ui, m.rightScrollThumb, kScrollbarW * 0.5f,
                            activeBar ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
    }

    ui.rt->PopAxisAlignedClip();
}

void HealthCheckSubView::DrawArcSegment(const UiResources& ui,
                                        float cx,
                                        float cy,
                                        float radius,
                                        float startDeg,
                                        float sweepDeg,
                                        const D2D1_COLOR_F& color,
                                        float strokeW) const noexcept {
    if (!ui.rt || !ui.brush || radius <= 0.5f || std::fabs(sweepDeg) < 0.5f) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(eff);

    const int segs = (std::clamp)(static_cast<int>(std::ceil(std::fabs(sweepDeg) / 12.0f)), 4, 32);
    float prevRad = startDeg * (kPi / 180.0f);
    D2D1_POINT_2F prevPt = D2D1::Point2F(cx + std::cos(prevRad) * radius, cy + std::sin(prevRad) * radius);
    for (int s = 1; s <= segs; ++s) {
        const float deg = startDeg + sweepDeg * (static_cast<float>(s) / static_cast<float>(segs));
        const float rad = deg * (kPi / 180.0f);
        const D2D1_POINT_2F curPt = D2D1::Point2F(cx + std::cos(rad) * radius, cy + std::sin(rad) * radius);
        ui.rt->DrawLine(prevPt, curPt, ui.brush, strokeW, solidRoundStroke_);
        prevPt = curPt;
    }
}

void HealthCheckSubView::DrawTextNoSnap(const UiResources& ui,
                                        std::wstring_view text,
                                        IDWriteTextFormat* fmt,
                                        const D2D1_RECT_F& rect,
                                        const D2D1_COLOR_F& color,
                                        DWRITE_TEXT_ALIGNMENT hAlign,
                                        DWRITE_PARAGRAPH_ALIGNMENT vAlign,
                                        bool wordWrap) const noexcept {
    IDWriteTextFormat* useFmt = fmt ? fmt : ui.fontSmall;
    if (!ui.rt || !ui.brush || !useFmt || text.empty() ||
        rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }

    const DWRITE_TEXT_ALIGNMENT prevH = useFmt->GetTextAlignment();
    const DWRITE_PARAGRAPH_ALIGNMENT prevV = useFmt->GetParagraphAlignment();
    const DWRITE_WORD_WRAPPING prevWrap = useFmt->GetWordWrapping();

    useFmt->SetTextAlignment(hAlign);
    useFmt->SetParagraphAlignment(vAlign);
    useFmt->SetWordWrapping(wordWrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);

    ui.brush->SetColor(eff);
    ui.rt->DrawText(
        text.data(),
        static_cast<UINT32>(text.size()),
        useFmt,
        rect,
        ui.brush,
        D2D1_DRAW_TEXT_OPTIONS_NO_SNAP | D2D1_DRAW_TEXT_OPTIONS_CLIP
    );

    useFmt->SetTextAlignment(prevH);
    useFmt->SetParagraphAlignment(prevV);
    useFmt->SetWordWrapping(prevWrap);
}

bool HealthCheckSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    const LayoutMetrics m = ComputeLayout(bounds);

    if (draggingLeftScroll_ && m.leftMaxScroll > 0.5f) {
        const float trH = m.leftScrollTrack.bottom - m.leftScrollTrack.top;
        const float thH = m.leftScrollThumb.bottom - m.leftScrollThumb.top;
        const float travel = (std::max)(1.0f, trH - thH);
        const float topY = (std::clamp)(y - dragGrabOffsetY_, m.leftScrollTrack.top, m.leftScrollTrack.top + travel);
        leftScroll_.SetMaxScroll(m.leftMaxScroll);
        leftScroll_.SetDragTarget(((topY - m.leftScrollTrack.top) / travel) * m.leftMaxScroll);
        return true;
    }

    if (draggingRightScroll_ && m.rightMaxScroll > 0.5f) {
        const float trH = m.rightScrollTrack.bottom - m.rightScrollTrack.top;
        const float thH = m.rightScrollThumb.bottom - m.rightScrollThumb.top;
        const float travel = (std::max)(1.0f, trH - thH);
        const float topY = (std::clamp)(y - dragGrabOffsetY_, m.rightScrollTrack.top, m.rightScrollTrack.top + travel);
        rightScroll_.SetMaxScroll(m.rightMaxScroll);
        rightScroll_.SetDragTarget(((topY - m.rightScrollTrack.top) / travel) * m.rightMaxScroll);
        return true;
    }

    const HitTarget prev = hover_;
    hover_ = draw::PointInRect(x, y, bounds) ? HitTest(x, y, m) : HitTarget{};
    return hover_ != prev;
}

bool HealthCheckSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitTarget h = HitTest(x, y, m);
    hover_ = h;
    pressed_ = h;

    if (h.kind == HitKind::LeftScrollbarThumb && m.leftMaxScroll > 0.5f) {
        draggingLeftScroll_ = true;
        dragGrabOffsetY_ = y - m.leftScrollThumb.top;
        return true;
    }
    if (h.kind == HitKind::LeftScrollbarTrack && m.leftMaxScroll > 0.5f) {
        const float trH = m.leftScrollTrack.bottom - m.leftScrollTrack.top;
        const float thH = m.leftScrollThumb.bottom - m.leftScrollThumb.top;
        const float travel = (std::max)(1.0f, trH - thH);
        const float topY = (std::clamp)(y - thH * 0.5f, m.leftScrollTrack.top, m.leftScrollTrack.top + travel);
        leftScroll_.SetMaxScroll(m.leftMaxScroll);
        leftScroll_.SetDragTarget(((topY - m.leftScrollTrack.top) / travel) * m.leftMaxScroll);
        draggingLeftScroll_ = true;
        dragGrabOffsetY_ = thH * 0.5f;
        return true;
    }
    if (h.kind == HitKind::RightScrollbarThumb && m.rightMaxScroll > 0.5f) {
        draggingRightScroll_ = true;
        dragGrabOffsetY_ = y - m.rightScrollThumb.top;
        return true;
    }
    if (h.kind == HitKind::RightScrollbarTrack && m.rightMaxScroll > 0.5f) {
        const float trH = m.rightScrollTrack.bottom - m.rightScrollTrack.top;
        const float thH = m.rightScrollThumb.bottom - m.rightScrollThumb.top;
        const float travel = (std::max)(1.0f, trH - thH);
        const float topY = (std::clamp)(y - thH * 0.5f, m.rightScrollTrack.top, m.rightScrollTrack.top + travel);
        rightScroll_.SetMaxScroll(m.rightMaxScroll);
        rightScroll_.SetDragTarget(((topY - m.rightScrollTrack.top) / travel) * m.rightMaxScroll);
        draggingRightScroll_ = true;
        dragGrabOffsetY_ = thH * 0.5f;
        return true;
    }

    return h.kind != HitKind::None;
}

bool HealthCheckSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    if (draggingLeftScroll_ || draggingRightScroll_) {
        draggingLeftScroll_ = false;
        draggingRightScroll_ = false;
        pressed_ = {};
        return true;
    }

    const HitTarget wasPressed = pressed_;
    pressed_ = {};
    if (wasPressed.kind == HitKind::None) {
        return false;
    }

    const LayoutMetrics m = ComputeLayout(bounds);
    const HitTarget nowHit = HitTest(x, y, m);
    hover_ = nowHit;
    if (nowHit != wasPressed) {
        return true;
    }

    switch (wasPressed.kind) {
    case HitKind::BtnRunOrCancel:
        if (scanning_) {
            if (callbacks_.onCancelHealthCheck) {
                callbacks_.onCancelHealthCheck();
            }
        } else if (callbacks_.onRunHealthCheck) {
            callbacks_.onRunHealthCheck();
        }
        break;
    case HitKind::BtnExportReport:
        if (report_.valid && !scanning_ && callbacks_.onExportReport) {
            callbacks_.onExportReport();
        }
        break;
    case HitKind::BtnOpenReportsFolder:
        if (callbacks_.onOpenReportsFolder) {
            callbacks_.onOpenReportsFolder();
        }
        break;
    case HitKind::PartRow:
        keyboardFocusArea_ = 0;
        SelectPart(wasPressed.index, true);
        break;
    case HitKind::ActionChip:
        if (wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < m.actionChips.size()) {
            const auto& chip = m.actionChips[static_cast<size_t>(wasPressed.index)];
            if (chip.clickable && callbacks_.onActionChipClicked) {
                callbacks_.onActionChipClicked(chip.kind);
            }
        }
        break;
    default:
        break;
    }
    return true;
}

bool HealthCheckSubView::OnMouseWheel(float delta, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    const LayoutMetrics m = ComputeLayout(bounds);
    const float notches = (std::fabs(delta) > 20.0f) ? (delta / 120.0f) : delta;

    if (hover_.kind == HitKind::PartRow || hover_.kind == HitKind::LeftScrollbarThumb ||
        hover_.kind == HitKind::LeftScrollbarTrack) {
        if (m.leftMaxScroll > 0.5f) {
            leftScroll_.SetMaxScroll(m.leftMaxScroll);
            leftScroll_.OnWheelNotches(notches);
            return true;
        }
    }

    if (m.rightMaxScroll > 0.5f) {
        rightScroll_.SetMaxScroll(m.rightMaxScroll);
        rightScroll_.OnWheelNotches(notches);
        return true;
    }
    return false;
}

bool HealthCheckSubView::OnKeyDown(WPARAM vk) {
    if (vk == VK_ESCAPE) {
        if (scanning_ && callbacks_.onCancelHealthCheck) {
            callbacks_.onCancelHealthCheck();
            return true;
        }
        if (keyboardFocusArea_ != 0) {
            keyboardFocusArea_ = 0;
            focusedActionIdx_ = -1;
            return true;
        }
        return false;
    }

    if (vk == VK_TAB) {
        const auto& part = report_.parts[static_cast<size_t>(selectedPartIndex_)];
        int firstClickable = -1;
        for (size_t i = 0; i < part.actions.size(); ++i) {
            if (part.actions[i].kind != HealthActionKind::AdviceOnly) {
                firstClickable = static_cast<int>(i);
                break;
            }
        }
        if (keyboardFocusArea_ != 1) {
            keyboardFocusArea_ = 1;
            focusedActionIdx_ = -1;
        } else if (firstClickable >= 0) {
            keyboardFocusArea_ = 2;
            focusedActionIdx_ = firstClickable;
        } else {
            keyboardFocusArea_ = 1;
        }
        return true;
    }

    if (vk == VK_UP || vk == VK_DOWN) {
        keyboardFocusArea_ = 1;
        focusedActionIdx_ = -1;
        const int delta = (vk == VK_DOWN) ? 1 : -1;
        SelectPart(selectedPartIndex_ + delta, true);
        return true;
    }

    if (vk == VK_RETURN) {
        if (keyboardFocusArea_ == 2 && focusedActionIdx_ >= 0) {
            const auto& part = report_.parts[static_cast<size_t>(selectedPartIndex_)];
            if (static_cast<size_t>(focusedActionIdx_) < part.actions.size() &&
                part.actions[static_cast<size_t>(focusedActionIdx_)].kind != HealthActionKind::AdviceOnly &&
                callbacks_.onActionChipClicked) {
                callbacks_.onActionChipClicked(part.actions[static_cast<size_t>(focusedActionIdx_)].kind);
                return true;
            }
        }
        if (!scanning_ && !report_.valid && callbacks_.onRunHealthCheck) {
            callbacks_.onRunHealthCheck();
            return true;
        }
    }

    return false;
}

void HealthCheckSubView::OnDeactivate() {
    hover_ = {};
    pressed_ = {};
    draggingLeftScroll_ = false;
    draggingRightScroll_ = false;
    keyboardFocusArea_ = 0;
    focusedActionIdx_ = -1;
    leftScroll_.JumpTo(leftScroll_.CurrentY());
    rightScroll_.JumpTo(rightScroll_.CurrentY());
}

void HealthCheckSubView::OnDiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

bool HealthCheckSubView::WantsHandCursor() const noexcept {
    switch (hover_.kind) {
    case HitKind::BtnRunOrCancel:
    case HitKind::BtnExportReport:
    case HitKind::BtnOpenReportsFolder:
    case HitKind::PartRow:
    case HitKind::LeftScrollbarThumb:
    case HitKind::LeftScrollbarTrack:
    case HitKind::ActionChip:
    case HitKind::RightScrollbarThumb:
    case HitKind::RightScrollbarTrack:
        return true;
    default:
        return draggingLeftScroll_ || draggingRightScroll_;
    }
}

UiCursor HealthCheckSubView::GetDesiredCursor() const noexcept {
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

bool HealthCheckSubView::UpdateAnimation(float dtSeconds) {
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    bool any = false;
    if (leftScroll_.Update(dt)) {
        any = true;
    }
    if (rightScroll_.Update(dt)) {
        any = true;
    }
    if (detailSlideActive_) {
        detailSlideElapsed_ += dt;
        if (detailSlideElapsed_ >= kDetailSlideDurSec) {
            detailSlideElapsed_ = kDetailSlideDurSec;
            detailSlideActive_ = false;
        }
        any = true;
    }
    return any;
}

bool HealthCheckSubView::NeedsAnimation() const noexcept {
    return leftScroll_.IsAnimating() || rightScroll_.IsAnimating() || detailSlideActive_;
}

} // namespace volt
