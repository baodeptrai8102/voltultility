#include "views/HyperCoreSubView.h"

#include "ui/Theme.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <unordered_set>
#include <utility>

namespace volt {
namespace {

constexpr float kPi = 3.14159265358979323846f;

constexpr float kOnboardingDurSec  = 0.70f;
constexpr float kSliderSnapDurSec  = 0.18f;
constexpr float kDrawerSlideDurSec = 0.26f;
constexpr float kHoldConfirmDurSec = 0.90f;
constexpr float kHoldReleaseDurSec = 0.16f;
constexpr float kApplyStepDurSec   = 0.22f;
constexpr float kDotFadeDurSec     = 0.70f;

constexpr float kTopBarH           = 86.0f;
constexpr float kAlertBarH         = 34.0f;
constexpr float kBottomBarH        = 64.0f;
constexpr float kSectionGap        = 10.0f;
constexpr float kDrawerHeaderH     = 74.0f;
constexpr float kScrollbarW        = 5.0f;

constexpr std::array<const wchar_t*, 4> kSliderSnapLabels = {
    L"Gốc",
    L"Cơ bản",
    L"Trung bình",
    L"Cao",
};

constexpr std::array<const wchar_t*, 4> kPresetChipLabels = {
    L"Game PC",
    L"Giả lập",
    L"Cân bằng pin",
    L"Làm việc",
};

constexpr std::array<const wchar_t*, kHyperCoreZoneCount> kZoneShortLabels = {
    L"Bộ xử lý",
    L"Đồ họa",
    L"Bộ nhớ",
    L"Lưu trữ",
    L"Mạng",
    L"Windows lõi",
    L"Game & Ứng dụng",
    L"Lớp bảo vệ",
    L"Nhiệt & Nguồn",
};

constexpr std::array<const wchar_t*, kHyperCoreZoneCount> kZoneHoverHints = {
    L"Bộ xử lý: ưu tiên nhân xử lý, giảm độ trễ phản hồi và xung nhịp ổn định.",
    L"Đồ họa: tối ưu hàng đợi khung hình, chế độ trình điều khiển và độ trễ hiển thị.",
    L"Bộ nhớ: cân chỉnh tách nhóm dịch vụ và quản lý bộ nhớ theo dung lượng RAM thật.",
    L"Lưu trữ: giữ ổ cứng SSD/NVMe phản hồi nhanh và cắt trạng thái ngủ sâu không cần thiết.",
    L"Mạng: giảm độ trễ gói tin, bảo vệ tuyệt đối trình điều khiển Wi-Fi trên laptop.",
    L"Windows lõi: giảm dịch vụ nền, tác vụ đo đạc và phần mềm hãng chạy ngầm.",
    L"Game & Ứng dụng: ưu tiên tiến trình trò chơi, tắt lớp phủ và trình cập nhật nền.",
    L"Lớp bảo vệ: tùy chọn rủi ro cao, luôn mặc định tắt và yêu cầu giữ 0,9 giây để xác nhận.",
    L"Nhiệt & Nguồn: gói năng lượng, quản lý cổng kết nối và gợi ý cấu hình phần cứng.",
};

float EaseOutCubic(float t) noexcept {
    const float u = 1.0f - (std::clamp)(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

float EaseInOutCubic(float t) noexcept {
    const float c = (std::clamp)(t, 0.0f, 1.0f);
    if (c < 0.5f) {
        return 4.0f * c * c * c;
    }
    const float f = -2.0f * c + 2.0f;
    return 1.0f - (f * f * f) * 0.5f;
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
            DWRITE_TRIMMING trimming{};
            trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
            (void)fmt->SetTrimming(&trimming, ellipsis);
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

std::wstring FormatRiskVietnamese(HyperCoreRisk risk) {
    switch (risk) {
    case HyperCoreRisk::Safe:  return L"An toàn";
    case HyperCoreRisk::Warn:  return L"Cảnh báo";
    case HyperCoreRisk::Risky: return L"Rủi ro";
    default:                   return L"An toàn";
    }
}

std::wstring CleanHardwareDisplayText(std::wstring s) {
    static constexpr std::array<std::wstring_view, 4> kTokens = {
        L"(R)", L"(TM)", L"(r)", L"(tm)"
    };
    for (std::wstring_view tok : kTokens) {
        size_t pos = 0;
        while ((pos = s.find(tok, pos)) != std::wstring::npos) {
            s.erase(pos, tok.size());
        }
    }
    size_t dbl = 0;
    while ((dbl = s.find(L"  ", dbl)) != std::wstring::npos) {
        s.erase(dbl, 1u);
    }
    while (!s.empty() && s.front() == L' ') {
        s.erase(s.begin());
    }
    while (!s.empty() && s.back() == L' ') {
        s.pop_back();
    }
    return s;
}

std::wstring FormatShortCpuName(const std::wstring& raw) {
    if (raw.empty()) {
        return L"Bộ xử lý";
    }
    std::wstring s = CleanHardwareDisplayText(raw);
    const size_t atPos = s.find(L'@');
    if (atPos != std::wstring::npos && atPos > 4u) {
        s.resize(atPos);
    }
    while (!s.empty() && s.back() == L' ') {
        s.pop_back();
    }
    if (s.size() > 22u) {
        const size_t corePos = s.find(L"Core");
        if (corePos != std::wstring::npos) {
            s = s.substr(corePos);
        } else {
            const size_t ryzenPos = s.find(L"Ryzen");
            if (ryzenPos != std::wstring::npos) {
                s = s.substr(ryzenPos);
            }
        }
    }
    if (s.size() > 22u) {
        s.resize(22u);
    }
    return s;
}

std::wstring FormatDouble1(double v, const wchar_t* unit) {
    wchar_t buf[64]{};
    ::swprintf_s(buf, L"%.1f %s", v, unit);
    return buf;
}

std::wstring FormatDouble2(double v, const wchar_t* unit) {
    wchar_t buf[64]{};
    ::swprintf_s(buf, L"%.2f %s", v, unit);
    return buf;
}

std::wstring FormatBootSec(int64_t ms) {
    if (ms < 0) {
        return L"Chưa có dữ liệu";
    }
    wchar_t buf[64]{};
    ::swprintf_s(buf, L"%.1f giây", static_cast<double>(ms) / 1000.0);
    return buf;
}

float ComputeItemRowHeight(const HyperCorePlanItem& item) noexcept {
    if (!item.applicable || item.locked) {
        return 88.0f;
    }
    if (item.risk == HyperCoreRisk::Risky && !item.viRiskNote.empty()) {
        return 106.0f;
    }
    return 82.0f;
}

bool IsLiveApplied(HyperCoreItemLiveState s) noexcept {
    return s == HyperCoreItemLiveState::Applied || s == HyperCoreItemLiveState::Partial;
}

int LevelToSnapIndex(HyperCoreLevel lvl) noexcept {
    switch (lvl) {
    case HyperCoreLevel::Original: return 0;
    case HyperCoreLevel::Basic:    return 1;
    case HyperCoreLevel::Medium:   return 2;
    case HyperCoreLevel::High:     return 3;
    case HyperCoreLevel::Custom:
    default:                       return 2;
    }
}

HyperCoreLevel SnapIndexToLevel(int idx) noexcept {
    switch ((std::clamp)(idx, 0, 3)) {
    case 0:  return HyperCoreLevel::Original;
    case 1:  return HyperCoreLevel::Basic;
    case 2:  return HyperCoreLevel::Medium;
    case 3:  return HyperCoreLevel::High;
    default: return HyperCoreLevel::Original;
    }
}

} // namespace

HyperCoreSubView::HyperCoreSubView() {
    for (size_t i = 0; i < kHyperCoreZoneCount; ++i) {
        zoneSnapshots_[i].zone = static_cast<HyperCoreZoneId>(i);
        zoneSnapshots_[i].viTitle = kZoneShortLabels[i];
    }
}

HyperCoreSubView::~HyperCoreSubView() {
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

void HyperCoreSubView::SetCallbacks(HyperCoreSubViewCallbacks cb) {
    callbacks_ = std::move(cb);
}

void HyperCoreSubView::SetCatalogData(std::vector<HyperCorePlanItem> items,
                                      const std::wstring& machineRecommendation,
                                      HyperCorePreset recommendedPreset) {
    items_ = std::move(items);
    machineRecommendation_ = machineRecommendation;
    recommendedPreset_ = recommendedPreset;
    currentLevel_ = HyperCoreOrchestrator::InferDraftLevel(items_);
    if (currentLevel_ != HyperCoreLevel::Custom) {
        const float target = static_cast<float>(LevelToSnapIndex(currentLevel_));
        sliderVisualPos_ = target;
        sliderAnimStart_ = target;
        sliderAnimTarget_ = target;
        sliderAnimating_ = false;
    }
    RecomputeZonesAndSummary();
    RebuildZoneFilteredIndices();
}

void HyperCoreSubView::SetForecast(const ProcessForecastResult& forecast) {
    forecast_ = forecast;
    RecomputeZonesAndSummary();
}

void HyperCoreSubView::SetLayerStack(const LayerStackInfo& stack) {
    layerStack_ = stack;
}

void HyperCoreSubView::SetHealthGateReport(const HealthGateReport& report) {
    healthGate_ = report;
}

void HyperCoreSubView::SetDriftReport(const DriftReport& report) {
    drift_ = report;
    RecomputeZonesAndSummary();
}

void HyperCoreSubView::SetCompatReport(const CompatReport& report) {
    compat_ = report;
    RecomputeZonesAndSummary();
}

void HyperCoreSubView::SetHardwareContext(const HardwareSnapshot& hw,
                                          const HardwareProfile& profile,
                                          const GameConfigSummary& games,
                                          const BiosRecommendations& bios) {
    hwSnapshot_ = hw;
    hwProfile_ = profile;
    gameSummary_ = games;
    biosRecs_ = bios;
    RecomputeZonesAndSummary();
}

void HyperCoreSubView::SetTelemetryBefore(const HyperCoreTelemetrySnapshot& snap) {
    beforeTelemetry_ = snap;
    ComputeStoppedProcessDots();
}

void HyperCoreSubView::SetTelemetryAfter(const HyperCoreTelemetrySnapshot& snap) {
    afterTelemetry_ = snap;
    ComputeStoppedProcessDots();
    if (beforeTelemetry_.valid && afterTelemetry_.valid) {
        dotFadeActive_ = true;
        dotFadeElapsed_ = 0.0f;
    }
}

void HyperCoreSubView::SetApplyProgress(const HyperCoreApplyProgress& progress) {
    applying_ = (progress.totalSteps > 0 && progress.stepIndex <= progress.totalSteps);
    if (applying_ && progress.stepIndex > 0) {
        const size_t zIdx = static_cast<size_t>(progress.currentZone);
        if (zIdx < kHyperCoreZoneCount) {
            if (applyProgress_.currentZone != progress.currentZone && applyProgress_.stepIndex > 0) {
                const size_t prevZ = static_cast<size_t>(applyProgress_.currentZone);
                if (prevZ < kHyperCoreZoneCount) {
                    zoneCompletedInApply_[prevZ] = true;
                }
            }
            applyStepZone_ = progress.currentZone;
            applyStepAnimActive_ = true;
            applyStepElapsed_ = 0.0f;
        }
    }
    applyProgress_ = progress;
}

void HyperCoreSubView::SetApplyResult(const HyperCoreApplyResult& result) {
    applying_ = false;
    applyStepAnimActive_ = false;
    zoneCompletedInApply_.fill(false);
    hasApplyResult_ = true;
    lastApplyResult_ = result;
    vssFailedPromptOpen_ = false;
    vssFailedReason_.clear();
    SwitchRightMode(RightPaneMode::ResultsAndTelemetry, true);
}

void HyperCoreSubView::SetVssFailedPrompt(bool open, const std::wstring& reason) {
    vssFailedPromptOpen_ = open;
    vssFailedReason_ = reason;
}

void HyperCoreSubView::SetBusy(bool busy, const std::wstring& statusText) {
    busy_ = busy;
    busyText_ = statusText;
    if (!busy) {
        applying_ = false;
    }
}

void HyperCoreSubView::SetPresentMonAvailable(bool available) noexcept {
    presentMonAvailable_ = available;
}

void HyperCoreSubView::SetFpsResult(const GameFpsMeasurementResult& beforeFps,
                                    const GameFpsMeasurementResult& afterFps) {
    beforeFps_ = beforeFps;
    afterFps_ = afterFps;
}

void HyperCoreSubView::StartOnboardingScanAnimation() noexcept {
    onboardingAnimActive_ = true;
    onboardingElapsed_ = 0.0f;
}

void HyperCoreSubView::SetStatus(const DeepKernelStatus& status) {
    legacyStatus_ = status;
    if (!layerStack_.hyperCoreActive && status.active) {
        layerStack_.hyperCoreActive = true;
    }
}

void HyperCoreSubView::SetHasHybridBaseline(bool hasBaseline) noexcept {
    hasHybridBaseline_ = hasBaseline;
    if (hasBaseline) {
        layerStack_.hasOriginalBackup = true;
    }
}

bool HyperCoreSubView::IsActive() const noexcept {
    return layerStack_.hyperCoreActive || legacyStatus_.active;
}

void HyperCoreSubView::EnsureIndependentResources(const UiResources& ui) noexcept {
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

        const float dashes[2] = {4.0f, 3.0f};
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

        BuildZoneGlyphGeometries(cachedFactory_);
    }

    if (ui.dw && ui.dw != cachedDw_) {
        SafeRelease(fmtTitle_);
        SafeRelease(fmtBody_);
        SafeRelease(fmtBodyBold_);
        SafeRelease(fmtSmall_);
        SafeRelease(fmtSmallBold_);
        cachedDw_ = ui.dw;

        fmtTitle_     = CreateFmt(cachedDw_, 14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fmtBody_      = CreateFmt(cachedDw_, 13.0f, DWRITE_FONT_WEIGHT_REGULAR);
        fmtBodyBold_  = CreateFmt(cachedDw_, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fmtSmall_     = CreateFmt(cachedDw_, 12.0f, DWRITE_FONT_WEIGHT_REGULAR);
        fmtSmallBold_ = CreateFmt(cachedDw_, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    }
}

void HyperCoreSubView::EnsureDeviceResources(const UiResources& ui) noexcept {
    if (!ui.rt) {
        return;
    }
    if (ui.rt == cachedRt_ && brApplyPrimary_ && brApplyPrimaryHover_) {
        return;
    }
    ReleaseDeviceResources();
    cachedRt_ = ui.rt;
    brApplyPrimary_      = CreateVertGrad(ui.rt, Theme::BTN_PRIMARY_TOP, Theme::BTN_PRIMARY_BOTTOM);
    brApplyPrimaryHover_ = CreateVertGrad(ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
}

void HyperCoreSubView::ReleaseIndependentResources() noexcept {
    for (auto*& geo : zoneGlyphs_) {
        SafeRelease(geo);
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

void HyperCoreSubView::ReleaseDeviceResources() noexcept {
    SafeRelease(brApplyPrimary_);
    SafeRelease(brApplyPrimaryHover_);
    cachedRt_ = nullptr;
}

void HyperCoreSubView::BuildZoneGlyphGeometries(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return;
    }
    for (size_t i = 0; i < kHyperCoreZoneCount; ++i) {
        SafeRelease(zoneGlyphs_[i]);
        ID2D1PathGeometry* geo = nullptr;
        if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
            continue;
        }
        ID2D1GeometrySink* sink = nullptr;
        if (FAILED(geo->Open(&sink)) || !sink) {
            geo->Release();
            continue;
        }

        switch (static_cast<HyperCoreZoneId>(i)) {
        case HyperCoreZoneId::Cpu: {
            // Precision processor die + inner silicon square + 8 micro-pins
            AddRectWire(sink, -6.5f, -6.5f, 6.5f, 6.5f);
            AddRectWire(sink, -2.8f, -2.8f, 2.8f, 2.8f);
            AddLineSeg(sink, -3.0f, -10.0f, -3.0f, -6.5f);
            AddLineSeg(sink,  3.0f, -10.0f,  3.0f, -6.5f);
            AddLineSeg(sink, -3.0f,  6.5f,  -3.0f,  10.0f);
            AddLineSeg(sink,  3.0f,  6.5f,   3.0f,  10.0f);
            AddLineSeg(sink, -10.0f, -3.0f, -6.5f, -3.0f);
            AddLineSeg(sink, -10.0f,  3.0f, -6.5f,  3.0f);
            AddLineSeg(sink,  6.5f, -3.0f,  10.0f, -3.0f);
            AddLineSeg(sink,  6.5f,  3.0f,  10.0f,  3.0f);
            break;
        }
        case HyperCoreZoneId::Gpu: {
            // Isometric graphics prism + parallel raster bars
            sink->BeginFigure(D2D1::Point2F(-9.0f, -4.5f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F( 6.0f, -4.5f));
            sink->AddLine(D2D1::Point2F( 9.5f,  4.5f));
            sink->AddLine(D2D1::Point2F(-5.5f,  4.5f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            AddLineSeg(sink, -4.5f, -1.0f, 4.5f, -1.0f);
            AddLineSeg(sink, -3.0f,  2.0f, 5.5f,  2.0f);
            break;
        }
        case HyperCoreZoneId::Ram: {
            // Horizontal DIMM memory bar + 3 IC chips + bottom pins
            AddRectWire(sink, -9.5f, -4.5f, 9.5f, 3.5f);
            AddRectWire(sink, -7.0f, -2.2f, -3.8f, 1.2f);
            AddRectWire(sink, -1.6f, -2.2f,  1.6f, 1.2f);
            AddRectWire(sink,  3.8f, -2.2f,  7.0f, 1.2f);
            AddLineSeg(sink, -6.5f, 3.5f, -6.5f, 6.8f);
            AddLineSeg(sink, -2.0f, 3.5f, -2.0f, 6.8f);
            AddLineSeg(sink,  2.5f, 3.5f,  2.5f, 6.8f);
            AddLineSeg(sink,  6.5f, 3.5f,  6.5f, 6.8f);
            break;
        }
        case HyperCoreZoneId::Storage: {
            // Stacked NVMe / SSD wafer deck
            sink->BeginFigure(D2D1::Point2F(-8.5f, -2.5f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F( 0.0f, -7.5f));
            sink->AddLine(D2D1::Point2F( 8.5f, -2.5f));
            sink->AddLine(D2D1::Point2F( 0.0f,  2.5f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->BeginFigure(D2D1::Point2F(-8.5f, 2.2f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F( 0.0f, 7.2f));
            sink->AddLine(D2D1::Point2F( 8.5f, 2.2f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }
        case HyperCoreZoneId::Network: {
            // Precision concentric radio wave arcs + base node
            sink->BeginFigure(D2D1::Point2F(-8.5f, -1.8f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(8.5f, -1.8f),
                D2D1::SizeF(10.5f, 10.5f),
                0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE,
                D2D1_ARC_SIZE_SMALL
            ));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->BeginFigure(D2D1::Point2F(-5.2f, 2.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(5.2f, 2.0f),
                D2D1::SizeF(6.5f, 6.5f),
                0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE,
                D2D1_ARC_SIZE_SMALL
            ));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            AddRectWire(sink, -1.6f, 5.2f, 1.6f, 8.2f);
            break;
        }
        case HyperCoreZoneId::WindowsCore: {
            // 2x2 architectural kernel lattice
            AddRectWire(sink, -8.0f, -8.0f, -1.2f, -1.2f);
            AddRectWire(sink,  1.2f, -8.0f,  8.0f, -1.2f);
            AddRectWire(sink, -8.0f,  1.2f, -1.2f,  8.0f);
            AddRectWire(sink,  1.2f,  1.2f,  8.0f,  8.0f);
            break;
        }
        case HyperCoreZoneId::GameApps: {
            // Octagonal frame + precision crosshair reticle
            sink->BeginFigure(D2D1::Point2F(-4.0f, -8.5f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F( 4.0f, -8.5f));
            sink->AddLine(D2D1::Point2F( 8.5f, -4.0f));
            sink->AddLine(D2D1::Point2F( 8.5f,  4.0f));
            sink->AddLine(D2D1::Point2F( 4.0f,  8.5f));
            sink->AddLine(D2D1::Point2F(-4.0f,  8.5f));
            sink->AddLine(D2D1::Point2F(-8.5f,  4.0f));
            sink->AddLine(D2D1::Point2F(-8.5f, -4.0f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            AddLineSeg(sink, -4.2f,  0.0f,  4.2f, 0.0f);
            AddLineSeg(sink,  0.0f, -4.2f,  0.0f, 4.2f);
            break;
        }
        case HyperCoreZoneId::Security: {
            // Architectural hexagonal shield + inner chevron
            sink->BeginFigure(D2D1::Point2F( 0.0f, -9.2f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F( 7.8f, -5.2f));
            sink->AddLine(D2D1::Point2F( 7.2f,  2.5f));
            sink->AddLine(D2D1::Point2F( 0.0f,  9.2f));
            sink->AddLine(D2D1::Point2F(-7.2f,  2.5f));
            sink->AddLine(D2D1::Point2F(-7.8f, -5.2f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->BeginFigure(D2D1::Point2F(-3.4f, 0.2f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(-0.8f, 3.0f));
            sink->AddLine(D2D1::Point2F( 3.8f, -2.4f));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }
        case HyperCoreZoneId::ThermalPower: {
            // Precision thermal/battery gauge + dual cooling bars (ZERO lightning!)
            AddRectWire(sink, -8.5f, -5.0f, 6.5f, 5.0f);
            AddRectWire(sink,  6.5f, -2.2f, 9.2f, 2.2f);
            AddLineSeg(sink, -5.0f, -2.2f, -5.0f, 2.2f);
            AddLineSeg(sink, -1.2f, -2.2f, -1.2f, 2.2f);
            AddLineSeg(sink,  2.6f, -2.2f,  2.6f, 2.2f);
            break;
        }
        default:
            break;
        }

        if (SUCCEEDED(sink->Close())) {
            zoneGlyphs_[i] = geo;
        } else {
            geo->Release();
        }
        sink->Release();
    }
}

void HyperCoreSubView::RecomputeZonesAndSummary() {
    zoneSnapshots_ = HyperCoreOrchestrator::BuildZoneSnapshots(items_, hwSnapshot_, compat_, drift_);

    HyperCoreDraftSummary s{};
    for (const auto& item : items_) {
        if (!item.applicable || item.locked) {
            continue;
        }
        const bool liveOn = IsLiveApplied(item.liveState);
        if (item.draftSelected != liveOn) {
            ++s.changeCount;
            if (item.draftSelected) {
                ++s.applyCount;
                if (item.requiresReboot) {
                    s.needsReboot = true;
                }
                if (static_cast<int>(item.risk) > static_cast<int>(s.highestRisk)) {
                    s.highestRisk = item.risk;
                }
            } else {
                ++s.revertCount;
                if (item.requiresReboot) {
                    s.needsReboot = true;
                }
            }
        }
    }
    s.certainProcDelta  = forecast_.certainDelta;
    s.estimatedProcLow  = forecast_.estimatedLow;
    s.estimatedProcHigh = forecast_.estimatedHigh;
    s.inferredLevel     = HyperCoreOrchestrator::InferDraftLevel(items_);

    if (s.changeCount == 0) {
        s.summaryLine = machineRecommendation_.empty()
            ? L"Kéo cần gạt cường độ hoặc chọn một vùng trên bản đồ để lập kế hoạch."
            : machineRecommendation_;
    } else {
        std::wstring procPart;
        if (forecast_.exact && forecast_.certainDelta > 0) {
            procPart = L"Giảm khoảng " + std::to_wstring(forecast_.certainDelta) + L" tiến trình";
        } else if (forecast_.estimatedHigh > 0) {
            if (forecast_.estimatedLow == forecast_.estimatedHigh) {
                procPart = L"Ước lượng giảm " + std::to_wstring(forecast_.estimatedHigh) + L" tiến trình";
            } else {
                procPart = L"Ước lượng giảm " + std::to_wstring(forecast_.estimatedLow) +
                           L"–" + std::to_wstring(forecast_.estimatedHigh) + L" tiến trình";
            }
        } else {
            procPart = L"Tối ưu phản hồi hệ thống";
        }
        s.summaryLine =
            L"Sẽ đổi " + std::to_wstring(s.changeCount) + L" mục  •  " +
            procPart + L"  •  Khởi động lại: " + (s.needsReboot ? L"Có" : L"Không") +
            L"  •  Rủi ro cao nhất: " + FormatRiskVietnamese(s.highestRisk);
    }

    draftSummary_ = std::move(s);
}

void HyperCoreSubView::ApplySliderLevel(HyperCoreLevel level, bool notifyDraft) {
    activePreset_ = HyperCorePreset::None;
    currentLevel_ = level;
    HyperCoreOrchestrator::ApplyLevelToDraft(items_, level);
    RecomputeZonesAndSummary();

    const float targetPos = static_cast<float>(LevelToSnapIndex(level));
    sliderAnimStart_ = sliderVisualPos_;
    sliderAnimTarget_ = targetPos;
    sliderAnimElapsed_ = 0.0f;
    sliderAnimating_ = (std::fabs(sliderAnimTarget_ - sliderAnimStart_) > 0.01f);
    if (!sliderAnimating_) {
        sliderVisualPos_ = targetPos;
    }

    if (notifyDraft && callbacks_.onDraftChanged) {
        callbacks_.onDraftChanged(items_);
    }
}

void HyperCoreSubView::ApplyPurposePreset(HyperCorePreset preset) {
    activePreset_ = preset;
    HyperCoreOrchestrator::ApplyPresetToDraft(items_, preset, hwProfile_);
    currentLevel_ = HyperCoreOrchestrator::InferDraftLevel(items_);
    RecomputeZonesAndSummary();

    if (currentLevel_ != HyperCoreLevel::Custom) {
        const float targetPos = static_cast<float>(LevelToSnapIndex(currentLevel_));
        sliderAnimStart_ = sliderVisualPos_;
        sliderAnimTarget_ = targetPos;
        sliderAnimElapsed_ = 0.0f;
        sliderAnimating_ = (std::fabs(sliderAnimTarget_ - sliderAnimStart_) > 0.01f);
        if (!sliderAnimating_) {
            sliderVisualPos_ = targetPos;
        }
    }
    if (callbacks_.onDraftChanged) {
        callbacks_.onDraftChanged(items_);
    }
}

void HyperCoreSubView::ToggleItemInDraft(int itemIndex) {
    if (itemIndex < 0 || static_cast<size_t>(itemIndex) >= items_.size()) {
        return;
    }
    auto& item = items_[static_cast<size_t>(itemIndex)];
    if (!item.applicable || item.locked) {
        return;
    }
    item.draftSelected = !item.draftSelected;
    activePreset_ = HyperCorePreset::None;
    currentLevel_ = HyperCoreOrchestrator::InferDraftLevel(items_);
    if (currentLevel_ != HyperCoreLevel::Custom) {
        const float targetPos = static_cast<float>(LevelToSnapIndex(currentLevel_));
        sliderAnimStart_ = sliderVisualPos_;
        sliderAnimTarget_ = targetPos;
        sliderAnimElapsed_ = 0.0f;
        sliderAnimating_ = (std::fabs(sliderAnimTarget_ - sliderAnimStart_) > 0.01f);
    }
    RecomputeZonesAndSummary();
    if (callbacks_.onDraftChanged) {
        callbacks_.onDraftChanged(items_);
    }
}

void HyperCoreSubView::SelectZone(HyperCoreZoneId zone, bool animateSlide) {
    const bool changed = (selectedZone_ != zone) || (rightMode_ != RightPaneMode::ZoneDetail);
    selectedZone_ = zone;
    rightMode_ = RightPaneMode::ZoneDetail;
    focusedRowIdx_ = -1;
    detailScroll_.ResetToTop();
    RebuildZoneFilteredIndices();
    if (animateSlide && changed) {
        drawerSlideActive_ = true;
        drawerSlideElapsed_ = 0.0f;
    }
}

void HyperCoreSubView::SwitchRightMode(RightPaneMode mode, bool animateSlide) {
    if (rightMode_ != mode) {
        rightMode_ = mode;
        if (mode == RightPaneMode::ResultsAndTelemetry) {
            resultsScroll_.ResetToTop();
        }
        if (animateSlide) {
            drawerSlideActive_ = true;
            drawerSlideElapsed_ = 0.0f;
        }
    }
}

void HyperCoreSubView::StartHold(HoldTargetKind kind, int itemIndex, bool fromKeyboard) noexcept {
    holdKind_ = kind;
    holdItemIndex_ = itemIndex;
    holdActive_ = true;
    holdFromKeyboard_ = fromKeyboard;
}

void HyperCoreSubView::CancelHold() noexcept {
    holdActive_ = false;
    holdFromKeyboard_ = false;
}

void HyperCoreSubView::ConfirmHoldAction() {
    const HoldTargetKind kind = holdKind_;
    const int idx = holdItemIndex_;
    holdKind_ = HoldTargetKind::None;
    holdItemIndex_ = -1;
    holdActive_ = false;
    holdFromKeyboard_ = false;
    holdProgress_ = 0.0f;

    if (kind == HoldTargetKind::RiskyItemRow) {
        ToggleItemInDraft(idx);
    } else if (kind == HoldTargetKind::PeelHyperCore) {
        if (callbacks_.onPeelHyperCore) {
            callbacks_.onPeelHyperCore();
        } else if (callbacks_.onRollbackAll) {
            callbacks_.onRollbackAll();
        }
    } else if (kind == HoldTargetKind::RestoreAllOriginal) {
        if (callbacks_.onRestoreAllOriginal) {
            callbacks_.onRestoreAllOriginal();
        } else if (callbacks_.onRollbackAll) {
            callbacks_.onRollbackAll();
        }
    }
}

void HyperCoreSubView::RebuildZoneFilteredIndices() {
    selectedZoneItemIndices_.clear();
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].zone == selectedZone_) {
            selectedZoneItemIndices_.push_back(static_cast<int>(i));
        }
    }
}

void HyperCoreSubView::ComputeStoppedProcessDots() {
    dotStoppedFlags_.clear();
    if (!beforeTelemetry_.valid || beforeTelemetry_.processDots.empty()) {
        return;
    }
    dotStoppedFlags_.assign(beforeTelemetry_.processDots.size(), 0u);
    if (!afterTelemetry_.valid) {
        return;
    }
    std::unordered_set<uint32_t> afterPids;
    afterPids.reserve(afterTelemetry_.processDots.size() * 2u + 1u);
    for (const auto& d : afterTelemetry_.processDots) {
        afterPids.insert(d.pid);
    }
    for (size_t i = 0; i < beforeTelemetry_.processDots.size(); ++i) {
        if (afterPids.find(beforeTelemetry_.processDots[i].pid) == afterPids.end()) {
            dotStoppedFlags_[i] = 1u;
        }
    }
}

SmoothScrollController& HyperCoreSubView::ActiveRightScroll() noexcept {
    return (rightMode_ == RightPaneMode::ZoneDetail) ? detailScroll_ : resultsScroll_;
}

const SmoothScrollController& HyperCoreSubView::ActiveRightScroll() const noexcept {
    return (rightMode_ == RightPaneMode::ZoneDetail) ? detailScroll_ : resultsScroll_;
}

HyperCoreSubView::LayoutMetrics HyperCoreSubView::ComputeLayout(const D2D1_RECT_F& bounds) const {
    LayoutMetrics m{};
    const float x0 = bounds.left;
    const float x1 = (std::max)(x0 + 620.0f, bounds.right);
    const float y0 = bounds.top;
    const float y1 = (std::max)(y0 + 380.0f, bounds.bottom);
    const float totalW = x1 - x0;

    // 1. Top Bar (~86px)
    m.topBarRect = D2D1::RectF(x0, y0, x1, y0 + kTopBarH);
    const float topPadX = 14.0f;
    const float row1Y = y0 + 10.0f;
    const float row1H = 38.0f;

    // Right side of Row 1: 4 Purpose Chips + Khám lại + Kết quả & Đo
    const float btnResultsW = 92.0f;
    const float btnRescanW = 74.0f;
    const float chipGap = 6.0f;
    const float chipH = 26.0f;
    const float chipY = row1Y + 4.0f;

    float rx = x1 - topPadX;
    m.btnResultsRect = D2D1::RectF(rx - btnResultsW, chipY, rx, chipY + chipH);
    rx = m.btnResultsRect.left - chipGap;
    m.btnRescanRect = D2D1::RectF(rx - btnRescanW, chipY, rx, chipY + chipH);
    rx = m.btnRescanRect.left - chipGap - 4.0f;

    const std::array<float, 4> chipWidths = {66.0f, 58.0f, 92.0f, 70.0f};
    for (int i = 3; i >= 0; --i) {
        const float w = chipWidths[static_cast<size_t>(i)];
        m.presetChipRects[static_cast<size_t>(i)] = D2D1::RectF(rx - w, chipY, rx, chipY + chipH);
        rx -= w + chipGap;
    }

    // Left side of Row 1: Intensity Slider (4 snaps + ghost Custom)
    const float sliderLeft = x0 + topPadX + 16.0f;
    const float sliderRight = (std::max)(sliderLeft + 160.0f, rx - 22.0f);
    const float trackY = row1Y + 12.0f;
    m.sliderTrackRect = D2D1::RectF(sliderLeft, trackY - 3.0f, sliderRight, trackY + 3.0f);
    const float trackSpan = (std::max)(1.0f, sliderRight - sliderLeft);
    for (int i = 0; i < 4; ++i) {
        const float sx = sliderLeft + trackSpan * (static_cast<float>(i) / 3.0f);
        m.sliderSnapPoints[static_cast<size_t>(i)] = D2D1::Point2F(sx, trackY);
        const float halfZone = trackSpan / 6.0f;
        m.sliderSnapHitRects[static_cast<size_t>(i)] = D2D1::RectF(
            sx - halfZone,
            row1Y,
            sx + halfZone,
            row1Y + row1H
        );
    }
    m.sliderGhostPoint = D2D1::Point2F(sliderLeft + trackSpan * 0.5f, trackY);

    // Row 2 of Top Bar: Live 1-line Draft Summary + optional "Dùng gợi ý" button
    const float row2Top = y0 + 52.0f;
    const float row2Bot = y0 + kTopBarH - 6.0f;
    const bool showUseRec = (draftSummary_.changeCount == 0 && recommendedPreset_ != HyperCorePreset::None && !busy_);
    if (showUseRec) {
        const float recBtnW = 94.0f;
        m.btnUseRecRect = D2D1::RectF(x1 - topPadX - recBtnW, row2Top + 1.0f, x1 - topPadX, row2Bot - 1.0f);
        m.summaryLineRect = D2D1::RectF(x0 + topPadX, row2Top, m.btnUseRecRect.left - 10.0f, row2Bot);
    } else {
        m.summaryLineRect = D2D1::RectF(x0 + topPadX, row2Top, x1 - topPadX, row2Bot);
    }

    float midTop = m.topBarRect.bottom + kSectionGap;

    // Optional Inline Alert Strip (HealthGate / DriftGuard / VSS Failure)
    m.hasAlertBar = vssFailedPromptOpen_ || healthGate_.needsAttention || !drift_.driftedItemIds.empty();
    if (m.hasAlertBar) {
        m.alertBarRect = D2D1::RectF(x0, midTop, x1, midTop + kAlertBarH);
        const float aBtnH = 24.0f;
        const float aBtnTop = midTop + (kAlertBarH - aBtnH) * 0.5f;
        if (vssFailedPromptOpen_) {
            m.alertSecondaryBtnRect = D2D1::RectF(x1 - 12.0f - 62.0f, aBtnTop, x1 - 12.0f, aBtnTop + aBtnH);
            m.alertPrimaryBtnRect = D2D1::RectF(
                m.alertSecondaryBtnRect.left - 8.0f - 154.0f,
                aBtnTop,
                m.alertSecondaryBtnRect.left - 8.0f,
                aBtnTop + aBtnH
            );
        } else {
            const float pW = healthGate_.needsAttention ? 148.0f : 104.0f;
            m.alertPrimaryBtnRect = D2D1::RectF(x1 - 12.0f - pW, aBtnTop, x1 - 12.0f, aBtnTop + aBtnH);
        }
        midTop = m.alertBarRect.bottom + 8.0f;
    }

    // 4. Bottom Bar (~64px) — Time Machine Layer Stack + Action Area
    m.bottomBarRect = D2D1::RectF(x0, y1 - kBottomBarH, x1, y1);
    {
        const float bCy = (m.bottomBarRect.top + m.bottomBarRect.bottom) * 0.5f;
        const float plateH = 30.0f;
        const float plateTop = bCy - plateH * 0.5f;
        float lx = x0 + 12.0f;
        m.layerBaseRect = D2D1::RectF(lx, plateTop, lx + 48.0f, plateTop + plateH);
        lx = m.layerBaseRect.right + 8.0f;
        m.layerHcRect = D2D1::RectF(lx, plateTop, lx + 78.0f, plateTop + plateH);
        lx = m.layerHcRect.right + 8.0f;
        m.layerOdRect = D2D1::RectF(lx, plateTop, lx + 74.0f, plateTop + plateH);
        lx = m.layerOdRect.right + 10.0f;

        // Hold-to-Confirm peel HyperCore & Về gốc 100%
        const float holdBtnH = 32.0f;
        const float holdTop = bCy - holdBtnH * 0.5f;
        m.btnPeelHcRect = D2D1::RectF(lx, holdTop, lx + 116.0f, holdTop + holdBtnH);
        lx = m.btnPeelHcRect.right + 6.0f;
        m.btnRestoreAllRect = D2D1::RectF(lx, holdTop, lx + 106.0f, holdTop + holdBtnH);

        // Right: Apply/Cancel + VSS Auto Toggle
        const float actH = 36.0f;
        const float actTop = bCy - actH * 0.5f;
        if (applying_) {
            m.btnCancelRect = D2D1::RectF(x1 - 12.0f - 84.0f, actTop, x1 - 12.0f, actTop + actH);
            m.btnApplyRect  = D2D1::RectF(m.btnCancelRect.left - 8.0f - 156.0f, actTop, m.btnCancelRect.left - 8.0f, actTop + actH);
        } else {
            m.btnApplyRect  = D2D1::RectF(x1 - 12.0f - 178.0f, actTop, x1 - 12.0f, actTop + actH);
        }
        const float vssW = 160.0f;
        const float vssLeft = (std::max)(m.btnRestoreAllRect.right + 8.0f, m.btnApplyRect.left - 10.0f - vssW);
        m.vssToggleRect = D2D1::RectF(vssLeft, bCy - 14.0f, m.btnApplyRect.left - 10.0f, bCy + 14.0f);
    }

    // Middle Asymmetric Split: Left Machine Map (~59%) + Right Drawer (~41%)
    const float midBot = (std::max)(midTop + 220.0f, m.bottomBarRect.top - kSectionGap);
    const float mapW = std::floor((totalW - kSectionGap) * 0.59f);
    m.mapRect = D2D1::RectF(x0, midTop, x0 + mapW, midBot);
    m.drawerRect = D2D1::RectF(m.mapRect.right + kSectionGap, midTop, x1, midBot);

    // 2. Left Machine Map 9-Node Schematic Geometry
    {
        const float mw = m.mapRect.right - m.mapRect.left;
        const float mh = m.mapRect.bottom - m.mapRect.top;
        const float cx = m.mapRect.left + mw * 0.5f;
        const float cy = m.mapRect.top + mh * 0.485f;
        m.mapCenter = D2D1::Point2F(cx, cy);

        const float sx = (std::clamp)(mw / 540.0f, 0.76f, 1.15f);
        const float sy = (std::clamp)(mh / 410.0f, 0.72f, 1.12f);
        const float scale = (std::min)(sx, sy);

        m.coreRingRadius     = 84.0f * scale;
        m.securityRingRadius = 152.0f * scale;

        const float rCpu = 31.0f * scale;
        const float rOrb = 23.0f * scale;
        const float rCtx = 22.0f * scale;

        const std::array<D2D1_POINT_2F, kHyperCoreZoneCount> centers = {{
            D2D1::Point2F(cx,                cy - 4.0f * sy),   // 0 Cpu (center focal)
            D2D1::Point2F(cx - 134.0f * sx,  cy - 68.0f * sy),  // 1 Gpu
            D2D1::Point2F(cx + 134.0f * sx,  cy - 68.0f * sy),  // 2 Ram
            D2D1::Point2F(cx - 150.0f * sx,  cy + 34.0f * sy),  // 3 Storage
            D2D1::Point2F(cx + 150.0f * sx,  cy + 34.0f * sy),  // 4 Network
            D2D1::Point2F(cx - 104.0f * sx,  cy + 124.0f * sy), // 5 WindowsCore (inner structural ring)
            D2D1::Point2F(cx,                cy - 122.0f * sy), // 6 GameApps (upper overlay)
            D2D1::Point2F(cx + 104.0f * sx,  cy + 124.0f * sy), // 7 Security (outer perimeter ring)
            D2D1::Point2F(cx,                cy + 124.0f * sy), // 8 ThermalPower (lower power rail)
        }};
        m.powerRailY = centers[static_cast<size_t>(HyperCoreZoneId::ThermalPower)].y;

        for (size_t i = 0; i < kHyperCoreZoneCount; ++i) {
            const float rad = (i == 0u) ? rCpu : ((i <= 4u) ? rOrb : rCtx);
            const D2D1_POINT_2F pt = centers[i];
            m.nodes[i].center = pt;
            m.nodes[i].radius = rad;
            m.nodes[i].hitRect = D2D1::RectF(pt.x - rad - 8.0f, pt.y - rad - 6.0f, pt.x + rad + 8.0f, pt.y + rad + 22.0f);
            m.nodes[i].labelRect = D2D1::RectF(pt.x - 68.0f, pt.y + rad + 4.0f, pt.x + 68.0f, pt.y + rad + 22.0f);
        }

        m.mapCaptionRect = D2D1::RectF(
            m.mapRect.left + 14.0f,
            m.mapRect.bottom - 26.0f,
            m.mapRect.right - 14.0f,
            m.mapRect.bottom - 6.0f
        );
    }

    // 3. Right Dual-Mode Sliding Drawer Geometry
    {
        m.drawerHeaderRect = D2D1::RectF(
            m.drawerRect.left,
            m.drawerRect.top,
            m.drawerRect.right,
            m.drawerRect.top + kDrawerHeaderH
        );
        m.drawerViewportRect = D2D1::RectF(
            m.drawerRect.left + 1.0f,
            m.drawerHeaderRect.bottom + 1.0f,
            m.drawerRect.right - 12.0f,
            m.drawerRect.bottom - 2.0f
        );
        const float vpW = (std::max)(160.0f, m.drawerViewportRect.right - m.drawerViewportRect.left);
        const float vpH = (std::max)(80.0f, m.drawerViewportRect.bottom - m.drawerViewportRect.top);
        const float curScroll = ActiveRightScroll().CurrentY();

        const float padX = 12.0f;
        const float cLeft = m.drawerViewportRect.left + padX;
        const float cRight = m.drawerViewportRect.right - 6.0f;
        float cy = m.drawerViewportRect.top + 10.0f - curScroll;
        const float startY = cy;

        if (rightMode_ == RightPaneMode::ZoneDetail) {
            if (selectedZone_ == HyperCoreZoneId::ThermalPower) {
                const float cardH = 92.0f;
                m.detailContextCardRect = D2D1::RectF(cLeft, cy, cRight, cy + cardH);
                m.detailBiosBtnRect = D2D1::RectF(cRight - 118.0f, cy + cardH - 32.0f, cRight - 10.0f, cy + cardH - 8.0f);
                cy += cardH + 8.0f;
            } else if (selectedZone_ == HyperCoreZoneId::GameApps) {
                const float cardH = 54.0f;
                m.detailContextCardRect = D2D1::RectF(cLeft, cy, cRight, cy + cardH);
                cy += cardH + 8.0f;
            }

            m.detailRows.reserve(selectedZoneItemIndices_.size());
            for (int itemIdx : selectedZoneItemIndices_) {
                if (itemIdx < 0 || static_cast<size_t>(itemIdx) >= items_.size()) {
                    continue;
                }
                const auto& item = items_[static_cast<size_t>(itemIdx)];
                const float rh = ComputeItemRowHeight(item);
                DrawerRowLayout rl{};
                rl.itemIndex = itemIdx;
                rl.rect = D2D1::RectF(cLeft, cy, cRight, cy + rh);
                rl.isRiskyHold = (item.risk == HyperCoreRisk::Risky && item.applicable && !item.locked);
                if (rl.isRiskyHold) {
                    const float hbW = 86.0f;
                    const float hbH = 28.0f;
                    const float hbY = cy + (rh - hbH) * 0.5f;
                    rl.holdBtnRect = D2D1::RectF(cRight - 8.0f - hbW, hbY, cRight - 8.0f, hbY + hbH);
                }
                m.detailRows.push_back(rl);
                cy += rh + 7.0f;
            }
        } else {
            // Mode B: Results, Process Field, Before/After Wipe & Telemetry Table
            m.resultsBackBtnRect = D2D1::RectF(
                m.drawerHeaderRect.right - 12.0f - 96.0f,
                m.drawerHeaderRect.top + 18.0f,
                m.drawerHeaderRect.right - 12.0f,
                m.drawerHeaderRect.top + 44.0f
            );

            if (hasApplyResult_) {
                const float rcH = lastApplyResult_.needsReboot ? 88.0f : 72.0f;
                m.resultCardRect = D2D1::RectF(cLeft, cy, cRight, cy + rcH);
                const float bTop = cy + rcH - 32.0f;
                const float bBot = cy + rcH - 8.0f;
                m.resultExportBtnRect = D2D1::RectF(cRight - 10.0f - 108.0f, bTop, cRight - 10.0f, bBot);
                if (lastApplyResult_.needsReboot) {
                    m.resultRestartBtnRect = D2D1::RectF(
                        m.resultExportBtnRect.left - 8.0f - 126.0f,
                        bTop,
                        m.resultExportBtnRect.left - 8.0f,
                        bBot
                    );
                }
                cy += rcH + 10.0f;
            }

            // Process Field (<=200 dots) + Draggable Before/After Wipe Divider
            const float pfH = 128.0f;
            m.processFieldRect = D2D1::RectF(cLeft, cy, cRight, cy + pfH);
            const float wipeX = m.processFieldRect.left +
                                (m.processFieldRect.right - m.processFieldRect.left) * wipeRatio_;
            m.wipeHandleRect = D2D1::RectF(wipeX - 10.0f, cy + 20.0f, wipeX + 10.0f, cy + pfH - 4.0f);
            cy += pfH + 10.0f;

            // Real Before / After Telemetry Table (8 metric rows + header)
            const float tblH = 232.0f;
            m.telemetryTableRect = D2D1::RectF(cLeft, cy, cRight, cy + tblH);
            cy += tblH + 10.0f;

            // Bottom Benchmark & Export Action Buttons
            const float btnH = 30.0f;
            const float gap = 6.0f;
            const float btnW = (std::max)(80.0f, (vpW - padX - 6.0f - gap * 2.0f) / 3.0f);
            m.btnRunBenchmarkRect = D2D1::RectF(cLeft, cy, cLeft + btnW, cy + btnH);
            m.btnRunFpsRect       = D2D1::RectF(m.btnRunBenchmarkRect.right + gap, cy, m.btnRunBenchmarkRect.right + gap + btnW, cy + btnH);
            m.btnExportBottomRect = D2D1::RectF(m.btnRunFpsRect.right + gap, cy, cRight, cy + btnH);
            cy += btnH + 12.0f;
        }

        m.drawerContentHeight = (std::max)(40.0f, (cy - startY) + 18.0f);
        m.drawerMaxScroll = (std::max)(0.0f, m.drawerContentHeight - vpH);

        const float stRight = m.drawerRect.right - 3.0f;
        const float stLeft = stRight - kScrollbarW;
        m.drawerScrollTrack = D2D1::RectF(stLeft, m.drawerViewportRect.top + 4.0f, stRight, m.drawerViewportRect.bottom - 4.0f);
        if (m.drawerMaxScroll > 0.5f) {
            const float trH = m.drawerScrollTrack.bottom - m.drawerScrollTrack.top;
            const float visRatio = (std::clamp)(vpH / m.drawerContentHeight, 0.14f, 1.0f);
            const float thumbH = (std::max)(28.0f, trH * visRatio);
            const float sRatio = (std::clamp)(curScroll / m.drawerMaxScroll, 0.0f, 1.0f);
            const float thumbTop = m.drawerScrollTrack.top + (trH - thumbH) * sRatio;
            m.drawerScrollThumb = D2D1::RectF(stLeft, thumbTop, stRight, thumbTop + thumbH);
        }
    }

    return m;
}

int HyperCoreSubView::SliderSnapFromX(float x, const LayoutMetrics& m) const noexcept {
    const float span = (std::max)(1.0f, m.sliderTrackRect.right - m.sliderTrackRect.left);
    const float norm = (std::clamp)((x - m.sliderTrackRect.left) / span, 0.0f, 1.0f);
    return (std::clamp)(static_cast<int>(std::lround(norm * 3.0f)), 0, 3);
}

HyperCoreSubView::HitTarget HyperCoreSubView::HitTest(float x, float y, const LayoutMetrics& m) const {
    // Alert bar buttons
    if (m.hasAlertBar) {
        if (draw::PointInRect(x, y, m.alertPrimaryBtnRect)) {
            return {HitKind::AlertPrimaryBtn, 0};
        }
        if (vssFailedPromptOpen_ && draw::PointInRect(x, y, m.alertSecondaryBtnRect)) {
            return {HitKind::AlertSecondaryBtn, 0};
        }
    }

    // Top Bar controls
    if (draw::PointInRect(x, y, m.topBarRect)) {
        if (draw::PointInRect(x, y, m.btnResultsRect)) {
            return {HitKind::BtnToggleResults, 0};
        }
        if (!busy_ && draw::PointInRect(x, y, m.btnRescanRect)) {
            return {HitKind::BtnRescan, 0};
        }
        for (int i = 0; i < 4; ++i) {
            if (!busy_ && draw::PointInRect(x, y, m.presetChipRects[static_cast<size_t>(i)])) {
                return {HitKind::PresetChip, i};
            }
        }
        if (!busy_ && m.btnUseRecRect.right > m.btnUseRecRect.left && draw::PointInRect(x, y, m.btnUseRecRect)) {
            return {HitKind::BtnUseRecommendation, 0};
        }
        for (int i = 0; i < 4; ++i) {
            if (!busy_ && draw::PointInRect(x, y, m.sliderSnapHitRects[static_cast<size_t>(i)])) {
                return {HitKind::SliderSnap, i};
            }
        }
        const D2D1_RECT_F wideTrack = D2D1::RectF(
            m.sliderTrackRect.left - 12.0f,
            m.sliderTrackRect.top - 12.0f,
            m.sliderTrackRect.right + 12.0f,
            m.sliderTrackRect.bottom + 18.0f
        );
        if (!busy_ && draw::PointInRect(x, y, wideTrack)) {
            return {HitKind::SliderTrack, 0};
        }
    }

    // Bottom Bar controls
    if (draw::PointInRect(x, y, m.bottomBarRect)) {
        if (applying_) {
            if (draw::PointInRect(x, y, m.btnCancelRect)) {
                return {HitKind::BtnCancelApply, 0};
            }
            return {};
        }
        if (!busy_ && draftSummary_.changeCount > 0 && draw::PointInRect(x, y, m.btnApplyRect)) {
            return {HitKind::BtnApplyPlan, 0};
        }
        if (!busy_ && draw::PointInRect(x, y, m.vssToggleRect)) {
            return {HitKind::VssAutoToggle, 0};
        }
        if (!busy_ && layerStack_.hyperCoreActive && draw::PointInRect(x, y, m.btnPeelHcRect)) {
            return {HitKind::BtnPeelHyperCore, 0};
        }
        if (!busy_ && (layerStack_.hyperCoreActive || layerStack_.hasOriginalBackup) &&
            draw::PointInRect(x, y, m.btnRestoreAllRect)) {
            return {HitKind::BtnRestoreAllOriginal, 0};
        }
        return {};
    }

    // Left Machine Map nodes
    if (draw::PointInRect(x, y, m.mapRect)) {
        for (int i = 0; i < static_cast<int>(kHyperCoreZoneCount); ++i) {
            if (draw::PointInRect(x, y, m.nodes[static_cast<size_t>(i)].hitRect)) {
                return {HitKind::MapNode, i};
            }
        }
        return {};
    }

    // Right Drawer
    if (draw::PointInRect(x, y, m.drawerRect)) {
        if (rightMode_ == RightPaneMode::ResultsAndTelemetry &&
            draw::PointInRect(x, y, m.resultsBackBtnRect)) {
            return {HitKind::DrawerBackToDetailBtn, 0};
        }

        if (m.drawerMaxScroll > 0.5f) {
            const D2D1_RECT_F thumbHit = D2D1::RectF(
                m.drawerScrollThumb.left - 5.0f,
                m.drawerScrollThumb.top,
                m.drawerScrollThumb.right + 4.0f,
                m.drawerScrollThumb.bottom
            );
            if (draw::PointInRect(x, y, thumbHit)) {
                return {HitKind::DrawerScrollbarThumb, 0};
            }
            const D2D1_RECT_F trackHit = D2D1::RectF(
                m.drawerScrollTrack.left - 5.0f,
                m.drawerScrollTrack.top,
                m.drawerScrollTrack.right + 4.0f,
                m.drawerScrollTrack.bottom
            );
            if (draw::PointInRect(x, y, trackHit)) {
                return {HitKind::DrawerScrollbarTrack, 0};
            }
        }

        if (draw::PointInRect(x, y, m.drawerViewportRect)) {
            if (rightMode_ == RightPaneMode::ZoneDetail) {
                if (selectedZone_ == HyperCoreZoneId::ThermalPower && !busy_ &&
                    draw::PointInRect(x, y, m.detailBiosBtnRect)) {
                    return {HitKind::DrawerBiosRebootBtn, 0};
                }
                for (size_t i = 0; i < m.detailRows.size(); ++i) {
                    const auto& rl = m.detailRows[i];
                    if (rl.isRiskyHold && !busy_ && draw::PointInRect(x, y, rl.holdBtnRect)) {
                        return {HitKind::DrawerRowHoldBtn, rl.itemIndex};
                    }
                    if (draw::PointInRect(x, y, rl.rect)) {
                        return {HitKind::DrawerRow, rl.itemIndex};
                    }
                }
            } else {
                if (hasApplyResult_) {
                    if (lastApplyResult_.needsReboot && draw::PointInRect(x, y, m.resultRestartBtnRect)) {
                        return {HitKind::BtnRestartNow, 0};
                    }
                    if (draw::PointInRect(x, y, m.resultExportBtnRect)) {
                        return {HitKind::BtnExportReport, 0};
                    }
                }
                if (draw::PointInRect(x, y, m.wipeHandleRect) || draw::PointInRect(x, y, m.processFieldRect)) {
                    return {HitKind::WipeDivider, 0};
                }
                if (!busy_ && draw::PointInRect(x, y, m.btnRunBenchmarkRect)) {
                    return {HitKind::BtnRunBenchmark, 0};
                }
                if (!busy_ && presentMonAvailable_ && draw::PointInRect(x, y, m.btnRunFpsRect)) {
                    return {HitKind::BtnRunFps30s, 0};
                }
                if (!busy_ && draw::PointInRect(x, y, m.btnExportBottomRect)) {
                    return {HitKind::BtnExportReport, 0};
                }
            }
        }
    }

    return {};
}

void HyperCoreSubView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }
    EnsureIndependentResources(ui);
    EnsureDeviceResources(ui);

    lastBounds_ = bounds;
    hasLastBounds_ = true;

    LayoutMetrics m = ComputeLayout(bounds);
    ActiveRightScroll().SetMaxScroll(m.drawerMaxScroll);
    m = ComputeLayout(bounds);

    ui.rt->PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_ALIASED);

    RenderTopBar(ui, m);
    if (m.hasAlertBar) {
        RenderAlertBar(ui, m);
    }
    RenderMachineMap(ui, m);
    RenderRightDrawer(ui, m);
    RenderBottomBar(ui, m);

    ui.rt->PopAxisAlignedClip();
}

void HyperCoreSubView::RenderTopBar(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.topBarRect;
    draw::FillRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BG);
    draw::DrawRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_CANVAS_BORDER, 1.0f);

    // 1. Intensity Slider Track (Gốc – Cơ bản – Trung bình – Cao + ghost Tùy chỉnh)
    const D2D1_RECT_F& tr = m.sliderTrackRect;
    draw::FillRoundRect(ui, tr, 3.0f, Theme::HC52_SLIDER_TRACK);

    const float span = (std::max)(1.0f, tr.right - tr.left);
    const float thumbNorm = (std::clamp)(sliderVisualPos_ / 3.0f, 0.0f, 1.0f);
    const float thumbX = tr.left + span * thumbNorm;
    const float trackCy = (tr.top + tr.bottom) * 0.5f;

    if (thumbX > tr.left + 2.0f) {
        draw::FillRoundRect(ui, D2D1::RectF(tr.left, tr.top, thumbX, tr.bottom), 3.0f, Theme::HC52_SLIDER_FILL);
    }

    for (int i = 0; i < 4; ++i) {
        const D2D1_POINT_2F pt = m.sliderSnapPoints[static_cast<size_t>(i)];
        const bool passed = (static_cast<float>(i) <= sliderVisualPos_ + 0.05f);
        draw::FillCircle(ui, pt.x, pt.y, 4.0f, passed ? Theme::HC52_SLIDER_FILL : Theme::HC52_SLIDER_TRACK);
        draw::DrawCircle(ui, pt.x, pt.y, 4.0f, passed ? Theme::HC52_SLIDER_THUMB : Theme::HC52_STROKE_IDLE, 1.0f);

        const bool isCurrent = (currentLevel_ != HyperCoreLevel::Custom && LevelToSnapIndex(currentLevel_) == i);
        const D2D1_RECT_F lblR = D2D1::RectF(pt.x - 36.0f, pt.y + 8.0f, pt.x + 36.0f, pt.y + 24.0f);
        DrawTextNoSnap(
            ui,
            kSliderSnapLabels[static_cast<size_t>(i)],
            isCurrent ? fmtSmallBold_ : fmtSmall_,
            lblR,
            isCurrent ? Theme::HC52_CHIP_ACTIVE_TEXT : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // Ghost "Tùy chỉnh" marker when user manually tweaked items
    if (currentLevel_ == HyperCoreLevel::Custom) {
        const float gx = thumbX;
        draw::FillCircle(ui, gx, trackCy, 7.5f, Theme::HC52_DRAWER_BG);
        draw::DrawCircle(ui, gx, trackCy, 7.5f, Theme::HC52_SLIDER_GHOST, 2.0f);
        const D2D1_RECT_F customPill = D2D1::RectF(tr.right + 8.0f, trackCy - 9.0f, tr.right + 72.0f, trackCy + 9.0f);
        if (customPill.right < m.presetChipRects[0].left - 4.0f) {
            draw::FillRoundRect(ui, customPill, 9.0f, Theme::HC52_CHIP_BG);
            draw::DrawRoundRect(ui, customPill, 9.0f, Theme::HC52_SLIDER_GHOST, 1.0f);
            DrawTextNoSnap(ui, L"Tùy chỉnh", fmtSmall_, customPill, Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    } else {
        draw::FillCircle(ui, thumbX, trackCy, 7.5f, Theme::HC52_DRAWER_BG);
        draw::DrawCircle(ui, thumbX, trackCy, 7.5f, Theme::HC52_SLIDER_THUMB, 2.4f);
        draw::FillCircle(ui, thumbX, trackCy, 3.0f, Theme::HC52_SLIDER_THUMB);
    }

    // 2. 4 Purpose Preset Chips
    for (int i = 0; i < 4; ++i) {
        const D2D1_RECT_F& cr = m.presetChipRects[static_cast<size_t>(i)];
        const HyperCorePreset p = static_cast<HyperCorePreset>(i + 1);
        const bool active = (activePreset_ == p);
        const bool hov = (hover_.kind == HitKind::PresetChip && hover_.index == i);
        draw::FillRoundRect(
            ui,
            cr,
            8.0f,
            active ? Theme::HC52_CHIP_ACTIVE_BG : (hov ? Theme::HC52_DRAWER_ROW_HOVER : Theme::HC52_CHIP_BG)
        );
        draw::DrawRoundRect(
            ui,
            cr,
            8.0f,
            active ? Theme::HC52_CHIP_ACTIVE_BORDER : Theme::HC52_CANVAS_BORDER,
            1.0f
        );
        DrawTextNoSnap(
            ui,
            kPresetChipLabels[static_cast<size_t>(i)],
            active ? fmtSmallBold_ : fmtSmall_,
            cr,
            active ? Theme::HC52_CHIP_ACTIVE_TEXT : Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_CENTER
        );
    }

    // 3. Khám lại & Kết quả & Đo buttons
    draw::DrawSecondaryButton(
        ui,
        m.btnRescanRect,
        L"Khám lại",
        hover_.kind == HitKind::BtnRescan,
        pressed_.kind == HitKind::BtnRescan,
        8.0f
    );
    {
        const bool onResults = (rightMode_ == RightPaneMode::ResultsAndTelemetry);
        const bool hov = (hover_.kind == HitKind::BtnToggleResults);
        draw::FillRoundRect(
            ui,
            m.btnResultsRect,
            8.0f,
            onResults ? Theme::HC52_CHIP_ACTIVE_BG : (hov ? Theme::HC52_DRAWER_ROW_HOVER : Theme::HC52_CHIP_BG)
        );
        draw::DrawRoundRect(
            ui,
            m.btnResultsRect,
            8.0f,
            onResults ? Theme::HC52_CHIP_ACTIVE_BORDER : Theme::HC52_CANVAS_BORDER,
            1.0f
        );
        DrawTextNoSnap(
            ui,
            L"Kết quả & Đo",
            onResults ? fmtSmallBold_ : fmtSmall_,
            m.btnResultsRect,
            onResults ? Theme::HC52_CHIP_ACTIVE_TEXT : Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_CENTER
        );
    }

    // Divider line between Row 1 and Row 2
    draw::DrawLine(ui, r.left + 12.0f, r.top + 49.0f, r.right - 12.0f, r.top + 49.0f, Theme::DIVIDER_SOFT, 1.0f);

    // 4. Live 1-line Draft Summary (or Hardware Recommendation)
    const std::wstring_view line = busy_ && !busyText_.empty()
        ? std::wstring_view(busyText_)
        : std::wstring_view(draftSummary_.summaryLine);
    const D2D1_COLOR_F lineCol = (draftSummary_.changeCount > 0)
        ? Theme::TEXT_PRIMARY
        : Theme::TEXT_SECONDARY;
    DrawTextNoSnap(
        ui,
        line,
        (draftSummary_.changeCount > 0) ? fmtSmallBold_ : fmtSmall_,
        m.summaryLineRect,
        lineCol,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    if (m.btnUseRecRect.right > m.btnUseRecRect.left) {
        draw::DrawSecondaryButton(
            ui,
            m.btnUseRecRect,
            L"Dùng gợi ý",
            hover_.kind == HitKind::BtnUseRecommendation,
            pressed_.kind == HitKind::BtnUseRecommendation,
            7.0f
        );
    }
}

void HyperCoreSubView::RenderAlertBar(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.alertBarRect;
    const bool isErrorStyle = vssFailedPromptOpen_ || healthGate_.needsAttention;
    draw::FillRoundRect(ui, r, 10.0f, isErrorStyle ? Theme::HC52_RISK_BG : Theme::HC52_WARN_BG);
    draw::DrawRoundRect(ui, r, 10.0f, isErrorStyle ? Theme::HC52_RISK_BORDER : Theme::HC52_WARN_BORDER, 1.0f);

    const float cy = (r.top + r.bottom) * 0.5f;
    draw::FillCircle(ui, r.left + 14.0f, cy, 4.0f, isErrorStyle ? Theme::HC52_RISK_ACCENT : Theme::HC52_WARN_DOT);

    std::wstring msg;
    const wchar_t* primaryLbl = L"Áp dụng lại";
    if (vssFailedPromptOpen_) {
        msg = vssFailedReason_.empty()
            ? L"Không tạo được điểm khôi phục hệ thống. Bạn muốn tiếp tục không cần điểm khôi phục hay hủy?"
            : (L"Không tạo được điểm khôi phục: " + vssFailedReason_);
        primaryLbl = L"Tiếp tục không cần VSS";
    } else if (healthGate_.needsAttention) {
        msg = healthGate_.summary.empty()
            ? L"Phát hiện lỗi sức khỏe hệ thống sau khi khởi động lại. Nên khôi phục lớp vừa áp."
            : healthGate_.summary;
        primaryLbl = L"Khôi phục lớp vừa áp";
    } else {
        msg = L"Phát hiện " + std::to_wstring(drift_.driftedItemIds.size()) +
              L" mục bị Windows đặt lại (trôi cấu hình). Bạn có muốn áp dụng lại không?";
        primaryLbl = L"Áp dụng lại";
    }

    const D2D1_RECT_F textR = D2D1::RectF(r.left + 26.0f, r.top, m.alertPrimaryBtnRect.left - 10.0f, r.bottom);
    DrawTextNoSnap(
        ui,
        msg,
        fmtSmallBold_,
        textR,
        isErrorStyle ? Theme::HC52_RISK_ACCENT : Theme::HC52_WARN_DOT,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    draw::DrawSecondaryButton(
        ui,
        m.alertPrimaryBtnRect,
        primaryLbl,
        hover_.kind == HitKind::AlertPrimaryBtn,
        pressed_.kind == HitKind::AlertPrimaryBtn,
        7.0f
    );
    if (vssFailedPromptOpen_) {
        draw::DrawSecondaryButton(
            ui,
            m.alertSecondaryBtnRect,
            L"Hủy",
            hover_.kind == HitKind::AlertSecondaryBtn,
            pressed_.kind == HitKind::AlertSecondaryBtn,
            7.0f
        );
    }
}

void HyperCoreSubView::RenderMachineMap(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.mapRect;
    draw::FillRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_CANVAS_BG);
    draw::DrawRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_CANVAS_BORDER, 1.0f);

    ui.rt->PushAxisAlignedClip(
        D2D1::RectF(r.left + 2.0f, r.top + 2.0f, r.right - 2.0f, r.bottom - 2.0f),
        D2D1_ANTIALIAS_MODE_ALIASED
    );

    // 1. Subtle technical blueprint dot grid
    const D2D1_COLOR_F dotCol = draw::ApplyContentAlpha(ui, Theme::HC52_CANVAS_GRID_DOT);
    if (dotCol.a > 0.001f) {
        ui.brush->SetColor(dotCol);
        constexpr float kGridStep = 22.0f;
        for (float gx = r.left + 16.0f; gx < r.right - 12.0f; gx += kGridStep) {
            for (float gy = r.top + 16.0f; gy < r.bottom - 12.0f; gy += kGridStep) {
                ui.rt->FillRectangle(D2D1::RectF(gx, gy, gx + 1.5f, gy + 1.5f), ui.brush);
            }
        }
    }

    // Top-left machine profile tag (real Laptop vs PC adaptation)
    {
        const bool isLaptop = (hwProfile_.profile == HyperCoreMachineProfile::Laptop);
        const bool wifiLock = hwProfile_.isWifiDriverLocked();
        std::wstring tag = isLaptop ? L"Laptop" : L"Máy tính để bàn";
        tag += wifiLock ? L" • Wi-Fi (khóa bảo vệ)" : L" • Mạng dây LAN";
        const D2D1_RECT_F tagR = D2D1::RectF(r.left + 12.0f, r.top + 10.0f, r.left + 218.0f, r.top + 32.0f);
        draw::FillRoundRect(ui, tagR, 8.0f, Theme::HC52_DRAWER_BG);
        draw::DrawRoundRect(ui, tagR, 8.0f, Theme::HC52_CANVAS_BORDER, 1.0f);
        DrawTextNoSnap(ui, tag, fmtSmall_, tagR, Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    // 2. Structural concentric rings (Z5 WindowsCore backdrop ring + Z7 Security outer perimeter ring)
    {
        const D2D1_POINT_2F c = m.mapCenter;
        draw::FillCircle(ui, c.x, c.y, m.coreRingRadius, Theme::HC52_RING_CORE_BG);
        draw::DrawCircle(ui, c.x, c.y, m.coreRingRadius, Theme::HC52_CANVAS_BORDER, 1.0f);

        const D2D1_COLOR_F secCol = draw::ApplyContentAlpha(ui, Theme::HC52_RING_SEC_STROKE);
        if (secCol.a > 0.001f) {
            ui.brush->SetColor(secCol);
            ui.rt->DrawEllipse(
                D2D1::Ellipse(c, m.securityRingRadius, m.securityRingRadius * 0.92f),
                ui.brush,
                1.0f,
                dashedStroke_
            );
        }
    }

    // 3. Geometric bus traces connecting orbiting nodes to central CPU + lower Thermal/Power rail
    {
        const D2D1_POINT_2F cpuPt = m.nodes[0].center;
        const bool pwrActive = (zoneSnapshots_[static_cast<size_t>(HyperCoreZoneId::ThermalPower)].appliedCount > 0);
        const D2D1_COLOR_F railCol = pwrActive ? Theme::HC52_BUS_TRACE_ACTIVE : Theme::HC52_BUS_TRACE;

        for (size_t i = 1; i < kHyperCoreZoneCount; ++i) {
            const D2D1_POINT_2F pt = m.nodes[i].center;
            const bool isDraftTrace = (zoneSnapshots_[i].draftChangedCount > 0);
            const D2D1_COLOR_F col = isDraftTrace
                ? Theme::HC52_STROKE_DRAFT
                : ((zoneSnapshots_[i].appliedCount > 0) ? Theme::HC52_BUS_TRACE_ACTIVE : Theme::HC52_BUS_TRACE);
            const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, col);
            if (eff.a <= 0.001f) {
                continue;
            }
            ui.brush->SetColor(eff);
            ID2D1StrokeStyle* st = isDraftTrace ? dashedStroke_ : solidRoundStroke_;
            if (i <= 4u) {
                // Clean 2-segment orthogonal/angled PCB bus trace
                const float midX = cpuPt.x + (pt.x - cpuPt.x) * 0.42f;
                ui.rt->DrawLine(cpuPt, D2D1::Point2F(midX, cpuPt.y), ui.brush, 1.4f, st);
                ui.rt->DrawLine(D2D1::Point2F(midX, cpuPt.y), pt, ui.brush, 1.4f, st);
            } else if (i == 6u || i == 8u) {
                ui.rt->DrawLine(cpuPt, pt, ui.brush, 1.4f, st);
            }
        }

        // Horizontal lower power rail connecting Z5 -- Z8 -- Z7
        const D2D1_POINT_2F p5 = m.nodes[5].center;
        const D2D1_POINT_2F p7 = m.nodes[7].center;
        draw::DrawLine(ui, p5.x, m.powerRailY, p7.x, m.powerRailY, railCol, 1.4f);
    }

    // 4. Draw all 9 real-hardware nodes with line-style state encoding
    for (size_t i = 0; i < kHyperCoreZoneCount; ++i) {
        const auto& ng = m.nodes[i];
        const auto& zs = zoneSnapshots_[i];

        // Sequential onboarding draw-in alpha/scale (<= 700ms 1-shot)
        float nodeReveal = 1.0f;
        if (onboardingAnimActive_) {
            const float delay = static_cast<float>(i) * 0.055f;
            const float localT = (onboardingElapsed_ - delay) / 0.22f;
            nodeReveal = EaseOutCubic(localT);
            if (nodeReveal <= 0.01f) {
                continue;
            }
        }

        const bool isSelected = (static_cast<int>(selectedZone_) == static_cast<int>(i));
        const bool isHovered  = (hover_.kind == HitKind::MapNode && hover_.index == static_cast<int>(i));
        const bool isFocused  = (focusedZoneIdx_ == static_cast<int>(i));
        const float rNode     = ng.radius * (0.86f + 0.14f * nodeReveal);

        // Node fill surface
        D2D1_COLOR_F fillCol = Theme::HC52_NODE_BG;
        if (isSelected) {
            fillCol = Theme::HC52_NODE_BG_SELECTED;
        } else if (isHovered) {
            fillCol = Theme::HC52_NODE_BG_HOVER;
        }
        draw::FillCircle(ui, ng.center.x, ng.center.y, rNode, Theme::WithAlpha(fillCol, nodeReveal));

        // Keyboard focus ring (crisp 2px HC52_FOCUS_RING)
        if (isFocused) {
            draw::DrawCircle(ui, ng.center.x, ng.center.y, rNode + 4.5f, Theme::HC52_FOCUS_RING, 2.0f);
        }

        // Line-style state encoding (exact spec!)
        if (zs.allInapplicable || zs.applicableCount == 0) {
            // Thin faint hairline = not applicable on this PC
            draw::DrawCircle(
                ui, ng.center.x, ng.center.y, rNode,
                Theme::WithAlpha(Theme::HC52_STROKE_INAPPLICABLE, nodeReveal), 1.0f
            );
        } else {
            // Base idle track ring
            draw::DrawCircle(
                ui, ng.center.x, ng.center.y, rNode,
                Theme::WithAlpha(Theme::HC52_STROKE_IDLE, nodeReveal * 0.75f), 1.4f
            );

            // Applied arc (solid full circle if 100%, proportional arc if partial)
            const float appliedFrac = (std::clamp)(
                static_cast<float>(zs.appliedCount) / static_cast<float>((std::max)(1, zs.applicableCount)),
                0.0f, 1.0f
            );
            if (appliedFrac >= 0.999f || (applying_ && zoneCompletedInApply_[i])) {
                draw::DrawCircle(
                    ui, ng.center.x, ng.center.y, rNode,
                    Theme::WithAlpha(Theme::HC52_STROKE_APPLIED, nodeReveal), 2.3f
                );
            } else if (appliedFrac > 0.001f) {
                DrawArcSegment(
                    ui,
                    ng.center.x,
                    ng.center.y,
                    rNode,
                    -90.0f,
                    360.0f * appliedFrac,
                    Theme::WithAlpha(Theme::HC52_STROKE_APPLIED, nodeReveal),
                    2.3f,
                    solidRoundStroke_
                );
            }

            // Draft preview dashed ring (or live apply transition dashed -> solid!)
            if (zs.draftChangedCount > 0 && !(applying_ && zoneCompletedInApply_[i])) {
                const bool isLiveStepZone = (applying_ && applyStepAnimActive_ && applyStepZone_ == zs.zone);
                const float stepT = isLiveStepZone ? EaseInOutCubic(applyStepElapsed_ / kApplyStepDurSec) : 0.0f;
                const D2D1_COLOR_F dashCol = draw::ApplyContentAlpha(
                    ui, Theme::WithAlpha(Theme::HC52_STROKE_DRAFT, nodeReveal)
                );
                if (dashCol.a > 0.001f) {
                    ui.brush->SetColor(dashCol);
                    ui.rt->DrawEllipse(
                        D2D1::Ellipse(ng.center, rNode + 3.0f, rNode + 3.0f),
                        ui.brush,
                        1.8f,
                        dashedStroke_
                    );
                }
                if (isLiveStepZone && stepT > 0.01f) {
                    DrawArcSegment(
                        ui,
                        ng.center.x,
                        ng.center.y,
                        rNode + 3.0f,
                        -90.0f,
                        360.0f * stepT,
                        Theme::HC52_STROKE_APPLIED,
                        2.2f,
                        solidRoundStroke_
                    );
                }
            }
        }

        // Custom cached geometric glyph at center of node
        if (zoneGlyphs_[i]) {
            D2D1_COLOR_F glyphCol = Theme::HC52_GLYPH_IDLE;
            if (zs.allInapplicable || zs.applicableCount == 0) {
                glyphCol = Theme::HC52_GLYPH_MUTED;
            } else if (isSelected || zs.appliedCount > 0 || zs.draftChangedCount > 0) {
                glyphCol = Theme::HC52_GLYPH_ACTIVE;
            }
            const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, Theme::WithAlpha(glyphCol, nodeReveal));
            if (eff.a > 0.001f) {
                D2D1::Matrix3x2F prevTx{};
                ui.rt->GetTransform(&prevTx);
                const float gScale = (i == 0u) ? 1.15f : 0.92f;
                const D2D1::Matrix3x2F tx =
                    D2D1::Matrix3x2F::Scale(gScale, gScale) *
                    D2D1::Matrix3x2F::Translation(ng.center.x, ng.center.y) *
                    prevTx;
                ui.rt->SetTransform(tx);
                ui.brush->SetColor(eff);
                ui.rt->DrawGeometry(zoneGlyphs_[i], ui.brush, 1.75f, solidRoundStroke_);
                ui.rt->SetTransform(prevTx);
            }
        }

        // Small amber warning dot (top-right of node) for DriftGuard OR CompatScanner warning
        if (zs.hasDrift || zs.hasCompatWarn) {
            const float dx = ng.center.x + rNode * 0.72f;
            const float dy = ng.center.y - rNode * 0.72f;
            draw::FillCircle(ui, dx, dy, 4.8f, Theme::HC52_DRAWER_BG);
            draw::FillCircle(ui, dx, dy, 3.3f, Theme::HC52_WARN_DOT);
        }

        // Node short Vietnamese label below circle
        std::wstring label = kZoneShortLabels[i];
        if (i == 0u && !hwSnapshot_.cpuName.empty()) {
            label = FormatShortCpuName(hwSnapshot_.cpuName);
        }
        DrawTextNoSnap(
            ui,
            label,
            isSelected ? fmtSmallBold_ : fmtSmall_,
            ng.labelRect,
            (zs.allInapplicable || zs.applicableCount == 0)
                ? Theme::TEXT_MUTED
                : (isSelected ? Theme::HC52_CHIP_ACTIVE_TEXT : Theme::TEXT_PRIMARY),
            DWRITE_TEXT_ALIGNMENT_CENTER
        );
    }

    // 5. Bottom 1-line hover/context caption inside Map Canvas
    std::wstring caption;
    if (hover_.kind == HitKind::MapNode && hover_.index >= 0 &&
        hover_.index < static_cast<int>(kHyperCoreZoneCount)) {
        caption = kZoneHoverHints[static_cast<size_t>(hover_.index)];
    } else if (applying_ && !applyProgress_.statusText.empty()) {
        caption = applyProgress_.statusText;
    } else {
        const auto& selZ = zoneSnapshots_[static_cast<size_t>(selectedZone_)];
        caption = selZ.viTitle + L": " + std::to_wstring(selZ.appliedCount) + L"/" +
                  std::to_wstring(selZ.applicableCount) + L" mục đang tối ưu" +
                  (selZ.draftChangedCount > 0
                       ? (L"  •  " + std::to_wstring(selZ.draftChangedCount) + L" mục sẽ đổi theo kế hoạch")
                       : L"  •  Bấm vùng khác hoặc dùng Tab để chuyển nhanh");
    }
    DrawTextNoSnap(
        ui,
        caption,
        fmtSmall_,
        m.mapCaptionRect,
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_CENTER
    );

    ui.rt->PopAxisAlignedClip();
}

void HyperCoreSubView::RenderRightDrawer(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.drawerRect;
    draw::FillRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BG);
    draw::DrawRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BORDER, 1.0f);

    float slideX = 0.0f;
    if (drawerSlideActive_) {
        const float t = EaseOutCubic(drawerSlideElapsed_ / kDrawerSlideDurSec);
        slideX = (1.0f - t) * 20.0f;
    }

    ui.rt->PushAxisAlignedClip(
        D2D1::RectF(r.left + 1.0f, r.top + 1.0f, r.right - 1.0f, r.bottom - 1.0f),
        D2D1_ANTIALIAS_MODE_ALIASED
    );

    if (rightMode_ == RightPaneMode::ZoneDetail) {
        RenderDetailMode(ui, m, slideX);
    } else {
        RenderResultsMode(ui, m, slideX);
    }

    // Slim scrollbar inside drawer
    if (m.drawerMaxScroll > 0.5f) {
        const bool activeBar = draggingScrollbar_ || hover_.kind == HitKind::DrawerScrollbarThumb;
        draw::FillRoundRect(
            ui,
            m.drawerScrollThumb,
            kScrollbarW * 0.5f,
            activeBar ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB
        );
    }

    ui.rt->PopAxisAlignedClip();
}

void HyperCoreSubView::RenderDetailMode(const UiResources& ui, const LayoutMetrics& m, float slideX) const {
    const D2D1_RECT_F& hdr = m.drawerHeaderRect;
    const auto& zs = zoneSnapshots_[static_cast<size_t>(selectedZone_)];

    // Fixed Header: Zone Name + real hardware header sentence (2-line wrap, clean (R)/(TM) stripped)
    const D2D1_RECT_F titleR = D2D1::RectF(hdr.left + 14.0f + slideX, hdr.top + 8.0f, hdr.right - 14.0f, hdr.top + 30.0f);
    const std::wstring headerTitle = zs.viTitle + L"  (" +
                                     std::to_wstring(zs.appliedCount) + L"/" +
                                     std::to_wstring(zs.applicableCount) + L")";
    DrawTextNoSnap(ui, headerTitle, fmtTitle_, titleR, Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING);

    const std::wstring sentence = CleanHardwareDisplayText(
        HyperCoreOrchestrator::BuildZoneHeaderSentence(selectedZone_, items_, hwSnapshot_)
    );
    const D2D1_RECT_F subR = D2D1::RectF(hdr.left + 14.0f + slideX, hdr.top + 31.0f, hdr.right - 14.0f, hdr.bottom - 5.0f);
    DrawTextNoSnap(
        ui,
        sentence,
        fmtSmall_,
        subR,
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
        true
    );

    draw::DrawLine(ui, hdr.left + 10.0f, hdr.bottom, hdr.right - 10.0f, hdr.bottom, Theme::DIVIDER_SOFT, 1.0f);

    // Scrollable Drawer Body (PushAxisAlignedClip + NO_SNAP!)
    ui.rt->PushAxisAlignedClip(m.drawerViewportRect, D2D1_ANTIALIAS_MODE_ALIASED);

    // Optional Zone Context Card (Z8 ThermalPower BIOS hints OR Z6 GameApps summary)
    if (selectedZone_ == HyperCoreZoneId::ThermalPower && m.detailContextCardRect.bottom > m.detailContextCardRect.top) {
        D2D1_RECT_F cr = m.detailContextCardRect;
        cr.left += slideX;
        cr.right += slideX;
        draw::FillRoundRect(ui, cr, 10.0f, Theme::HC52_CANVAS_BG);
        draw::DrawRoundRect(ui, cr, 10.0f, Theme::HC52_CANVAS_BORDER, 1.0f);

        DrawTextNoSnap(
            ui,
            L"Gợi ý phần cứng & BIOS (chỉ đọc)",
            fmtSmallBold_,
            D2D1::RectF(cr.left + 10.0f, cr.top + 6.0f, cr.right - 10.0f, cr.top + 24.0f),
            Theme::TEXT_PRIMARY
        );
        const std::wstring ramLine = biosRecs_.ramChannelSummary.empty()
            ? L"RAM: chưa có dữ liệu kênh nhớ"
            : biosRecs_.ramChannelSummary;
        const std::wstring hzLine = biosRecs_.displayHzHint.empty()
            ? (L"Màn hình " + std::to_wstring(biosRecs_.displayHz) + L" Hz • Khóa FPS gợi ý: " +
               std::to_wstring(biosRecs_.recommendedFrameCap))
            : biosRecs_.displayHzHint;
        DrawTextNoSnap(
            ui, ramLine, fmtSmall_,
            D2D1::RectF(cr.left + 10.0f, cr.top + 25.0f, cr.right - 10.0f, cr.top + 43.0f),
            Theme::TEXT_SECONDARY
        );
        DrawTextNoSnap(
            ui, hzLine, fmtSmall_,
            D2D1::RectF(cr.left + 10.0f, cr.top + 43.0f, m.detailBiosBtnRect.left - 8.0f + slideX, cr.top + 62.0f),
            Theme::TEXT_SECONDARY
        );
        D2D1_RECT_F br = m.detailBiosBtnRect;
        br.left += slideX;
        br.right += slideX;
        draw::DrawSecondaryButton(
            ui,
            br,
            L"Vào BIOS UEFI",
            hover_.kind == HitKind::DrawerBiosRebootBtn,
            pressed_.kind == HitKind::DrawerBiosRebootBtn,
            7.0f
        );
    } else if (selectedZone_ == HyperCoreZoneId::GameApps && m.detailContextCardRect.bottom > m.detailContextCardRect.top) {
        D2D1_RECT_F cr = m.detailContextCardRect;
        cr.left += slideX;
        cr.right += slideX;
        draw::FillRoundRect(ui, cr, 10.0f, Theme::HC52_CANVAS_BG);
        draw::DrawRoundRect(ui, cr, 10.0f, Theme::HC52_CANVAS_BORDER, 1.0f);
        const std::wstring gLine = gameSummary_.summaryLine.empty()
            ? (L"Phát hiện " + std::to_wstring(gameSummary_.installedGamesCount) +
               L" trò chơi • Khóa FPS gợi ý: " + std::to_wstring(gameSummary_.recommendedFrameCap) + L" FPS")
            : gameSummary_.summaryLine;
        DrawTextNoSnap(
            ui, gLine, fmtSmall_,
            D2D1::RectF(cr.left + 10.0f, cr.top + 6.0f, cr.right - 10.0f, cr.bottom - 6.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            true
        );
    }

    // Clean Non-iOS Item Rows
    for (size_t ri = 0; ri < m.detailRows.size(); ++ri) {
        const auto& rl = m.detailRows[ri];
        if (rl.rect.bottom < m.drawerViewportRect.top - 4.0f || rl.rect.top > m.drawerViewportRect.bottom + 4.0f) {
            continue;
        }
        const auto& item = items_[static_cast<size_t>(rl.itemIndex)];
        const bool isLocked = (!item.applicable || item.locked);
        const bool liveOn   = IsLiveApplied(item.liveState);
        const bool draftDiff = (!isLocked && item.draftSelected != liveOn);
        const bool isHov    = (hover_.kind == HitKind::DrawerRow && hover_.index == rl.itemIndex) ||
                              (hover_.kind == HitKind::DrawerRowHoldBtn && hover_.index == rl.itemIndex);
        const bool isKeyFoc = (focusedRowIdx_ == static_cast<int>(ri));

        D2D1_RECT_F rr = rl.rect;
        rr.left += slideX;
        rr.right += slideX;

        D2D1_COLOR_F bg = Theme::HC52_DRAWER_BG;
        if (isLocked) {
            bg = Theme::HC52_DRAWER_ROW_LOCKED;
        } else if (draftDiff) {
            bg = Theme::HC52_DRAWER_ROW_DRAFT;
        } else if (isHov) {
            bg = Theme::HC52_DRAWER_ROW_HOVER;
        }
        draw::FillRoundRect(ui, rr, 10.0f, bg);

        D2D1_COLOR_F bd = Theme::HC52_CANVAS_BORDER;
        if (isKeyFoc) {
            bd = Theme::HC52_FOCUS_RING;
        } else if (draftDiff) {
            bd = Theme::HC52_STROKE_DRAFT;
        }
        draw::DrawRoundRect(ui, rr, 10.0f, bd, isKeyFoc ? 1.8f : 1.0f);

        // Left: custom 4-state geometric status glyph (NO iOS switch!)
        const float glyphCx = rr.left + 19.0f;
        const float glyphCy = rr.top + 24.0f;
        DrawItemStateGlyph(ui, glyphCx, glyphCy, item.liveState, draftDiff, isLocked);

        const float textLeft = rr.left + 36.0f;
        const float textRight = rl.isRiskyHold ? (rl.holdBtnRect.left + slideX - 8.0f) : (rr.right - 10.0f);

        // Title + compact Risk / Reboot tags
        DrawTextNoSnap(
            ui,
            item.viName,
            fmtBodyBold_,
            D2D1::RectF(textLeft, rr.top + 7.0f, textRight, rr.top + 26.0f),
            isLocked ? Theme::TEXT_MUTED : Theme::TEXT_PRIMARY
        );

        // Effect description (2 full wrapped lines with NO_SNAP + ellipsis trimming)
        DrawTextNoSnap(
            ui,
            item.viEffect,
            fmtSmall_,
            D2D1::RectF(textLeft, rr.top + 26.0f, textRight, rr.top + 58.0f),
            isLocked ? Theme::TEXT_MUTED : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
            true
        );

        // Bottom metadata row: Risk tag + Reboot tag OR Lock reason / Risk note
        const float metaTop = rr.top + 60.0f;
        if (isLocked) {
            const std::wstring reason = item.lockReason.empty()
                ? L"Không áp dụng cho máy này"
                : item.lockReason;
            DrawTextNoSnap(
                ui,
                reason,
                fmtSmall_,
                D2D1::RectF(textLeft, metaTop, textRight, rr.bottom - 4.0f),
                Theme::TEXT_MUTED
            );
        } else {
            float tx = textLeft;
            const D2D1_COLOR_F riskBg = (item.risk == HyperCoreRisk::Risky)
                ? Theme::HC52_RISK_BG
                : ((item.risk == HyperCoreRisk::Warn) ? Theme::HC52_WARN_BG : Theme::RISK49_SAFE_BG);
            const D2D1_COLOR_F riskFg = (item.risk == HyperCoreRisk::Risky)
                ? Theme::HC52_RISK_ACCENT
                : ((item.risk == HyperCoreRisk::Warn) ? Theme::HC52_WARN_DOT : Theme::RISK49_SAFE_ACCENT);
            const std::wstring riskTxt = FormatRiskVietnamese(item.risk);
            const D2D1_RECT_F riskPill = D2D1::RectF(tx, metaTop, tx + 62.0f, metaTop + 18.0f);
            draw::FillRoundRect(ui, riskPill, 6.0f, riskBg);
            DrawTextNoSnap(ui, riskTxt, fmtSmall_, riskPill, riskFg, DWRITE_TEXT_ALIGNMENT_CENTER);
            tx = riskPill.right + 6.0f;

            if (item.requiresReboot) {
                const D2D1_RECT_F rbPill = D2D1::RectF(tx, metaTop, tx + 88.0f, metaTop + 18.0f);
                draw::FillRoundRect(ui, rbPill, 6.0f, Theme::HC52_CHIP_BG);
                DrawTextNoSnap(ui, L"Khởi động lại", fmtSmall_, rbPill, Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER);
                tx = rbPill.right + 6.0f;
            }

            if (draftDiff) {
                const wchar_t* dTxt = item.draftSelected ? L"• Sẽ bật" : L"• Sẽ tắt";
                DrawTextNoSnap(
                    ui, dTxt, fmtSmallBold_,
                    D2D1::RectF(tx, metaTop, textRight, metaTop + 18.0f),
                    Theme::HC52_STROKE_APPLIED
                );
            }

            if (item.risk == HyperCoreRisk::Risky && !item.viRiskNote.empty()) {
                DrawTextNoSnap(
                    ui,
                    item.viRiskNote,
                    fmtSmall_,
                    D2D1::RectF(textLeft, metaTop + 20.0f, textRight, rr.bottom - 4.0f),
                    Theme::HC52_RISK_ACCENT,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
                    true
                );
            }
        }

        // Inline 900ms Hold-to-Confirm circular ring for Risky items (NO popup!)
        if (rl.isRiskyHold) {
            D2D1_RECT_F hbr = rl.holdBtnRect;
            hbr.left += slideX;
            hbr.right += slideX;
            const bool isHoldingThis = (holdKind_ == HoldTargetKind::RiskyItemRow && holdItemIndex_ == rl.itemIndex);
            const float prog = isHoldingThis ? holdProgress_ : 0.0f;
            const wchar_t* hLbl = item.draftSelected ? L"Bỏ chọn" : L"Giữ 0.9s";
            DrawHoldRing(
                ui,
                hbr,
                hLbl,
                prog,
                hover_.kind == HitKind::DrawerRowHoldBtn && hover_.index == rl.itemIndex,
                !busy_,
                !item.draftSelected
            );
        }
    }

    ui.rt->PopAxisAlignedClip();
}

void HyperCoreSubView::RenderResultsMode(const UiResources& ui, const LayoutMetrics& m, float slideX) const {
    const D2D1_RECT_F& hdr = m.drawerHeaderRect;
    DrawTextNoSnap(
        ui,
        L"Kết quả & Đo thực tế",
        fmtTitle_,
        D2D1::RectF(hdr.left + 14.0f + slideX, hdr.top + 10.0f, m.resultsBackBtnRect.left - 8.0f, hdr.top + 32.0f),
        Theme::TEXT_PRIMARY
    );
    DrawTextNoSnap(
        ui,
        L"Số liệu đọc trực tiếp từ Windows — chưa có sẽ để trống",
        fmtSmall_,
        D2D1::RectF(hdr.left + 14.0f + slideX, hdr.top + 34.0f, m.resultsBackBtnRect.left - 8.0f, hdr.bottom - 6.0f),
        Theme::TEXT_SECONDARY
    );
    draw::DrawSecondaryButton(
        ui,
        m.resultsBackBtnRect,
        L"Về chi tiết",
        hover_.kind == HitKind::DrawerBackToDetailBtn,
        pressed_.kind == HitKind::DrawerBackToDetailBtn,
        7.0f
    );
    draw::DrawLine(ui, hdr.left + 10.0f, hdr.bottom, hdr.right - 10.0f, hdr.bottom, Theme::DIVIDER_SOFT, 1.0f);

    ui.rt->PushAxisAlignedClip(m.drawerViewportRect, D2D1_ANTIALIAS_MODE_ALIASED);

    // 1. Result Card (when Apply finished)
    if (hasApplyResult_) {
        D2D1_RECT_F rc = m.resultCardRect;
        rc.left += slideX;
        rc.right += slideX;
        const bool anyFail = (lastApplyResult_.failed > 0);
        draw::FillRoundRect(ui, rc, 10.0f, anyFail ? Theme::HC52_WARN_BG : Theme::RISK49_SAFE_BG);
        draw::DrawRoundRect(ui, rc, 10.0f, anyFail ? Theme::HC52_WARN_BORDER : Theme::RISK49_SAFE_BORDER, 1.0f);

        const std::wstring head =
            std::to_wstring(lastApplyResult_.succeeded) + L" thành công  •  " +
            std::to_wstring(lastApplyResult_.skipped) + L" bỏ qua  •  " +
            std::to_wstring(lastApplyResult_.failed) + L" lỗi";
        DrawTextNoSnap(
            ui, head, fmtBodyBold_,
            D2D1::RectF(rc.left + 10.0f, rc.top + 8.0f, rc.right - 10.0f, rc.top + 28.0f),
            anyFail ? Theme::HC52_WARN_DOT : Theme::RISK49_SAFE_ACCENT
        );

        const std::wstring sub = !lastApplyResult_.errorDetail.empty()
            ? lastApplyResult_.errorDetail
            : (lastApplyResult_.needsReboot
                   ? L"Một số thay đổi cần khởi động lại máy để có hiệu lực đầy đủ."
                   : L"Hoàn tất áp dụng an toàn — không cần khởi động lại.");
        DrawTextNoSnap(
            ui, sub, fmtSmall_,
            D2D1::RectF(rc.left + 10.0f, rc.top + 29.0f, rc.right - 10.0f, rc.top + 48.0f),
            Theme::TEXT_SECONDARY
        );

        if (lastApplyResult_.needsReboot) {
            D2D1_RECT_F rb = m.resultRestartBtnRect;
            rb.left += slideX;
            rb.right += slideX;
            draw::DrawSecondaryButton(
                ui, rb, L"Khởi động lại ngay",
                hover_.kind == HitKind::BtnRestartNow,
                pressed_.kind == HitKind::BtnRestartNow,
                7.0f
            );
        }
        D2D1_RECT_F eb = m.resultExportBtnRect;
        eb.left += slideX;
        eb.right += slideX;
        draw::DrawSecondaryButton(
            ui, eb, L"Xuất báo cáo",
            hover_.kind == HitKind::BtnExportReport,
            pressed_.kind == HitKind::BtnExportReport,
            7.0f
        );
    }

    // 2. Process Field (<=200 dots) + Draggable Before/After Wipe Divider
    D2D1_RECT_F pf = m.processFieldRect;
    pf.left += slideX;
    pf.right += slideX;
    RenderProcessField(ui, pf, m);

    // 3. Real Before / After Telemetry Table
    {
        D2D1_RECT_F tr = m.telemetryTableRect;
        tr.left += slideX;
        tr.right += slideX;
        draw::FillRoundRect(ui, tr, 10.0f, Theme::HC52_CANVAS_BG);
        draw::DrawRoundRect(ui, tr, 10.0f, Theme::HC52_CANVAS_BORDER, 1.0f);

        const float col0 = tr.left + 10.0f;
        const float col1 = tr.left + (tr.right - tr.left) * 0.48f;
        const float col2 = tr.left + (tr.right - tr.left) * 0.74f;
        const float colR = tr.right - 10.0f;

        // Table Header
        const D2D1_RECT_F th = D2D1::RectF(tr.left, tr.top, tr.right, tr.top + 26.0f);
        DrawTextNoSnap(ui, L"Thông số thật", fmtSmallBold_, D2D1::RectF(col0, th.top, col1, th.bottom), Theme::TEXT_SECONDARY);
        DrawTextNoSnap(ui, L"Trước", fmtSmallBold_, D2D1::RectF(col1, th.top, col2, th.bottom), Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER);
        DrawTextNoSnap(ui, L"Sau", fmtSmallBold_, D2D1::RectF(col2, th.top, colR, th.bottom), Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER);
        draw::DrawLine(ui, tr.left + 8.0f, th.bottom, tr.right - 8.0f, th.bottom, Theme::DIVIDER_SOFT, 1.0f);

        struct MetricRow {
            const wchar_t* name;
            std::wstring beforeVal;
            std::wstring afterVal;
        };

        auto fmtCount = [](bool valid, uint32_t v) -> std::wstring {
            return valid ? std::to_wstring(v) : L"—";
        };
        auto fmtRam = [](const HyperCoreTelemetrySnapshot& s) -> std::wstring {
            if (!s.valid) return L"—";
            return std::to_wstring(s.ramAvailMB) + L" MB";
        };
        auto fmtJitter = [](const HyperCoreTelemetrySnapshot& s) -> std::wstring {
            if (!s.valid || s.schedJitterP50Us < 0.0) return L"—";
            wchar_t b[64]{};
            ::swprintf_s(b, L"%.0f / %.0f µs", s.schedJitterP50Us, (std::max)(0.0, s.schedJitterP99Us));
            return b;
        };
        auto fmtTimer = [](const HyperCoreTelemetrySnapshot& s) -> std::wstring {
            if (!s.valid || s.timerResMs < 0.0) return L"—";
            return FormatDouble2(s.timerResMs, L"ms");
        };
        auto fmtCpu = [](const HyperCoreTelemetrySnapshot& s) -> std::wstring {
            if (!s.valid || s.cpuFreqMHz == 0u) return L"—";
            return std::to_wstring(s.cpuFreqMHz) + L" MHz";
        };
        auto fmtBoot = [](const HyperCoreTelemetrySnapshot& s) -> std::wstring {
            if (!s.valid) return L"—";
            if (s.needsRebootToMeasure) return L"Đo sau khởi động lại";
            return FormatBootSec(s.lastBootDurationMs);
        };

        const std::array<MetricRow, 8> rows = {{
            {L"Tiến trình Windows", fmtCount(beforeTelemetry_.valid, beforeTelemetry_.winProcessCount), fmtCount(afterTelemetry_.valid, afterTelemetry_.winProcessCount)},
            {L"Tiến trình svchost", fmtCount(beforeTelemetry_.valid, beforeTelemetry_.svchostCount), fmtCount(afterTelemetry_.valid, afterTelemetry_.svchostCount)},
            {L"RAM khả dụng",       fmtRam(beforeTelemetry_), fmtRam(afterTelemetry_)},
            {L"Dịch vụ đang chạy",  fmtCount(beforeTelemetry_.valid, beforeTelemetry_.runningServicesCount), fmtCount(afterTelemetry_.valid, afterTelemetry_.runningServicesCount)},
            {L"Độ trễ lập lịch",    fmtJitter(beforeTelemetry_), fmtJitter(afterTelemetry_)},
            {L"Độ phân giải Timer", fmtTimer(beforeTelemetry_), fmtTimer(afterTelemetry_)},
            {L"Xung nhịp CPU",      fmtCpu(beforeTelemetry_), fmtCpu(afterTelemetry_)},
            {L"Thời gian khởi động", fmtBoot(beforeTelemetry_), fmtBoot(afterTelemetry_)},
        }};

        float ry = th.bottom + 3.0f;
        constexpr float rowH = 25.0f;
        for (size_t i = 0; i < rows.size(); ++i) {
            DrawTextNoSnap(ui, rows[i].name, fmtSmall_, D2D1::RectF(col0, ry, col1, ry + rowH), Theme::TEXT_PRIMARY);
            DrawTextNoSnap(ui, rows[i].beforeVal, fmtSmall_, D2D1::RectF(col1, ry, col2, ry + rowH), Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER);
            DrawTextNoSnap(ui, rows[i].afterVal, fmtSmallBold_, D2D1::RectF(col2, ry, colR, ry + rowH), Theme::HC52_STROKE_APPLIED, DWRITE_TEXT_ALIGNMENT_CENTER);
            ry += rowH;
        }
    }

    // 4. Bottom Benchmark / FPS 30s / Export buttons
    {
        D2D1_RECT_F b1 = m.btnRunBenchmarkRect;
        D2D1_RECT_F b2 = m.btnRunFpsRect;
        D2D1_RECT_F b3 = m.btnExportBottomRect;
        b1.left += slideX; b1.right += slideX;
        b2.left += slideX; b2.right += slideX;
        b3.left += slideX; b3.right += slideX;

        draw::DrawSecondaryButton(
            ui, b1, L"Đo trước / sau",
            hover_.kind == HitKind::BtnRunBenchmark,
            pressed_.kind == HitKind::BtnRunBenchmark,
            8.0f
        );

        if (presentMonAvailable_) {
            const std::wstring fpsLbl = afterFps_.available
                ? FormatDouble1(afterFps_.avgFps, L"FPS")
                : L"Đo FPS 30s";
            draw::DrawSecondaryButton(
                ui, b2, fpsLbl,
                hover_.kind == HitKind::BtnRunFps30s,
                pressed_.kind == HitKind::BtnRunFps30s,
                8.0f
            );
        } else {
            draw::FillRoundRect(ui, b2, 8.0f, Theme::HC52_DRAWER_ROW_LOCKED);
            draw::DrawRoundRect(ui, b2, 8.0f, Theme::HC52_CANVAS_BORDER, 1.0f);
            DrawTextNoSnap(ui, L"Cần PresentMon", fmtSmall_, b2, Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_CENTER);
        }

        draw::DrawSecondaryButton(
            ui, b3, L"Xuất báo cáo",
            hover_.kind == HitKind::BtnExportReport,
            pressed_.kind == HitKind::BtnExportReport,
            8.0f
        );
    }

    ui.rt->PopAxisAlignedClip();
}

void HyperCoreSubView::RenderProcessField(const UiResources& ui,
                                          const D2D1_RECT_F& fieldRect,
                                          const LayoutMetrics& m) const {
    (void)m;
    draw::FillRoundRect(ui, fieldRect, 10.0f, Theme::HC52_CANVAS_BG);
    draw::DrawRoundRect(ui, fieldRect, 10.0f, Theme::HC52_CANVAS_BORDER, 1.0f);

    const D2D1_RECT_F topHdr = D2D1::RectF(fieldRect.left + 10.0f, fieldRect.top + 4.0f, fieldRect.right - 10.0f, fieldRect.top + 22.0f);
    const std::wstring leftHdr = beforeTelemetry_.valid
        ? (L"Trước: " + std::to_wstring(beforeTelemetry_.winProcessCount) + L" tiến trình")
        : L"Cánh đồng tiến trình (Chưa đo)";
    const std::wstring rightHdr = afterTelemetry_.valid
        ? (L"Sau: " + std::to_wstring(afterTelemetry_.winProcessCount) + L" tiến trình")
        : L"Kéo vạch để so sánh";

    DrawTextNoSnap(ui, leftHdr, fmtSmallBold_, topHdr, Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING);
    DrawTextNoSnap(ui, rightHdr, fmtSmallBold_, topHdr, Theme::HC52_STROKE_APPLIED, DWRITE_TEXT_ALIGNMENT_TRAILING);

    const D2D1_RECT_F gridR = D2D1::RectF(
        fieldRect.left + 10.0f,
        fieldRect.top + 24.0f,
        fieldRect.right - 10.0f,
        fieldRect.bottom - 8.0f
    );
    const float gw = (std::max)(20.0f, gridR.right - gridR.left);
    const float gh = (std::max)(20.0f, gridR.bottom - gridR.top);
    const float wipeX = gridR.left + gw * wipeRatio_;

    auto dotColorForCat = [](int cat) noexcept -> D2D1_COLOR_F {
        if (cat == 0) return Theme::HC52_DOT_CORE;
        if (cat == 1) return Theme::HC52_DOT_SERVICE;
        return Theme::HC52_DOT_REMOVED;
    };

    const size_t maxDots = 200u;
    constexpr int kCols = 20;
    constexpr int kRows = 10;
    const float cellW = gw / static_cast<float>(kCols);
    const float cellH = gh / static_cast<float>(kRows);

    // Left clip: BEFORE process field
    ui.rt->PushAxisAlignedClip(
        D2D1::RectF(gridR.left, gridR.top, wipeX, gridR.bottom),
        D2D1_ANTIALIAS_MODE_ALIASED
    );
    if (beforeTelemetry_.valid) {
        const size_t count = (std::min)(beforeTelemetry_.processDots.size(), maxDots);
        for (size_t i = 0; i < count; ++i) {
            const int col = static_cast<int>(i) % kCols;
            const int row = static_cast<int>(i) / kCols;
            const float dx = gridR.left + (static_cast<float>(col) + 0.5f) * cellW;
            const float dy = gridR.top + (static_cast<float>(row) + 0.5f) * cellH;
            draw::FillCircle(ui, dx, dy, 2.5f, dotColorForCat(beforeTelemetry_.processDots[i].category));
        }
    }
    ui.rt->PopAxisAlignedClip();

    // Right clip: AFTER process field (with staggered 700ms fade-out for stopped processes!)
    ui.rt->PushAxisAlignedClip(
        D2D1::RectF(wipeX, gridR.top, gridR.right, gridR.bottom),
        D2D1_ANTIALIAS_MODE_ALIASED
    );
    if (beforeTelemetry_.valid && afterTelemetry_.valid) {
        const size_t count = (std::min)(beforeTelemetry_.processDots.size(), maxDots);
        for (size_t i = 0; i < count; ++i) {
            const int col = static_cast<int>(i) % kCols;
            const int row = static_cast<int>(i) / kCols;
            const float dx = gridR.left + (static_cast<float>(col) + 0.5f) * cellW;
            const float dy = gridR.top + (static_cast<float>(row) + 0.5f) * cellH;
            const bool stopped = (i < dotStoppedFlags_.size() && dotStoppedFlags_[i] != 0u);
            if (!stopped) {
                draw::FillCircle(ui, dx, dy, 2.5f, dotColorForCat(beforeTelemetry_.processDots[i].category));
            } else if (dotFadeActive_) {
                const float stagger = (static_cast<float>(i % 20u) / 20.0f) * 0.30f;
                const float localT = (dotFadeElapsed_ - stagger) / (kDotFadeDurSec - 0.30f);
                const float alpha = 1.0f - EaseOutCubic(localT);
                if (alpha > 0.02f) {
                    draw::FillCircle(ui, dx, dy, 2.5f * (0.4f + 0.6f * alpha), Theme::WithAlpha(Theme::HC52_DOT_REMOVED, alpha));
                }
            }
        }
    } else if (afterTelemetry_.valid) {
        const size_t count = (std::min)(afterTelemetry_.processDots.size(), maxDots);
        for (size_t i = 0; i < count; ++i) {
            const int col = static_cast<int>(i) % kCols;
            const int row = static_cast<int>(i) / kCols;
            const float dx = gridR.left + (static_cast<float>(col) + 0.5f) * cellW;
            const float dy = gridR.top + (static_cast<float>(row) + 0.5f) * cellH;
            draw::FillCircle(ui, dx, dy, 2.5f, dotColorForCat(afterTelemetry_.processDots[i].category));
        }
    }
    ui.rt->PopAxisAlignedClip();

    // Vertical draggable wipe divider + grip pill
    draw::DrawLine(ui, wipeX, gridR.top, wipeX, gridR.bottom, Theme::HC52_WIPE_DIVIDER, 2.0f);
    const float midY = (gridR.top + gridR.bottom) * 0.5f;
    const D2D1_RECT_F grip = D2D1::RectF(wipeX - 5.0f, midY - 11.0f, wipeX + 5.0f, midY + 11.0f);
    draw::FillRoundRect(ui, grip, 5.0f, Theme::HC52_DRAWER_BG);
    draw::DrawRoundRect(ui, grip, 5.0f, Theme::HC52_WIPE_DIVIDER, 1.5f);
}

void HyperCoreSubView::RenderBottomBar(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.bottomBarRect;
    draw::FillRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BG);
    draw::DrawRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_CANVAS_BORDER, 1.0f);

    // 1. Time Machine Stacked Layer Plates: Gốc -> HyperCore -> Overdrive
    auto drawPlate = [&](const D2D1_RECT_F& pr,
                         const wchar_t* label,
                         const D2D1_COLOR_F& bg,
                         const D2D1_COLOR_F& bd,
                         bool active) {
        draw::FillRoundRect(ui, pr, 8.0f, active ? bg : Theme::HC52_DRAWER_ROW_LOCKED);
        draw::DrawRoundRect(ui, pr, 8.0f, active ? bd : Theme::HC52_CANVAS_BORDER, active ? 1.4f : 1.0f);
        DrawTextNoSnap(
            ui,
            label,
            active ? fmtSmallBold_ : fmtSmall_,
            pr,
            active ? Theme::TEXT_PRIMARY : Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_CENTER
        );
    };

    drawPlate(m.layerBaseRect, L"Gốc", Theme::HC52_LAYER_BASE_BG, Theme::HC52_LAYER_BASE_BORDER, true);
    draw::DrawLine(
        ui,
        m.layerBaseRect.right + 2.0f, (m.layerBaseRect.top + m.layerBaseRect.bottom) * 0.5f,
        m.layerHcRect.left - 2.0f, (m.layerBaseRect.top + m.layerBaseRect.bottom) * 0.5f,
        Theme::HC52_STROKE_IDLE, 1.4f
    );
    drawPlate(m.layerHcRect, L"HyperCore", Theme::HC52_LAYER_HC_BG, Theme::HC52_LAYER_HC_BORDER, layerStack_.hyperCoreActive);
    draw::DrawLine(
        ui,
        m.layerHcRect.right + 2.0f, (m.layerHcRect.top + m.layerHcRect.bottom) * 0.5f,
        m.layerOdRect.left - 2.0f, (m.layerHcRect.top + m.layerHcRect.bottom) * 0.5f,
        Theme::HC52_STROKE_IDLE, 1.4f
    );
    drawPlate(m.layerOdRect, L"Overdrive", Theme::HC52_LAYER_OD_BG, Theme::HC52_LAYER_OD_BORDER, layerStack_.overdriveActive);

    // 2. Hold-to-Confirm Peel HyperCore & Về gốc 100%
    {
        const float peelProg = (holdKind_ == HoldTargetKind::PeelHyperCore) ? holdProgress_ : 0.0f;
        DrawHoldRing(
            ui,
            m.btnPeelHcRect,
            L"Bóc HyperCore",
            peelProg,
            hover_.kind == HitKind::BtnPeelHyperCore,
            !busy_ && !applying_ && layerStack_.hyperCoreActive,
            false
        );

        const float allProg = (holdKind_ == HoldTargetKind::RestoreAllOriginal) ? holdProgress_ : 0.0f;
        DrawHoldRing(
            ui,
            m.btnRestoreAllRect,
            L"Về gốc 100%",
            allProg,
            hover_.kind == HitKind::BtnRestoreAllOriginal,
            !busy_ && !applying_ && (layerStack_.hyperCoreActive || layerStack_.hasOriginalBackup),
            true
        );
    }

    // 3. Default-ON VSS Checkbox Toggle (hidden while actively applying)
    if (!applying_ && m.vssToggleRect.right - m.vssToggleRect.left >= 70.0f) {
        const D2D1_RECT_F& vr = m.vssToggleRect;
        const float vcy = (vr.top + vr.bottom) * 0.5f;
        const D2D1_RECT_F box = D2D1::RectF(vr.left + 2.0f, vcy - 7.5f, vr.left + 17.0f, vcy + 7.5f);
        draw::FillRoundRect(ui, box, 4.0f, autoCreateVss_ ? Theme::HC52_STROKE_APPLIED : Theme::HC52_DRAWER_BG);
        draw::DrawRoundRect(ui, box, 4.0f, autoCreateVss_ ? Theme::HC52_STROKE_APPLIED : Theme::HC52_STROKE_IDLE, 1.2f);
        if (autoCreateVss_) {
            draw::DrawLine(ui, box.left + 3.2f, vcy + 0.3f, box.left + 6.2f, vcy + 3.3f, Theme::TEXT_ON_ACCENT, 1.7f);
            draw::DrawLine(ui, box.left + 6.2f, vcy + 3.3f, box.right - 3.0f, vcy - 3.0f, Theme::TEXT_ON_ACCENT, 1.7f);
        }
        DrawTextNoSnap(
            ui,
            L"Tự tạo điểm khôi phục",
            fmtSmall_,
            D2D1::RectF(box.right + 7.0f, vr.top, vr.right, vr.bottom),
            Theme::TEXT_PRIMARY
        );
    }

    // 4. Primary Apply Plan button / Live Step + Safe Cancel button
    if (applying_) {
        draw::FillRoundRect(ui, m.btnApplyRect, Theme::RADIUS_PRIMARY_BTN, Theme::HC52_CHIP_ACTIVE_BG);
        draw::DrawRoundRect(ui, m.btnApplyRect, Theme::RADIUS_PRIMARY_BTN, Theme::HC52_CHIP_ACTIVE_BORDER, 1.0f);
        const std::wstring stepTxt =
            L"Đang áp " + std::to_wstring(applyProgress_.stepIndex) + L"/" +
            std::to_wstring((std::max)(1, applyProgress_.totalSteps)) + L"...";
        DrawTextNoSnap(ui, stepTxt, fmtBodyBold_, m.btnApplyRect, Theme::HC52_CHIP_ACTIVE_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER);

        draw::DrawSecondaryButton(
            ui,
            m.btnCancelRect,
            L"Hủy",
            hover_.kind == HitKind::BtnCancelApply,
            pressed_.kind == HitKind::BtnCancelApply,
            Theme::RADIUS_PRIMARY_BTN
        );
    } else {
        const bool canApply = (!busy_ && draftSummary_.changeCount > 0);
        if (canApply) {
            const bool hov = (hover_.kind == HitKind::BtnApplyPlan);
            FillGradRoundRect(
                ui,
                hov ? brApplyPrimaryHover_ : brApplyPrimary_,
                m.btnApplyRect,
                Theme::RADIUS_PRIMARY_BTN,
                Theme::ACCENT_PRIMARY
            );
            const std::wstring lbl = L"Áp dụng kế hoạch (" + std::to_wstring(draftSummary_.changeCount) + L")";
            DrawTextNoSnap(ui, lbl, fmtBodyBold_, m.btnApplyRect, Theme::TEXT_ON_ACCENT, DWRITE_TEXT_ALIGNMENT_CENTER);
        } else {
            draw::FillRoundRect(ui, m.btnApplyRect, Theme::RADIUS_PRIMARY_BTN, Theme::HC52_DRAWER_ROW_LOCKED);
            draw::DrawRoundRect(ui, m.btnApplyRect, Theme::RADIUS_PRIMARY_BTN, Theme::HC52_CANVAS_BORDER, 1.0f);
            DrawTextNoSnap(ui, L"Áp dụng kế hoạch", fmtBodyBold_, m.btnApplyRect, Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
}

void HyperCoreSubView::DrawArcSegment(const UiResources& ui,
                                      float cx,
                                      float cy,
                                      float radius,
                                      float startDeg,
                                      float sweepDeg,
                                      const D2D1_COLOR_F& color,
                                      float strokeW,
                                      ID2D1StrokeStyle* style) const noexcept {
    if (!ui.rt || !ui.brush || radius <= 0.5f || std::fabs(sweepDeg) < 0.5f) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(eff);

    const int segs = (std::clamp)(static_cast<int>(std::ceil(std::fabs(sweepDeg) / 10.0f)), 4, 36);
    float prevRad = startDeg * (kPi / 180.0f);
    D2D1_POINT_2F prevPt = D2D1::Point2F(cx + std::cos(prevRad) * radius, cy + std::sin(prevRad) * radius);
    for (int s = 1; s <= segs; ++s) {
        const float deg = startDeg + sweepDeg * (static_cast<float>(s) / static_cast<float>(segs));
        const float rad = deg * (kPi / 180.0f);
        const D2D1_POINT_2F curPt = D2D1::Point2F(cx + std::cos(rad) * radius, cy + std::sin(rad) * radius);
        ui.rt->DrawLine(prevPt, curPt, ui.brush, strokeW, style);
        prevPt = curPt;
    }
}

void HyperCoreSubView::DrawHoldRing(const UiResources& ui,
                                    const D2D1_RECT_F& rect,
                                    const wchar_t* label,
                                    float progress01,
                                    bool hovered,
                                    bool enabled,
                                    bool isDanger) const noexcept {
    const D2D1_COLOR_F accent = isDanger ? Theme::HC52_RISK_ACCENT : Theme::HC52_STROKE_APPLIED;
    const D2D1_COLOR_F bg = !enabled
        ? Theme::HC52_DRAWER_ROW_LOCKED
        : (hovered ? (isDanger ? Theme::HC52_RISK_BG : Theme::HC52_CHIP_ACTIVE_BG) : Theme::HC52_DRAWER_BG);
    const D2D1_COLOR_F bd = !enabled
        ? Theme::HC52_CANVAS_BORDER
        : (hovered ? accent : (isDanger ? Theme::HC52_RISK_BORDER : Theme::HC52_CANVAS_BORDER));

    draw::FillRoundRect(ui, rect, 8.0f, bg);
    draw::DrawRoundRect(ui, rect, 8.0f, bd, 1.1f);

    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float ringCx = rect.left + 13.0f;
    constexpr float ringR = 6.5f;

    draw::DrawCircle(ui, ringCx, cy, ringR, enabled ? Theme::HC52_HOLD_TRACK : Theme::HC52_CANVAS_BORDER, 2.0f);
    if (progress01 > 0.005f) {
        DrawArcSegment(ui, ringCx, cy, ringR, -90.0f, 360.0f * (std::clamp)(progress01, 0.0f, 1.0f), accent, 2.2f, solidRoundStroke_);
    } else if (enabled) {
        draw::FillCircle(ui, ringCx, cy, 2.0f, accent);
    }

    DrawTextNoSnap(
        ui,
        label,
        fmtSmallBold_,
        D2D1::RectF(rect.left + 23.0f, rect.top, rect.right - 4.0f, rect.bottom),
        enabled ? (isDanger ? Theme::HC52_RISK_ACCENT : Theme::TEXT_PRIMARY) : Theme::TEXT_MUTED,
        DWRITE_TEXT_ALIGNMENT_CENTER
    );
}

void HyperCoreSubView::DrawItemStateGlyph(const UiResources& ui,
                                          float cx,
                                          float cy,
                                          HyperCoreItemLiveState state,
                                          bool draftDiff,
                                          bool locked) const noexcept {
    constexpr float r = 7.5f;
    if (locked) {
        draw::DrawCircle(ui, cx, cy, r, Theme::HC52_STROKE_INAPPLICABLE, 1.2f);
        draw::DrawLine(ui, cx - 3.5f, cy, cx + 3.5f, cy, Theme::HC52_STROKE_INAPPLICABLE, 1.2f);
        return;
    }

    if (state == HyperCoreItemLiveState::Applied) {
        draw::FillCircle(ui, cx, cy, r, Theme::HC52_STROKE_APPLIED);
        draw::DrawLine(ui, cx - 3.2f, cy + 0.2f, cx - 0.8f, cy + 2.8f, Theme::TEXT_ON_ACCENT, 1.7f);
        draw::DrawLine(ui, cx - 0.8f, cy + 2.8f, cx + 3.6f, cy - 2.6f, Theme::TEXT_ON_ACCENT, 1.7f);
    } else if (state == HyperCoreItemLiveState::Partial) {
        draw::DrawCircle(ui, cx, cy, r, Theme::HC52_STROKE_APPLIED, 1.6f);
        DrawArcSegment(ui, cx, cy, r - 2.0f, -90.0f, 180.0f, Theme::HC52_STROKE_APPLIED, 3.0f, solidRoundStroke_);
    } else if (state == HyperCoreItemLiveState::Drifted) {
        draw::DrawCircle(ui, cx, cy, r, Theme::HC52_WARN_DOT, 1.8f);
        draw::FillCircle(ui, cx, cy, 2.6f, Theme::HC52_WARN_DOT);
    } else {
        draw::DrawCircle(ui, cx, cy, r, Theme::HC52_STROKE_IDLE, 1.6f);
    }

    if (draftDiff) {
        const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, Theme::HC52_STROKE_DRAFT);
        if (eff.a > 0.001f) {
            ui.brush->SetColor(eff);
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r + 3.2f, r + 3.2f), ui.brush, 1.5f, dashedStroke_);
        }
    }
}

void HyperCoreSubView::DrawTextNoSnap(const UiResources& ui,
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

bool HyperCoreSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    const LayoutMetrics m = ComputeLayout(bounds);

    if (draggingSlider_) {
        const float span = (std::max)(1.0f, m.sliderTrackRect.right - m.sliderTrackRect.left);
        const float norm = (std::clamp)((x - m.sliderTrackRect.left) / span, 0.0f, 1.0f);
        sliderVisualPos_ = norm * 3.0f;
        const HyperCoreLevel snapped = SnapIndexToLevel(SliderSnapFromX(x, m));
        if (snapped != currentLevel_) {
            currentLevel_ = snapped;
            activePreset_ = HyperCorePreset::None;
            HyperCoreOrchestrator::ApplyLevelToDraft(items_, snapped);
            RecomputeZonesAndSummary();
            if (callbacks_.onDraftChanged) {
                callbacks_.onDraftChanged(items_);
            }
        }
        return true;
    }

    if (draggingWipe_) {
        const float gw = (std::max)(20.0f, (m.processFieldRect.right - 10.0f) - (m.processFieldRect.left + 10.0f));
        wipeRatio_ = (std::clamp)((x - (m.processFieldRect.left + 10.0f)) / gw, 0.08f, 0.92f);
        return true;
    }

    if (draggingScrollbar_ && m.drawerMaxScroll > 0.5f) {
        const float trH = m.drawerScrollTrack.bottom - m.drawerScrollTrack.top;
        const float thH = m.drawerScrollThumb.bottom - m.drawerScrollThumb.top;
        const float travel = (std::max)(1.0f, trH - thH);
        const float topY = (std::clamp)(y - dragGrabOffsetY_, m.drawerScrollTrack.top, m.drawerScrollTrack.top + travel);
        const float desired = ((topY - m.drawerScrollTrack.top) / travel) * m.drawerMaxScroll;
        ActiveRightScroll().SetMaxScroll(m.drawerMaxScroll);
        ActiveRightScroll().SetDragTarget(desired);
        return true;
    }

    const HitTarget prev = hover_;
    hover_ = draw::PointInRect(x, y, bounds) ? HitTest(x, y, m) : HitTarget{};

    // Cancel mouse hold if pointer moved off hold target
    if (holdActive_ && !holdFromKeyboard_) {
        const bool stillOver =
            (holdKind_ == HoldTargetKind::RiskyItemRow && hover_.kind == HitKind::DrawerRowHoldBtn && hover_.index == holdItemIndex_) ||
            (holdKind_ == HoldTargetKind::PeelHyperCore && hover_.kind == HitKind::BtnPeelHyperCore) ||
            (holdKind_ == HoldTargetKind::RestoreAllOriginal && hover_.kind == HitKind::BtnRestoreAllOriginal);
        if (!stillOver) {
            CancelHold();
        }
    }

    return hover_ != prev;
}

bool HyperCoreSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    pressed_ = {};
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitTarget h = HitTest(x, y, m);
    hover_ = h;
    pressed_ = h;

    if (h.kind == HitKind::SliderTrack || h.kind == HitKind::SliderSnap) {
        draggingSlider_ = true;
        sliderAnimating_ = false;
        const float span = (std::max)(1.0f, m.sliderTrackRect.right - m.sliderTrackRect.left);
        sliderVisualPos_ = (std::clamp)((x - m.sliderTrackRect.left) / span, 0.0f, 1.0f) * 3.0f;
        const HyperCoreLevel snapped = SnapIndexToLevel(SliderSnapFromX(x, m));
        if (snapped != currentLevel_) {
            currentLevel_ = snapped;
            activePreset_ = HyperCorePreset::None;
            HyperCoreOrchestrator::ApplyLevelToDraft(items_, snapped);
            RecomputeZonesAndSummary();
            if (callbacks_.onDraftChanged) {
                callbacks_.onDraftChanged(items_);
            }
        }
        return true;
    }

    if (h.kind == HitKind::WipeDivider) {
        draggingWipe_ = true;
        const float gw = (std::max)(20.0f, (m.processFieldRect.right - 10.0f) - (m.processFieldRect.left + 10.0f));
        wipeRatio_ = (std::clamp)((x - (m.processFieldRect.left + 10.0f)) / gw, 0.08f, 0.92f);
        return true;
    }

    if (h.kind == HitKind::DrawerScrollbarThumb) {
        draggingScrollbar_ = true;
        dragGrabOffsetY_ = y - m.drawerScrollThumb.top;
        return true;
    }

    if (h.kind == HitKind::DrawerScrollbarTrack && m.drawerMaxScroll > 0.5f) {
        const float trH = m.drawerScrollTrack.bottom - m.drawerScrollTrack.top;
        const float thH = m.drawerScrollThumb.bottom - m.drawerScrollThumb.top;
        const float travel = (std::max)(1.0f, trH - thH);
        const float topY = (std::clamp)(y - thH * 0.5f, m.drawerScrollTrack.top, m.drawerScrollTrack.top + travel);
        ActiveRightScroll().SetMaxScroll(m.drawerMaxScroll);
        ActiveRightScroll().SetDragTarget(((topY - m.drawerScrollTrack.top) / travel) * m.drawerMaxScroll);
        draggingScrollbar_ = true;
        dragGrabOffsetY_ = thH * 0.5f;
        return true;
    }

    // Inline 900ms Hold-to-Confirm targets (NO popup dialog!)
    if (h.kind == HitKind::DrawerRowHoldBtn && h.index >= 0 && static_cast<size_t>(h.index) < items_.size()) {
        const auto& item = items_[static_cast<size_t>(h.index)];
        if (item.draftSelected) {
            // Unselecting a risky item from draft does not need hold!
            ToggleItemInDraft(h.index);
            return true;
        }
        StartHold(HoldTargetKind::RiskyItemRow, h.index, false);
        return true;
    }
    if (h.kind == HitKind::BtnPeelHyperCore) {
        StartHold(HoldTargetKind::PeelHyperCore, -1, false);
        return true;
    }
    if (h.kind == HitKind::BtnRestoreAllOriginal) {
        StartHold(HoldTargetKind::RestoreAllOriginal, -1, false);
        return true;
    }

    return h.kind != HitKind::None;
}

bool HyperCoreSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    const LayoutMetrics m = ComputeLayout(bounds);

    if (draggingSlider_) {
        draggingSlider_ = false;
        const int snapIdx = SliderSnapFromX(x, m);
        ApplySliderLevel(SnapIndexToLevel(snapIdx), true);
        pressed_ = {};
        return true;
    }

    if (draggingWipe_) {
        draggingWipe_ = false;
        pressed_ = {};
        return true;
    }

    if (draggingScrollbar_) {
        draggingScrollbar_ = false;
        pressed_ = {};
        return true;
    }

    if (holdActive_ && !holdFromKeyboard_) {
        CancelHold();
        pressed_ = {};
        return true;
    }

    const HitTarget wasPressed = pressed_;
    pressed_ = {};
    if (wasPressed.kind == HitKind::None) {
        return false;
    }

    const HitTarget nowHit = HitTest(x, y, m);
    if (nowHit != wasPressed) {
        return true;
    }

    switch (wasPressed.kind) {
    case HitKind::PresetChip:
        if (wasPressed.index >= 0 && wasPressed.index < 4) {
            ApplyPurposePreset(static_cast<HyperCorePreset>(wasPressed.index + 1));
        }
        break;
    case HitKind::BtnRescan:
        StartOnboardingScanAnimation();
        if (callbacks_.onRescanMachine) {
            callbacks_.onRescanMachine();
        }
        break;
    case HitKind::BtnToggleResults:
        SwitchRightMode(
            (rightMode_ == RightPaneMode::ZoneDetail)
                ? RightPaneMode::ResultsAndTelemetry
                : RightPaneMode::ZoneDetail,
            true
        );
        break;
    case HitKind::BtnUseRecommendation:
        if (recommendedPreset_ != HyperCorePreset::None) {
            ApplyPurposePreset(recommendedPreset_);
        }
        break;
    case HitKind::AlertPrimaryBtn:
        if (vssFailedPromptOpen_) {
            vssFailedPromptOpen_ = false;
            if (callbacks_.onContinueApplyWithoutVss) {
                callbacks_.onContinueApplyWithoutVss(items_);
            }
        } else if (healthGate_.needsAttention) {
            if (callbacks_.onPeelHyperCore) {
                callbacks_.onPeelHyperCore();
            }
        } else if (!drift_.driftedItemIds.empty()) {
            if (callbacks_.onReapplyDrifted) {
                callbacks_.onReapplyDrifted();
            }
        }
        break;
    case HitKind::AlertSecondaryBtn:
        if (vssFailedPromptOpen_) {
            vssFailedPromptOpen_ = false;
            vssFailedReason_.clear();
        }
        break;
    case HitKind::MapNode:
        if (wasPressed.index >= 0 && wasPressed.index < static_cast<int>(kHyperCoreZoneCount)) {
            focusedZoneIdx_ = wasPressed.index;
            SelectZone(static_cast<HyperCoreZoneId>(wasPressed.index), true);
        }
        break;
    case HitKind::DrawerRow:
        if (!busy_ && wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < items_.size()) {
            const auto& item = items_[static_cast<size_t>(wasPressed.index)];
            if (item.locked || !item.applicable) {
                if (callbacks_.onLockedNotice && !item.lockReason.empty()) {
                    callbacks_.onLockedNotice(item.lockReason);
                }
            } else if (item.risk != HyperCoreRisk::Risky || item.draftSelected) {
                ToggleItemInDraft(wasPressed.index);
            }
        }
        break;
    case HitKind::DrawerBiosRebootBtn:
        if (callbacks_.onRebootToBios) {
            callbacks_.onRebootToBios();
        }
        break;
    case HitKind::DrawerBackToDetailBtn:
        SwitchRightMode(RightPaneMode::ZoneDetail, true);
        break;
    case HitKind::BtnRunBenchmark:
        if (callbacks_.onRunBenchmark) {
            callbacks_.onRunBenchmark();
        }
        break;
    case HitKind::BtnRunFps30s:
        if (presentMonAvailable_ && callbacks_.onRunFpsBenchmark) {
            callbacks_.onRunFpsBenchmark();
        }
        break;
    case HitKind::BtnExportReport:
        if (callbacks_.onExportReport) {
            callbacks_.onExportReport();
        }
        break;
    case HitKind::BtnRestartNow:
        if (callbacks_.onRestartNow) {
            callbacks_.onRestartNow();
        }
        break;
    case HitKind::VssAutoToggle:
        autoCreateVss_ = !autoCreateVss_;
        break;
    case HitKind::BtnApplyPlan:
        if (!busy_ && draftSummary_.changeCount > 0 && callbacks_.onApplyPlan) {
            zoneCompletedInApply_.fill(false);
            callbacks_.onApplyPlan(items_, autoCreateVss_);
        }
        break;
    case HitKind::BtnCancelApply:
        if (applying_ && callbacks_.onCancelApply) {
            callbacks_.onCancelApply();
        }
        break;
    default:
        break;
    }

    return true;
}

bool HyperCoreSubView::OnMouseWheel(float delta, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    const LayoutMetrics m = ComputeLayout(bounds);
    auto& sc = ActiveRightScroll();
    sc.SetMaxScroll(m.drawerMaxScroll);
    if (m.drawerMaxScroll <= 0.5f) {
        return false;
    }
    const float notches = (std::fabs(delta) > 20.0f) ? (delta / 120.0f) : delta;
    sc.OnWheelNotches(notches);
    return true;
}

bool HyperCoreSubView::OnKeyDown(WPARAM vk) {
    if (busy_) {
        return false;
    }

    if (vk == VK_TAB) {
        const bool shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (focusedZoneIdx_ < 0) {
            focusedZoneIdx_ = static_cast<int>(selectedZone_);
        } else {
            focusedZoneIdx_ = shift
                ? ((focusedZoneIdx_ + static_cast<int>(kHyperCoreZoneCount) - 1) % static_cast<int>(kHyperCoreZoneCount))
                : ((focusedZoneIdx_ + 1) % static_cast<int>(kHyperCoreZoneCount));
        }
        focusedRowIdx_ = -1;
        return true;
    }

    if (vk == VK_ESCAPE) {
        if (holdActive_) {
            CancelHold();
            return true;
        }
        if (focusedRowIdx_ >= 0) {
            focusedRowIdx_ = -1;
            return true;
        }
        if (focusedZoneIdx_ >= 0) {
            focusedZoneIdx_ = -1;
            return true;
        }
        if (rightMode_ == RightPaneMode::ResultsAndTelemetry) {
            SwitchRightMode(RightPaneMode::ZoneDetail, true);
            return true;
        }
        return false;
    }

    if (vk == VK_LEFT || vk == VK_RIGHT) {
        const int cur = (currentLevel_ == HyperCoreLevel::Custom)
            ? static_cast<int>(std::lround(sliderVisualPos_))
            : LevelToSnapIndex(currentLevel_);
        const int next = (std::clamp)(cur + ((vk == VK_RIGHT) ? 1 : -1), 0, 3);
        ApplySliderLevel(SnapIndexToLevel(next), true);
        return true;
    }

    if (vk == VK_DOWN || vk == VK_UP) {
        if (rightMode_ == RightPaneMode::ZoneDetail && !selectedZoneItemIndices_.empty()) {
            const int count = static_cast<int>(selectedZoneItemIndices_.size());
            if (focusedRowIdx_ < 0) {
                focusedRowIdx_ = 0;
            } else {
                focusedRowIdx_ = (std::clamp)(focusedRowIdx_ + ((vk == VK_DOWN) ? 1 : -1), 0, count - 1);
            }
            return true;
        }
    }

    if (vk == VK_RETURN) {
        if (focusedRowIdx_ >= 0 && static_cast<size_t>(focusedRowIdx_) < selectedZoneItemIndices_.size()) {
            const int itemIdx = selectedZoneItemIndices_[static_cast<size_t>(focusedRowIdx_)];
            if (itemIdx >= 0 && static_cast<size_t>(itemIdx) < items_.size()) {
                const auto& item = items_[static_cast<size_t>(itemIdx)];
                if (!item.applicable || item.locked) {
                    return true;
                }
                if (item.risk == HyperCoreRisk::Risky && !item.draftSelected) {
                    if (!holdActive_) {
                        StartHold(HoldTargetKind::RiskyItemRow, itemIdx, true);
                    }
                    return true;
                }
                ToggleItemInDraft(itemIdx);
                return true;
            }
        }
        if (focusedZoneIdx_ >= 0 && focusedZoneIdx_ < static_cast<int>(kHyperCoreZoneCount)) {
            SelectZone(static_cast<HyperCoreZoneId>(focusedZoneIdx_), true);
            return true;
        }
    }

    return false;
}

bool HyperCoreSubView::OnKeyUp(WPARAM vk) {
    if (vk == VK_RETURN && holdActive_ && holdFromKeyboard_) {
        CancelHold();
        return true;
    }
    return false;
}

void HyperCoreSubView::OnDeactivate() {
    hover_ = {};
    pressed_ = {};
    draggingSlider_ = false;
    draggingWipe_ = false;
    draggingScrollbar_ = false;
    CancelHold();
    holdProgress_ = 0.0f;
    holdKind_ = HoldTargetKind::None;
    holdItemIndex_ = -1;
    detailScroll_.JumpTo(detailScroll_.CurrentY());
    resultsScroll_.JumpTo(resultsScroll_.CurrentY());
}

void HyperCoreSubView::OnDiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

bool HyperCoreSubView::WantsHandCursor() const noexcept {
    switch (hover_.kind) {
    case HitKind::SliderTrack:
    case HitKind::SliderSnap:
    case HitKind::PresetChip:
    case HitKind::BtnRescan:
    case HitKind::BtnToggleResults:
    case HitKind::BtnUseRecommendation:
    case HitKind::AlertPrimaryBtn:
    case HitKind::AlertSecondaryBtn:
    case HitKind::MapNode:
    case HitKind::DrawerRow:
    case HitKind::DrawerRowHoldBtn:
    case HitKind::DrawerBiosRebootBtn:
    case HitKind::DrawerBackToDetailBtn:
    case HitKind::WipeDivider:
    case HitKind::BtnRunBenchmark:
    case HitKind::BtnRunFps30s:
    case HitKind::BtnExportReport:
    case HitKind::BtnRestartNow:
    case HitKind::DrawerScrollbarThumb:
    case HitKind::DrawerScrollbarTrack:
    case HitKind::BtnPeelHyperCore:
    case HitKind::BtnRestoreAllOriginal:
    case HitKind::VssAutoToggle:
    case HitKind::BtnApplyPlan:
    case HitKind::BtnCancelApply:
        return true;
    default:
        return draggingSlider_ || draggingWipe_ || draggingScrollbar_;
    }
}

UiCursor HyperCoreSubView::GetDesiredCursor() const noexcept {
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

bool HyperCoreSubView::UpdateAnimation(float dtSeconds) {
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    bool any = false;

    if (detailScroll_.Update(dt)) {
        any = true;
    }
    if (resultsScroll_.Update(dt)) {
        any = true;
    }

    if (onboardingAnimActive_) {
        onboardingElapsed_ += dt;
        if (onboardingElapsed_ >= kOnboardingDurSec) {
            onboardingElapsed_ = kOnboardingDurSec;
            onboardingAnimActive_ = false;
        }
        any = true;
    }

    if (sliderAnimating_) {
        sliderAnimElapsed_ += dt;
        const float t = sliderAnimElapsed_ / kSliderSnapDurSec;
        if (t >= 1.0f) {
            sliderVisualPos_ = sliderAnimTarget_;
            sliderAnimating_ = false;
        } else {
            sliderVisualPos_ = sliderAnimStart_ + (sliderAnimTarget_ - sliderAnimStart_) * EaseOutCubic(t);
        }
        any = true;
    }

    if (drawerSlideActive_) {
        drawerSlideElapsed_ += dt;
        if (drawerSlideElapsed_ >= kDrawerSlideDurSec) {
            drawerSlideElapsed_ = kDrawerSlideDurSec;
            drawerSlideActive_ = false;
        }
        any = true;
    }

    if (applyStepAnimActive_) {
        applyStepElapsed_ += dt;
        if (applyStepElapsed_ >= kApplyStepDurSec) {
            applyStepElapsed_ = kApplyStepDurSec;
            applyStepAnimActive_ = false;
        }
        any = true;
    }

    if (dotFadeActive_) {
        dotFadeElapsed_ += dt;
        if (dotFadeElapsed_ >= kDotFadeDurSec) {
            dotFadeElapsed_ = kDotFadeDurSec;
            dotFadeActive_ = false;
        }
        any = true;
    }

    // Inline 900ms Hold-to-Confirm progress + live key/mouse guard so it NEVER sticks!
    if (holdActive_) {
        const bool stillHeld = holdFromKeyboard_
            ? ((::GetAsyncKeyState(VK_RETURN) & 0x8000) != 0)
            : ((::GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
        if (!stillHeld) {
            CancelHold();
        } else {
            holdProgress_ += dt / kHoldConfirmDurSec;
            if (holdProgress_ >= 1.0f) {
                ConfirmHoldAction();
            }
            any = true;
        }
    }
    if (!holdActive_ && holdProgress_ > 0.0f) {
        holdProgress_ -= dt / kHoldReleaseDurSec;
        if (holdProgress_ <= 0.0f) {
            holdProgress_ = 0.0f;
            holdKind_ = HoldTargetKind::None;
            holdItemIndex_ = -1;
        }
        any = true;
    }

    return any;
}

bool HyperCoreSubView::NeedsAnimation() const noexcept {
    return onboardingAnimActive_ ||
           sliderAnimating_ ||
           drawerSlideActive_ ||
           applyStepAnimActive_ ||
           dotFadeActive_ ||
           holdActive_ ||
           (holdProgress_ > 0.001f) ||
           detailScroll_.IsAnimating() ||
           resultsScroll_.IsAnimating();
}

} // namespace volt
