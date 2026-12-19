#include "views/SplashView.h"

#include "core/AppBrand.h"
#include "ui/BrandAssets.h"

#include <dwrite_1.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>

namespace volt {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr std::wstring_view kPhase1BootStatus = L"Khởi tạo lõi Direct2D & nhận diện phần cứng...";
constexpr std::wstring_view kMsCheckingStatus = L"Đang kiểm tra thành phần Microsoft trong deps\\microsoft\\...";

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

template <typename T>
struct ComGuard {
    T* ptr = nullptr;
    ~ComGuard() noexcept {
        if (ptr) {
            ptr->Release();
        }
    }
    ComGuard() noexcept = default;
    ComGuard(const ComGuard&) = delete;
    ComGuard& operator=(const ComGuard&) = delete;
};

ID2D1LinearGradientBrush* CreateTwoStopGrad(ID2D1RenderTarget* rt,
                                            const D2D1_COLOR_F& c0,
                                            const D2D1_COLOR_F& c1,
                                            bool horizontal) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {{0.0f, c0}, {1.0f, c1}};
    ComGuard<ID2D1GradientStopCollection> sc;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &sc.ptr)) || !sc.ptr) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const auto props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        horizontal ? D2D1::Point2F(1.0f, 0.0f) : D2D1::Point2F(0.0f, 1.0f));
    if (FAILED(rt->CreateLinearGradientBrush(props, sc.ptr, &br))) {
        return nullptr;
    }
    return br;
}

ID2D1LinearGradientBrush* CreateThreeStopHorizGrad(ID2D1RenderTarget* rt,
                                                   const D2D1_COLOR_F& c0,
                                                   const D2D1_COLOR_F& c1,
                                                   const D2D1_COLOR_F& c2) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[3] = {{0.0f, c0}, {0.5f, c1}, {1.0f, c2}};
    ComGuard<ID2D1GradientStopCollection> sc;
    if (FAILED(rt->CreateGradientStopCollection(stops, 3, &sc.ptr)) || !sc.ptr) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const auto props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(1.0f, 0.0f));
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
    ComGuard<ID2D1GradientStopCollection> sc;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &sc.ptr)) || !sc.ptr) {
        return nullptr;
    }
    ID2D1RadialGradientBrush* br = nullptr;
    const auto props = D2D1::RadialGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(0.0f, 0.0f),
        280.0f,
        280.0f);
    if (FAILED(rt->CreateRadialGradientBrush(props, sc.ptr, &br))) {
        return nullptr;
    }
    return br;
}

ID2D1PathGeometry* BuildCenteredArcGeometry(ID2D1Factory* factory,
                                            float radius,
                                            float sweepDeg) noexcept {
    if (!factory || radius <= 0.0f || sweepDeg <= 0.0f) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ComGuard<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) {
        geo->Release();
        return nullptr;
    }

    const float rad = sweepDeg * (kPi / 180.0f);
    const D2D1_POINT_2F startPt = D2D1::Point2F(radius, 0.0f);
    const D2D1_POINT_2F endPt = D2D1::Point2F(radius * std::cos(rad), radius * std::sin(rad));

    sink.ptr->BeginFigure(startPt, D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddArc(D2D1::ArcSegment(
        endPt,
        D2D1::SizeF(radius, radius),
        0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,
        (sweepDeg >= 180.0f) ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

IDWriteTextFormat* CreateTextFmt(IDWriteFactory* dw,
                                 float size,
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
        size,
        L"vi-VN",
        &fmt);
    if (FAILED(hr) || !fmt) {
        hr = dw->CreateTextFormat(
            Theme::FONT_FAMILY_FALLBACK,
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            size,
            L"vi-VN",
            &fmt);
    }
    return SUCCEEDED(hr) ? fmt : nullptr;
}

float MeasureWidthOnce(IDWriteFactory* dw,
                       IDWriteTextFormat* fmt,
                       std::wstring_view text,
                       float fallback) noexcept {
    if (!dw || !fmt || text.empty()) {
        return fallback;
    }
    ComGuard<IDWriteTextLayout> layout;
    if (FAILED(dw->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()),
                                    fmt, 600.0f, 80.0f, &layout.ptr)) ||
        !layout.ptr) {
        return fallback;
    }
    DWRITE_TEXT_METRICS m{};
    if (SUCCEEDED(layout.ptr->GetMetrics(&m)) && m.width > 1.0f) {
        return std::ceil(m.width);
    }
    return fallback;
}

std::wstring FormatSpeedSuffix(double speedMBps) {
    wchar_t buf[32] = {};
    std::swprintf(buf, 32, L" • %.1f MB/s", speedMBps);
    return std::wstring(buf);
}

std::wstring FormatMsDownloadStatus(const MicrosoftBootstrapProgress& ms) {
    const std::wstring pkg = ms.currentPackageName.empty()
        ? std::wstring(L"thành phần Microsoft")
        : ms.currentPackageName;
    std::wstring line = L"Đang tải ngầm " + pkg;

    const bool hasBytes = (ms.downloadedBytes > 0u);
    const bool hasSpeed = (ms.speedMBps > 0.05);
    const bool hasEta = (ms.etaSeconds >= 0);
    if (!hasBytes && !hasSpeed && !hasEta) {
        line += L"...";
        return line;
    }

    std::wstring details;
    bool needSep = false;
    if (hasBytes) {
        const double dlMB = static_cast<double>(ms.downloadedBytes) / (1024.0 * 1024.0);
        wchar_t buf[64] = {};
        if (ms.totalBytes > 0u) {
            const double totMB = static_cast<double>(ms.totalBytes) / (1024.0 * 1024.0);
            std::swprintf(buf, 64, L"%.1f / %.1f MB", dlMB, totMB);
        } else {
            std::swprintf(buf, 64, L"%.1f MB", dlMB);
        }
        details += buf;
        needSep = true;
    }
    if (hasSpeed) {
        if (needSep) {
            details += L" • ";
        }
        wchar_t buf[32] = {};
        std::swprintf(buf, 32, L"%.1f MB/s", ms.speedMBps);
        details += buf;
        needSep = true;
    }
    if (hasEta) {
        if (needSep) {
            details += L" • ";
        }
        details += L"còn ~" + std::to_wstring(ms.etaSeconds) + L"s";
    }

    line += L" (";
    line += details;
    line += L")...";
    return line;
}

} // namespace

SplashView::SplashView() {
    StartBootSequence();
}

SplashView::~SplashView() {
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

void SplashView::StartBootSequence() noexcept {
    bootElapsedSec_ = 0.0f;
    displayProgress_ = 0.0f;
    hardwareReady_ = false;
    authCheckReady_ = false;
    animating_ = true;
    progressMode_ = ProgressMode::OfflineBundle;
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
    pillWidthsDirty_ = true;

    try {
        cachedSinglePillText_.clear();

        bundleProgress_ = BundleInstallProgress{};
        bundleProgress_.phase = BundlePhase::Scanning;
        bundleProgress_.hadBundleDir = false;
        bundleProgress_.doneAndCleanedUp = false;
        bundleProgress_.statusText = std::wstring(L"Đang khởi tạo ") + kAppFullTitle + L"...";

        msProgress_ = MicrosoftBootstrapProgress{};
        msProgress_.currentPhase = MsBootstrapPhase::Checking;
        msProgress_.totalCount = 6;
        msProgress_.statusText = std::wstring(kMsCheckingStatus);
        msProgress_.packages = {
            {"ms_vcredist_x64",          L"VC++ x64",  L"Microsoft Visual C++ 2015–2022 Runtime (x64)", L"vc_redist.x64.exe",             MsPackageStatus::Pending, true},
            {"ms_webview2_runtime",      L"WebView2",  L"Microsoft Edge WebView2 Runtime",              L"MicrosoftEdgeWebview2Setup.exe", MsPackageStatus::Pending, false},
            {"ms_sysinternals_rammap",   L"RAMMap64",  L"Microsoft Sysinternals RAMMap64",              L"RAMMap64.exe",                   MsPackageStatus::Pending, true},
            {"ms_sysinternals_sync",     L"Sync64",    L"Microsoft Sysinternals Sync64",                L"sync64.exe",                     MsPackageStatus::Pending, true},
            {"ms_sysinternals_autorunsc",L"Autorunsc", L"Microsoft Sysinternals Autorunsc64",           L"autorunsc64.exe",                MsPackageStatus::Pending, false},
            {"google_adb_tools",         L"ADB",       L"ADB Platform Tools (Giả lập)",                 L"adb.exe",                        MsPackageStatus::Pending, true}
        };

        progress_ = ToolBootstrapProgress{};
        progress_.statusText = std::wstring(kPhase1BootStatus);
        progress_.toolStates = {
            {"adb",       L"adb.exe",         L"Android ADB",           ToolSyncState::Pending, true},
            {"rammap",    L"RAMMap64.exe",    L"Sysinternals RAMMap",   ToolSyncState::Pending, true},
            {"sync",      L"sync64.exe",      L"Sysinternals Sync",     ToolSyncState::Pending, true},
            {"autorunsc", L"autorunsc64.exe", L"Sysinternals Autoruns", ToolSyncState::Pending, false}
        };
    } catch (...) {
    }
}

void SplashView::SetHardwareReady(bool ready) noexcept {
    hardwareReady_ = ready;
}

void SplashView::SetAuthCheckReady(bool ready) noexcept {
    authCheckReady_ = ready;
}

bool SplashView::IsMinDurationMet() const noexcept {
    return (bootElapsedSec_ * 1000.0f) >= static_cast<float>(kMinSplashDurationMs);
}

uint32_t SplashView::GetElapsedMs() const noexcept {
    return static_cast<uint32_t>((std::max)(0.0f, bootElapsedSec_ * 1000.0f));
}

void SplashView::SetBundleProgress(const BundleInstallProgress& prog) {
    progressMode_ = ProgressMode::OfflineBundle;
    bundleProgress_ = prog;
    pillWidthsDirty_ = true;
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
}

void SplashView::SetMsProgress(const MicrosoftBootstrapProgress& prog) {
    progressMode_ = ProgressMode::MsOnline;
    msProgress_ = prog;
    pillWidthsDirty_ = true;
    if (!IsRecoveryVisible()) {
        hover_ = HitKind::None;
        pressed_ = HitKind::None;
    }
}

void SplashView::SetProgress(const ToolBootstrapProgress& prog) {
    progressMode_ = ProgressMode::LegacyTools;
    progress_ = prog;
    pillWidthsDirty_ = true;
    if (!IsRecoveryVisible()) {
        hover_ = HitKind::None;
        pressed_ = HitKind::None;
    }
}

void SplashView::SetCallbacks(std::function<void()> onRetry, std::function<void()> onContinueOffline) {
    onRetry_ = std::move(onRetry);
    onContinueOffline_ = std::move(onContinueOffline);
}

void SplashView::SetAnimating(bool active) noexcept {
    animating_ = active;
}

void SplashView::EnsureDeviceResources(const UiResources& ui) noexcept {
    if (!ui.rt) {
        return;
    }
    if (cachedRt_ != ui.rt) {
        ReleaseDeviceResources();
        cachedRt_ = ui.rt;
    }
    if (!brBgGrad_) {
        brBgGrad_ = CreateTwoStopGrad(ui.rt, Theme::SPLASH36_BG_TOP, Theme::SPLASH36_BG_BOT, false);
    }
    if (!brHalo_) {
        brHalo_ = CreateHaloBrush(ui.rt, Theme::SPLASH36_HALO);
    }
    if (!brCncRing_) {
        brCncRing_ = CreateTwoStopGrad(ui.rt, Theme::SPLASH36_CNC_TOP, Theme::SPLASH36_CNC_BOT, false);
    }
    if (!brProgFill_) {
        brProgFill_ = CreateThreeStopHorizGrad(
            ui.rt, Theme::SPLASH36_ARC1, Theme::SPLASH36_ARC2, Theme::SPLASH36_PROG_END);
    }
    if (!brShimmer_) {
        brShimmer_ = CreateThreeStopHorizGrad(
            ui.rt,
            Theme::WithAlpha(Theme::ST32_PROG_SHIMMER, 0.0f),
            Theme::ST32_PROG_SHIMMER,
            Theme::WithAlpha(Theme::ST32_PROG_SHIMMER, 0.0f));
    }
    if (!brRetryBtn_) {
        brRetryBtn_ = CreateTwoStopGrad(ui.rt, Theme::AUTH36_BTN_GRAD_START, Theme::AUTH36_BTN_GRAD_END, true);
    }
    if (!brRetryBtnHover_) {
        brRetryBtnHover_ = CreateTwoStopGrad(ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::AUTH36_BTN_GRAD_START, true);
    }
}

void SplashView::EnsureIndependentResources(const UiResources& ui) noexcept {
    if (ui.factory && cachedFactory_ != ui.factory) {
        SafeRelease(roundStrokeStyle_);
        SafeRelease(arc1Geo_);
        SafeRelease(arc2Geo_);
        cachedFactory_ = ui.factory;
    }
    if (ui.factory) {
        if (!roundStrokeStyle_) {
            const auto props = D2D1::StrokeStyleProperties(
                D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
            ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStrokeStyle_);
        }
        if (!arc1Geo_) {
            arc1Geo_ = BuildCenteredArcGeometry(ui.factory, 74.0f, 115.0f);
        }
        if (!arc2Geo_) {
            arc2Geo_ = BuildCenteredArcGeometry(ui.factory, 85.0f, 90.0f);
        }
    }

    if (ui.dw && cachedDw_ != ui.dw) {
        SafeRelease(fontBrandBold_);
        SafeRelease(fontBrandSemi_);
        SafeRelease(fontSubtitle_);
        SafeRelease(fontStatus_);
        SafeRelease(fontPctBold_);
        SafeRelease(fontPillSemi_);
        SafeRelease(fontBtnSemi_);
        SafeRelease(subtitleLayout_);
        cachedDw_ = ui.dw;
        pillWidthsDirty_ = true;
    }
    if (ui.dw) {
        if (!fontBrandBold_) {
            fontBrandBold_ = CreateTextFmt(ui.dw, 28.0f, DWRITE_FONT_WEIGHT_BOLD);
            brandShortW_ = MeasureWidthOnce(ui.dw, fontBrandBold_, kAppBrandShort, 74.0f);
        }
        if (!fontBrandSemi_) {
            fontBrandSemi_ = CreateTextFmt(ui.dw, 28.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
            brandAccentW_ = MeasureWidthOnce(ui.dw, fontBrandSemi_, kAppBrandAccentWord, 90.0f);
        }
        if (!fontSubtitle_) {
            fontSubtitle_ = CreateTextFmt(ui.dw, 10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        }
        if (!subtitleLayout_ && fontSubtitle_) {
            static constexpr std::wstring_view kSub = L"SYSTEM PERFORMANCE ARCHITECTURE";
            IDWriteTextLayout* rawLayout = nullptr;
            if (SUCCEEDED(ui.dw->CreateTextLayout(
                    kSub.data(), static_cast<UINT32>(kSub.size()),
                    fontSubtitle_, 520.0f, 22.0f, &rawLayout)) &&
                rawLayout) {
                rawLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                rawLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                rawLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                ComGuard<IDWriteTextLayout1> layout1;
                if (SUCCEEDED(rawLayout->QueryInterface(
                        __uuidof(IDWriteTextLayout1), reinterpret_cast<void**>(&layout1.ptr))) &&
                    layout1.ptr) {
                    const DWRITE_TEXT_RANGE range{0u, static_cast<UINT32>(kSub.size())};
                    layout1.ptr->SetCharacterSpacing(1.4f, 1.4f, 0.0f, range);
                }
                subtitleLayout_ = rawLayout;
            }
        }
        if (!fontStatus_) {
            fontStatus_ = CreateTextFmt(ui.dw, 12.0f, DWRITE_FONT_WEIGHT_MEDIUM);
        }
        if (!fontPctBold_) {
            fontPctBold_ = CreateTextFmt(ui.dw, 12.5f, DWRITE_FONT_WEIGHT_BOLD);
        }
        if (!fontPillSemi_) {
            fontPillSemi_ = CreateTextFmt(ui.dw, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        }
        if (!fontBtnSemi_) {
            fontBtnSemi_ = CreateTextFmt(ui.dw, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        }
    }
}

void SplashView::ReleaseDeviceResources() noexcept {
    cachedRt_ = nullptr;
    SafeRelease(brBgGrad_);
    SafeRelease(brHalo_);
    SafeRelease(brCncRing_);
    SafeRelease(brProgFill_);
    SafeRelease(brShimmer_);
    SafeRelease(brRetryBtn_);
    SafeRelease(brRetryBtnHover_);
}

void SplashView::ReleaseIndependentResources() noexcept {
    cachedFactory_ = nullptr;
    SafeRelease(roundStrokeStyle_);
    SafeRelease(arc1Geo_);
    SafeRelease(arc2Geo_);

    cachedDw_ = nullptr;
    SafeRelease(fontBrandBold_);
    SafeRelease(fontBrandSemi_);
    SafeRelease(fontSubtitle_);
    SafeRelease(fontStatus_);
    SafeRelease(fontPctBold_);
    SafeRelease(fontPillSemi_);
    SafeRelease(fontBtnSemi_);
    SafeRelease(subtitleLayout_);
}

SplashView::LayoutMetrics SplashView::ComputeLayout(const D2D1_RECT_F& bounds) const noexcept {
    LayoutMetrics m{};
    const float bw = (std::max)(480.0f, bounds.right - bounds.left);
    m.cx = std::floor((bounds.left + bounds.right) * 0.5f);

    // Exact 1260x780 spec coordinates when bounds is (0,0,1260,780):
    // baseY = 0 -> haloCy = 340, hubCy = 286, lockupY = 398, barTop = 468, pillsTop = 502, buttonsTop = 556.
    float baseY = std::floor(((bounds.top + bounds.bottom) * 0.5f) - 390.0f);
    const float minBaseY = bounds.top - 176.0f;
    const float maxBaseY = bounds.bottom - 616.0f;
    if (minBaseY <= maxBaseY) {
        baseY = (std::clamp)(baseY, minBaseY, maxBaseY);
    }

    m.baseY = baseY;
    m.haloCy = baseY + 340.0f;
    m.hubCy = baseY + 286.0f;
    m.lockupY = baseY + 398.0f;

    const float barW = (std::min)(460.0f, bw - 80.0f);
    m.barLeft = std::floor(m.cx - barW * 0.5f);
    m.barRight = m.barLeft + barW;
    m.barTop = baseY + 468.0f;
    m.pillsTop = baseY + 502.0f;

    constexpr float kRetryW = 138.0f;
    constexpr float kOfflineW = 168.0f;
    constexpr float kGap = 12.0f;
    constexpr float kBtnH = 38.0f;
    const float totalBtnsW = kRetryW + kGap + kOfflineW;
    const float btnL = std::floor(m.cx - totalBtnsW * 0.5f);
    const float btnT = baseY + 556.0f;
    m.btnRetryRect = D2D1::RectF(btnL, btnT, btnL + kRetryW, btnT + kBtnH);
    m.btnOfflineRect = D2D1::RectF(m.btnRetryRect.right + kGap, btnT,
                                   m.btnRetryRect.right + kGap + kOfflineW, btnT + kBtnH);
    return m;
}

bool SplashView::IsRecoveryVisible() const noexcept {
    switch (progressMode_) {
        case ProgressMode::OfflineBundle:
            return false;
        case ProgressMode::MsOnline:
            return msProgress_.finished && msProgress_.hasRequiredFailures;
        case ProgressMode::LegacyTools:
        default:
            return progress_.finished && progress_.hasFailures;
    }
}

SplashView::HitKind SplashView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (!IsRecoveryVisible()) {
        return HitKind::None;
    }
    if (draw::PointInRect(x, y, m.btnRetryRect)) {
        return HitKind::BtnRetry;
    }
    if (draw::PointInRect(x, y, m.btnOfflineRect)) {
        return HitKind::BtnContinueOffline;
    }
    return HitKind::None;
}

void SplashView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }
    EnsureDeviceResources(ui);
    EnsureIndependentResources(ui);

    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }

    const LayoutMetrics m = ComputeLayout(bounds);

    ui.rt->PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_ALIASED);

    // 1. Background Linear Gradient (SPLASH36_BG_TOP -> SPLASH36_BG_BOT)
    if (brBgGrad_) {
        brBgGrad_->SetStartPoint(D2D1::Point2F(bounds.left, bounds.top));
        brBgGrad_->SetEndPoint(D2D1::Point2F(bounds.left, bounds.bottom));
        brBgGrad_->SetOpacity(op);
        ui.rt->FillRectangle(bounds, brBgGrad_);
    } else {
        ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::SPLASH36_BG_TOP));
        ui.rt->FillRectangle(bounds, ui.brush);
    }

    // 2. Subtle Precision Dot Grid (spacing = 24px, r = 1.1px, SPLASH36_DOT_GRID)
    {
        const D2D1_COLOR_F dotCol = draw::ApplyContentAlpha(ui, Theme::SPLASH36_DOT_GRID);
        if (dotCol.a > 0.001f) {
            ui.brush->SetColor(dotCol);
            constexpr float kStep = 24.0f;
            constexpr float kDotR = 1.1f;
            const float startX = std::floor(bounds.left / kStep) * kStep + 12.0f;
            const float startY = std::floor(bounds.top / kStep) * kStep + 12.0f;
            for (float y = startY; y < bounds.bottom; y += kStep) {
                for (float x = startX; x < bounds.right; x += kStep) {
                    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), kDotR, kDotR), ui.brush);
                }
            }
        }
    }

    // 3. Radial Gradient Halo (cx = 630, cy = 340, r = 280px, SPLASH36_HALO -> transparent)
    if (brHalo_) {
        brHalo_->SetCenter(D2D1::Point2F(m.cx, m.haloCy));
        brHalo_->SetGradientOriginOffset(D2D1::Point2F(0.0f, 0.0f));
        brHalo_->SetRadiusX(280.0f);
        brHalo_->SetRadiusY(280.0f);
        brHalo_->SetOpacity(op);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(m.cx, m.haloCy), 280.0f, 280.0f), brHalo_);
    }

    // 4. Central Hub (cx = 630, cy = 286): Counter-Rotating Orbital Arcs + CNC Ring + Obsidian Core + 48x48 Logo
    {
        // Subtle technical guide ring at r = 74px & r = 85px
        draw::DrawCircle(ui, m.cx, m.hubCy, 74.0f, Theme::WithAlpha(Theme::SPLASH36_CNC_BORDER, 0.42f), 1.0f);
        draw::DrawCircle(ui, m.cx, m.hubCy, 85.0f, Theme::WithAlpha(Theme::SPLASH36_CNC_BORDER, 0.28f), 1.0f);

        // Counter-rotating cached arc geometries (ZERO per-frame PathGeometry allocations)
        D2D1_MATRIX_3X2_F savedTransform{};
        ui.rt->GetTransform(&savedTransform);

        if (arc1Geo_) {
            const D2D1_COLOR_F c1 = draw::ApplyContentAlpha(ui, Theme::SPLASH36_ARC1);
            if (c1.a > 0.001f) {
                ui.rt->SetTransform(
                    D2D1::Matrix3x2F::Rotation(arc1AngleDeg_, D2D1::Point2F(0.0f, 0.0f)) *
                    D2D1::Matrix3x2F::Translation(m.cx, m.hubCy) *
                    savedTransform);
                ui.brush->SetColor(c1);
                ui.rt->DrawGeometry(arc1Geo_, ui.brush, 2.4f, roundStrokeStyle_);
            }
        }
        if (arc2Geo_) {
            const D2D1_COLOR_F c2 = draw::ApplyContentAlpha(ui, Theme::SPLASH36_ARC2);
            if (c2.a > 0.001f) {
                ui.rt->SetTransform(
                    D2D1::Matrix3x2F::Rotation(arc2AngleDeg_, D2D1::Point2F(0.0f, 0.0f)) *
                    D2D1::Matrix3x2F::Translation(m.cx, m.hubCy) *
                    savedTransform);
                ui.brush->SetColor(c2);
                ui.rt->DrawGeometry(arc2Geo_, ui.brush, 1.6f, roundStrokeStyle_);
            }
        }
        ui.rt->SetTransform(savedTransform);

        // Soft elevation rim behind CNC hub
        draw::DrawCircle(ui, m.cx, m.hubCy + 2.0f, 62.5f, Theme::AUTH36_FORM_SHADOW, 3.0f);

        // Outer CNC Ring (r = 62px, SPLASH36_CNC_TOP -> BOT, border SPLASH36_CNC_BORDER)
        const D2D1_ELLIPSE cncEll = D2D1::Ellipse(D2D1::Point2F(m.cx, m.hubCy), 62.0f, 62.0f);
        if (brCncRing_) {
            brCncRing_->SetStartPoint(D2D1::Point2F(m.cx, m.hubCy - 62.0f));
            brCncRing_->SetEndPoint(D2D1::Point2F(m.cx, m.hubCy + 62.0f));
            brCncRing_->SetOpacity(op);
            ui.rt->FillEllipse(cncEll, brCncRing_);
        } else {
            draw::FillCircle(ui, m.cx, m.hubCy, 62.0f, Theme::SPLASH36_CNC_TOP);
        }
        draw::DrawCircle(ui, m.cx, m.hubCy, 61.5f, Theme::SPLASH36_CNC_BORDER, 1.2f);

        // Obsidian-Titan Inner Disk (r = 56px, SPLASH36_CORE_BG)
        draw::FillCircle(ui, m.cx, m.hubCy, 56.0f, Theme::SPLASH36_CORE_BG);
        draw::DrawCircle(ui, m.cx, m.hubCy, 55.5f, Theme::WithAlpha(Theme::SPLASH36_ARC2, 0.24f), 1.0f);

        // Centered 48x48px Taskbar Logo
        const D2D1_RECT_F logoRect = D2D1::RectF(m.cx - 24.0f, m.hubCy - 24.0f, m.cx + 24.0f, m.hubCy + 24.0f);
        BrandAssets::DrawLogo(ui, logoRect, 10.0f);
    }

    // 5. Brand Lockup (y = 398): VOLT (28px Bold) + Engine (28px SemiBold) + kAppVersion pill + wide-tracked subtitle
    {
        constexpr float kWordGap = 7.0f;
        constexpr float kPillGap = 10.0f;
        constexpr float kPillW = 44.0f;
        constexpr float kPillH = 22.0f;
        const float totalW = brandShortW_ + kWordGap + brandAccentW_ + kPillGap + kPillW;
        const float startX = std::floor(m.cx - totalW * 0.5f);
        const float topY = m.lockupY - 18.0f;
        const float botY = m.lockupY + 18.0f;

        IDWriteTextFormat* boldFmt = fontBrandBold_ ? fontBrandBold_ : ui.fontHeroNum;
        IDWriteTextFormat* semiFmt = fontBrandSemi_ ? fontBrandSemi_ : ui.fontHeroNum;

        draw::DrawTextClipped(
            ui, kAppBrandShort, boldFmt,
            D2D1::RectF(startX, topY, startX + brandShortW_ + 4.0f, botY),
            Theme::BRAND34_TITLE_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const float accX = startX + brandShortW_ + kWordGap;
        draw::DrawTextClipped(
            ui, kAppBrandAccentWord, semiFmt,
            D2D1::RectF(accX, topY, accX + brandAccentW_ + 4.0f, botY),
            Theme::BRAND34_TITLE_ACCENT,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const float pillX = accX + brandAccentW_ + kPillGap;
        const D2D1_RECT_F verPill = D2D1::RectF(
            pillX, std::floor(m.lockupY - kPillH * 0.5f + 1.0f),
            pillX + kPillW, std::floor(m.lockupY + kPillH * 0.5f + 1.0f));
        draw::DrawPastelBadge(
            ui, verPill, kAppVersion,
            Theme::HEADER_PILL_BG, Theme::PILL_HW_BORDER, Theme::PILL_HW_TEXT, 7.0f);

        // Wide-tracked subtitle: SYSTEM PERFORMANCE ARCHITECTURE
        if (subtitleLayout_) {
            const D2D1_COLOR_F subCol = draw::ApplyContentAlpha(ui, Theme::TEXT_MUTED);
            if (subCol.a > 0.001f) {
                ui.brush->SetColor(subCol);
                ui.rt->DrawTextLayout(
                    D2D1::Point2F(m.cx - 260.0f, m.lockupY + 18.0f),
                    subtitleLayout_,
                    ui.brush,
                    D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }
    }

    const bool showRecovery = IsRecoveryVisible();
    const bool allowReach100 =
        (progressMode_ == ProgressMode::OfflineBundle)
            ? (bundleProgress_.doneAndCleanedUp && authCheckReady_)
            : ((progressMode_ == ProgressMode::MsOnline)
                   ? (msProgress_.allVerifiedReady && authCheckReady_)
                   : true);

    // 6. Progress Bar (x = 400..860, w = 460px, y = 468): Real-Time Status + % + 3-Stop Gradient + Shimmer
    {
        std::wstring statusLine;
        bool isErrorStatus = showRecovery;

        if (progressMode_ == ProgressMode::OfflineBundle) {
            if (bundleProgress_.hadBundleDir) {
                switch (bundleProgress_.phase) {
                    case BundlePhase::Scanning:
                        statusLine = !bundleProgress_.statusText.empty()
                            ? bundleProgress_.statusText
                            : L"Đang quét thư mục setup_deps\\...";
                        break;
                    case BundlePhase::Installing: {
                        const int curIdx = (std::max)(1, bundleProgress_.currentIndex);
                        const int totCnt = (std::max)(1, bundleProgress_.totalCount);
                        const std::wstring curFile = bundleProgress_.currentFileName.empty()
                            ? std::wstring(L"thành phần hệ thống")
                            : bundleProgress_.currentFileName;
                        statusLine = L"Đang cài đặt ngầm (" + std::to_wstring(curIdx) + L"/" +
                            std::to_wstring(totCnt) + L"): " + curFile + L"...";
                        break;
                    }
                    case BundlePhase::SyncingPortable: {
                        const int curIdx = (std::max)(1, bundleProgress_.currentIndex);
                        const int totCnt = (std::max)(1, bundleProgress_.totalCount);
                        const std::wstring curFile = bundleProgress_.currentFileName.empty()
                            ? std::wstring(L"công cụ hỗ trợ")
                            : bundleProgress_.currentFileName;
                        statusLine = L"Đang đồng bộ công cụ hỗ trợ (" + std::to_wstring(curIdx) + L"/" +
                            std::to_wstring(totCnt) + L"): " + curFile + L"...";
                        break;
                    }
                    case BundlePhase::Verifying:
                    case BundlePhase::CleaningUp: {
                        const std::wstring dirLbl = bundleProgress_.bundleDirName.empty()
                            ? std::wstring(L"setup_deps\\")
                            : bundleProgress_.bundleDirName;
                        statusLine = L"Đang xác minh cài đặt & dọn sạch thư mục " + dirLbl + L"...";
                        break;
                    }
                    case BundlePhase::DoneAndCleanedUp:
                    case BundlePhase::CompletedWithWarnings:
                    case BundlePhase::AlreadyCleanAndReady:
                        statusLine = (displayProgress_ >= 0.99f)
                            ? L"Hoàn tất 100% — Đang mở giao diện đăng nhập..."
                            : L"Đang hoàn tất khởi tạo...";
                        break;
                    case BundlePhase::Idle:
                    default:
                        statusLine = !bundleProgress_.statusText.empty()
                            ? bundleProgress_.statusText
                            : L"Đang quét thư mục setup_deps\\...";
                        break;
                }
            } else {
                // Launch 2+ clean startup after setup_deps\ deleted (ZERO missing-folder / network warnings)
                if (displayProgress_ < 0.35f) {
                    statusLine = std::wstring(L"Đang khởi tạo ") + kAppFullTitle + L"...";
                } else if (displayProgress_ < 0.85f) {
                    statusLine = L"Đang xác minh môi trường hệ thống...";
                } else {
                    statusLine = L"Sẵn sàng";
                }
            }
        } else if (progressMode_ == ProgressMode::MsOnline) {
            if (msProgress_.currentPhase == MsBootstrapPhase::NetworkError ||
                (msProgress_.finished && msProgress_.hasRequiredFailures)) {
                isErrorStatus = true;
                statusLine = msProgress_.statusText.empty()
                    ? L"Thiếu thành phần Microsoft bắt buộc — Kiểm tra kết nối mạng và thử lại."
                    : msProgress_.statusText;
            } else {
                switch (msProgress_.currentPhase) {
                    case MsBootstrapPhase::Downloading:
                        statusLine = FormatMsDownloadStatus(msProgress_);
                        break;
                    case MsBootstrapPhase::InstallingSilent: {
                        const std::wstring pkg = msProgress_.currentPackageName.empty()
                            ? std::wstring(L"thành phần Microsoft")
                            : msProgress_.currentPackageName;
                        statusLine = L"Đang cài đặt ngầm " + pkg + L" (không hiện cửa sổ)...";
                        break;
                    }
                    case MsBootstrapPhase::Verifying:
                        statusLine = L"Đang xác minh cài đặt & đồng bộ công cụ...";
                        break;
                    case MsBootstrapPhase::AllReady:
                        if (displayProgress_ >= 0.99f) {
                            statusLine = L"Hoàn tất 100% — Đang mở giao diện đăng nhập...";
                        } else if (displayProgress_ < 0.30f) {
                            statusLine = std::wstring(kMsCheckingStatus);
                        } else if (displayProgress_ < 0.75f) {
                            statusLine = L"Đang xác minh cài đặt & đồng bộ công cụ...";
                        } else {
                            statusLine = L"Đang xác minh phiên đăng nhập & chuẩn bị giao diện...";
                        }
                        break;
                    case MsBootstrapPhase::Checking:
                    case MsBootstrapPhase::Idle:
                    case MsBootstrapPhase::NetworkError:
                    default:
                        statusLine = std::wstring(kMsCheckingStatus);
                        break;
                }
            }
        } else {
            if (progress_.finished && progress_.hasFailures) {
                isErrorStatus = true;
                statusLine = progress_.statusText.empty()
                    ? L"Không thể đồng bộ một số công cụ hỗ trợ — hãy thử tải lại hoặc tiếp tục ngoại tuyến."
                    : progress_.statusText;
            } else if (progress_.running && progress_.speedMBps > 0.05) {
                statusLine = (progress_.statusText.empty()
                    ? L"Đang tải xuống bộ công cụ (tools/)..."
                    : progress_.statusText) + FormatSpeedSuffix(progress_.speedMBps);
            } else if (displayProgress_ < 0.25f) {
                statusLine = std::wstring(kPhase1BootStatus);
            } else if (displayProgress_ < 0.80f) {
                statusLine = (!progress_.statusText.empty() && progress_.statusText != kPhase1BootStatus)
                    ? progress_.statusText
                    : L"Đang kiểm tra & đồng bộ bộ công cụ (tools/)...";
            } else {
                statusLine = L"Đang xác minh phiên đăng nhập & chuẩn bị giao diện...";
            }
        }

        const int maxPct = allowReach100 ? 100 : 98;
        const int pct = (std::clamp)(static_cast<int>(std::lround(displayProgress_ * 100.0f)), 0, maxPct);
        const std::wstring pctStr = std::to_wstring(pct) + L"%";

        IDWriteTextFormat* stFmt = fontStatus_ ? fontStatus_ : ui.fontSmall;
        IDWriteTextFormat* pctFmt = fontPctBold_ ? fontPctBold_ : ui.fontSmall;

        draw::DrawTextEllipsis(
            ui, statusLine, stFmt,
            D2D1::RectF(m.barLeft, m.barTop - 23.0f, m.barRight - 54.0f, m.barTop - 4.0f),
            isErrorStatus ? Theme::SPLASH36_PILL_WARN : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        draw::DrawTextClipped(
            ui, pctStr, pctFmt,
            D2D1::RectF(m.barRight - 50.0f, m.barTop - 23.0f, m.barRight, m.barTop - 4.0f),
            Theme::BRAND34_TITLE_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const D2D1_RECT_F trackR = D2D1::RectF(m.barLeft, m.barTop, m.barRight, m.barTop + 7.0f);
        draw::FillRoundRect(ui, trackR, 4.0f, Theme::SPLASH36_TRACK);

        const float fillW = (m.barRight - m.barLeft) * (std::clamp)(displayProgress_, 0.0f, 1.0f);
        if (fillW > 1.0f) {
            const D2D1_RECT_F clipFillR = D2D1::RectF(m.barLeft, m.barTop, m.barLeft + fillW, m.barTop + 7.0f);
            ui.rt->PushAxisAlignedClip(clipFillR, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            if (brProgFill_) {
                brProgFill_->SetStartPoint(D2D1::Point2F(m.barLeft, m.barTop));
                brProgFill_->SetEndPoint(D2D1::Point2F(m.barRight, m.barTop));
                brProgFill_->SetOpacity(op);
                ui.rt->FillRoundedRectangle(D2D1::RoundedRect(trackR, 4.0f, 4.0f), brProgFill_);
            } else {
                draw::FillRoundRect(ui, trackR, 4.0f, Theme::SPLASH36_ARC1);
            }

            // Moving shimmer highlight band (clipped cleanly to active progress fill, ZERO PushLayer)
            if (brShimmer_ && !showRecovery && displayProgress_ < 0.999f && fillW > 12.0f) {
                constexpr float kShimW = 96.0f;
                const float shimX = m.barLeft - kShimW + shimmerPhase_ * ((m.barRight - m.barLeft) + kShimW * 2.0f);
                brShimmer_->SetStartPoint(D2D1::Point2F(shimX, m.barTop));
                brShimmer_->SetEndPoint(D2D1::Point2F(shimX + kShimW, m.barTop));
                brShimmer_->SetOpacity(op);
                ui.rt->FillRectangle(D2D1::RectF(shimX, m.barTop, shimX + kShimW, m.barTop + 7.0f), brShimmer_);
            }
            ui.rt->PopAxisAlignedClip();
        }
    }

    // 7. Dynamic Status Pills (y = 502, centered):
    //    - OfflineBundle (Launch 1): up to 6 dynamic pills (+N khác if > 6)
    //    - OfflineBundle (Launch 2+): 1 clean subtle system-ready pill
    //    - MsOnline / LegacyTools: backward-compatible pills
    {
        struct PillView {
            std::wstring label;
            MsPackageStatus status = MsPackageStatus::Pending;
            float width = 80.0f;
        };
        std::array<PillView, 6> pills{};
        size_t pillCount = 0;
        bool isSingleWidePill = false;

        IDWriteTextFormat* pillFmt = fontPillSemi_ ? fontPillSemi_ : ui.fontBadge;

        if (progressMode_ == ProgressMode::OfflineBundle) {
            if (bundleProgress_.hadBundleDir) {
                auto mapBundleStatus = [](BundleItemStatus st) noexcept -> MsPackageStatus {
                    switch (st) {
                        case BundleItemStatus::Installing:
                            return MsPackageStatus::InstallingSilent;
                        case BundleItemStatus::Ready:
                        case BundleItemStatus::SkippedAlreadyInstalled:
                            return MsPackageStatus::Ready;
                        case BundleItemStatus::Failed:
                            return MsPackageStatus::Failed;
                        case BundleItemStatus::Pending:
                        default:
                            return MsPackageStatus::Pending;
                    }
                };

                if (!bundleProgress_.items.empty()) {
                    const size_t totalItems = bundleProgress_.items.size();
                    const bool hasOverflow = (totalItems > 6u);
                    const size_t visibleItems = hasOverflow ? 5u : totalItems;
                    pillCount = hasOverflow ? 6u : visibleItems;

                    for (size_t i = 0; i < visibleItems; ++i) {
                        const auto& item = bundleProgress_.items[i];
                        const std::wstring_view baseLbl = !item.shortLabel.empty()
                            ? std::wstring_view(item.shortLabel)
                            : std::wstring_view(item.fileName);
                        const MsPackageStatus mapped = mapBundleStatus(item.status);
                        pills[i].status = mapped;
                        if (mapped == MsPackageStatus::Ready) {
                            pills[i].label = L"✓ ";
                            pills[i].label.append(baseLbl);
                        } else {
                            pills[i].label.assign(baseLbl);
                        }
                    }

                    if (hasOverflow) {
                        bool anyInstalling = false;
                        bool anyPending = false;
                        bool anyFailed = false;
                        bool allDone = true;
                        for (size_t i = 5u; i < totalItems; ++i) {
                            const BundleItemStatus st = bundleProgress_.items[i].status;
                            if (st == BundleItemStatus::Installing) {
                                anyInstalling = true;
                                allDone = false;
                            } else if (st == BundleItemStatus::Pending) {
                                anyPending = true;
                                allDone = false;
                            } else if (st == BundleItemStatus::Failed) {
                                anyFailed = true;
                                allDone = false;
                            }
                        }
                        pills[5].label = L"+" + std::to_wstring(totalItems - 5u) + L" khác";
                        if (anyInstalling) {
                            pills[5].status = MsPackageStatus::InstallingSilent;
                        } else if (allDone) {
                            pills[5].status = MsPackageStatus::Ready;
                        } else if (anyFailed && !anyPending) {
                            pills[5].status = MsPackageStatus::Failed;
                        } else {
                            pills[5].status = MsPackageStatus::Pending;
                        }
                    }
                } else {
                    pillCount = 1u;
                    isSingleWidePill = true;
                    pills[0].label = L"Đang quét gói cài đặt ngoại tuyến...";
                    pills[0].status = MsPackageStatus::Downloading;
                }
            } else {
                // Case B — Launch 2+ clean startup: 1 clean subtle centered status pill
                pillCount = 1u;
                isSingleWidePill = true;
                if (displayProgress_ >= 0.75f) {
                    pills[0].label = L"✓ Môi trường hệ thống sẵn sàng";
                    pills[0].status = MsPackageStatus::Ready;
                } else {
                    pills[0].label = L"Đang khởi tạo bộ máy Sora Utility";
                    pills[0].status = MsPackageStatus::Downloading;
                }
            }
        } else if (progressMode_ == ProgressMode::MsOnline) {
            if (!msProgress_.packages.empty()) {
                pillCount = (std::min)(msProgress_.packages.size(), pills.size());
                for (size_t i = 0; i < pillCount; ++i) {
                    const auto& item = msProgress_.packages[i];
                    const std::wstring_view baseLbl = !item.shortLabel.empty()
                        ? std::wstring_view(item.shortLabel)
                        : (!item.fileName.empty()
                               ? std::wstring_view(item.fileName)
                               : std::wstring_view(item.displayName));
                    pills[i].status = item.status;
                    if (item.status == MsPackageStatus::Ready) {
                        pills[i].label = L"✓ ";
                        pills[i].label.append(baseLbl);
                    } else {
                        pills[i].label.assign(baseLbl);
                    }
                }
            } else {
                static constexpr std::array<std::wstring_view, 6> kDefaultMsLabels = {
                    L"VC++ x64", L"WebView2", L"RAMMap64", L"Sync64", L"Autorunsc", L"ADB"
                };
                pillCount = kDefaultMsLabels.size();
                for (size_t i = 0; i < pillCount; ++i) {
                    pills[i].label.assign(kDefaultMsLabels[i]);
                    pills[i].status = MsPackageStatus::Pending;
                }
            }
        } else {
            auto mapLegacyState = [](ToolSyncState st) noexcept -> MsPackageStatus {
                switch (st) {
                    case ToolSyncState::Downloading: return MsPackageStatus::Downloading;
                    case ToolSyncState::Ready:       return MsPackageStatus::Ready;
                    case ToolSyncState::Failed:      return MsPackageStatus::Failed;
                    case ToolSyncState::Pending:
                    default:                         return MsPackageStatus::Pending;
                }
            };
            if (!progress_.toolStates.empty()) {
                pillCount = (std::min)(progress_.toolStates.size(), pills.size());
                for (size_t i = 0; i < pillCount; ++i) {
                    const auto& item = progress_.toolStates[i];
                    const std::wstring_view lbl = !item.exeName.empty()
                        ? std::wstring_view(item.exeName)
                        : std::wstring_view(item.displayName);
                    pills[i].label.assign(lbl);
                    pills[i].status = mapLegacyState(item.state);
                }
            } else {
                static constexpr std::array<std::wstring_view, 4> kDefaultLegacyNames = {
                    L"adb.exe", L"RAMMap64.exe", L"sync64.exe", L"autorunsc64.exe"
                };
                pillCount = kDefaultLegacyNames.size();
                for (size_t i = 0; i < pillCount; ++i) {
                    pills[i].label.assign(kDefaultLegacyNames[i]);
                    pills[i].status = MsPackageStatus::Pending;
                }
            }
        }

        const bool singleTextChanged =
            (pillCount == 1u && cachedSinglePillText_ != pills[0].label);
        if (pillWidthsDirty_ || cachedPillWidths_.size() != pillCount || singleTextChanged) {
            cachedPillWidths_.resize(pillCount);
            const bool compactRow = (progressMode_ != ProgressMode::LegacyTools) && !isSingleWidePill;
            const float padW = isSingleWidePill ? 32.0f : (compactRow ? 28.0f : 30.0f);
            const float minW = isSingleWidePill ? 160.0f : (compactRow ? 66.0f : 76.0f);
            const float maxW = isSingleWidePill ? 380.0f : (compactRow ? 132.0f : 152.0f);
            const float measureMaxW = isSingleWidePill ? 420.0f : 180.0f;
            for (size_t i = 0; i < pillCount; ++i) {
                const float tw = draw::MeasureTextWidth(ui, pills[i].label, pillFmt, measureMaxW);
                cachedPillWidths_[i] = (std::clamp)(tw + padW, minW, maxW);
            }
            if (pillCount == 1u) {
                cachedSinglePillText_ = pills[0].label;
            } else {
                cachedSinglePillText_.clear();
            }
            pillWidthsDirty_ = false;
        }
        for (size_t i = 0; i < pillCount; ++i) {
            pills[i].width = cachedPillWidths_[i];
        }

        const float kPillGap = (progressMode_ != ProgressMode::LegacyTools) ? 7.0f : 8.0f;
        constexpr float kPillH = 26.0f;
        float totalW = 0.0f;
        for (size_t i = 0; i < pillCount; ++i) {
            totalW += pills[i].width;
        }
        if (pillCount > 1) {
            totalW += kPillGap * static_cast<float>(pillCount - 1);
        }

        const float pulse = 0.5f + 0.5f * std::sin(shimmerPhase_ * 2.0f * kPi);
        float px = std::floor(m.cx - totalW * 0.5f);
        for (size_t i = 0; i < pillCount; ++i) {
            const D2D1_RECT_F pr = D2D1::RectF(px, m.pillsTop, px + pills[i].width, m.pillsTop + kPillH);
            D2D1_COLOR_F dotCol = Theme::SPLASH36_PILL_PENDING;
            D2D1_COLOR_F bdCol = Theme::BORDER_DEFAULT;
            D2D1_COLOR_F fgCol = Theme::TEXT_SECONDARY;
            bool hasPulse = false;

            switch (pills[i].status) {
                case MsPackageStatus::Downloading:
                    dotCol = Theme::SPLASH36_ARC1;
                    bdCol = Theme::PILL_HW_BORDER;
                    fgCol = Theme::BRAND34_TITLE_PRIMARY;
                    hasPulse = true;
                    break;
                case MsPackageStatus::InstallingSilent:
                    dotCol = Theme::SPLASH41_PILL_INSTALLING;
                    bdCol = Theme::SPLASH41_PILL_INSTALLING_BORDER;
                    fgCol = Theme::SPLASH41_PILL_INSTALLING;
                    hasPulse = true;
                    break;
                case MsPackageStatus::Verifying:
                    dotCol = Theme::SPLASH36_ARC2;
                    bdCol = Theme::PILL_HW_BORDER;
                    fgCol = Theme::BRAND34_TITLE_PRIMARY;
                    break;
                case MsPackageStatus::Ready:
                    dotCol = Theme::SPLASH36_PROG_END;
                    bdCol = Theme::TURBO_BANNER_BORDER;
                    fgCol = Theme::BRAND34_TITLE_PRIMARY;
                    break;
                case MsPackageStatus::Failed:
                    dotCol = Theme::SPLASH36_PILL_WARN;
                    bdCol = Theme::VSS_BADGE_BORDER;
                    fgCol = Theme::SPLASH36_PILL_WARN;
                    break;
                case MsPackageStatus::Pending:
                case MsPackageStatus::Checking:
                default:
                    break;
            }

            draw::FillRoundRect(ui, pr, 13.0f, Theme::WithAlpha(Theme::BG_CARD, 0.92f));
            draw::DrawRoundRect(ui, pr, 13.0f, bdCol, 1.0f);

            const float dotCx = pr.left + 11.5f;
            const float dotCy = (pr.top + pr.bottom) * 0.5f;
            if (hasPulse) {
                draw::FillCircle(
                    ui, dotCx, dotCy,
                    4.6f + 1.0f * pulse,
                    Theme::WithAlpha(dotCol, 0.18f + 0.14f * pulse));
            }
            draw::FillCircle(ui, dotCx, dotCy, 3.0f, dotCol);

            draw::DrawTextEllipsis(
                ui, pills[i].label, pillFmt,
                D2D1::RectF(pr.left + 19.0f, pr.top, pr.right - 8.0f, pr.bottom),
                fgCol, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            px += pills[i].width + kPillGap;
        }
    }

    // 8. Error Recovery Buttons (y = 556, shown ONLY when required failures prevent auto-advance)
    if (showRecovery) {
        IDWriteTextFormat* btnFmt = fontBtnSemi_ ? fontBtnSemi_ : ui.fontSmall;

        // Primary blue "Thử tải lại"
        {
            const bool hov = (hover_ == HitKind::BtnRetry);
            const bool prs = (pressed_ == HitKind::BtnRetry);
            ID2D1LinearGradientBrush* grad = (hov || prs) ? brRetryBtnHover_ : brRetryBtn_;
            if (grad) {
                grad->SetStartPoint(D2D1::Point2F(m.btnRetryRect.left, m.btnRetryRect.top));
                grad->SetEndPoint(D2D1::Point2F(m.btnRetryRect.right, m.btnRetryRect.top));
                grad->SetOpacity(op);
                ui.rt->FillRoundedRectangle(D2D1::RoundedRect(m.btnRetryRect, 10.0f, 10.0f), grad);
            } else {
                draw::FillRoundRect(ui, m.btnRetryRect, 10.0f, Theme::AUTH36_BTN_GRAD_START);
            }
            draw::DrawTextClipped(
                ui, L"Thử tải lại", btnFmt, m.btnRetryRect, Theme::TEXT_ON_ACCENT,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        // Outlined "Tiếp tục ngoại tuyến"
        {
            const bool hov = (hover_ == HitKind::BtnContinueOffline);
            const bool prs = (pressed_ == HitKind::BtnContinueOffline);
            draw::FillRoundRect(ui, m.btnOfflineRect, 10.0f,
                                prs ? Theme::ACCENT_SOFT_BG : (hov ? Theme::BTN_SEC_HOVER_BG : Theme::BG_CARD));
            draw::DrawRoundRect(ui, m.btnOfflineRect, 10.0f,
                                (hov || prs) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT, 1.0f);
            draw::DrawTextClipped(
                ui, L"Tiếp tục ngoại tuyến", btnFmt, m.btnOfflineRect, Theme::BTN_SEC_TEXT,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }

    ui.rt->PopAxisAlignedClip();
}

bool SplashView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitKind next = HitTest(x, y, m);
    if (next != hover_) {
        hover_ = next;
        return true;
    }
    return false;
}

bool SplashView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitKind hit = HitTest(x, y, m);
    hover_ = hit;
    pressed_ = hit;
    return hit != HitKind::None;
}

bool SplashView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    const HitKind wasPressed = pressed_;
    pressed_ = HitKind::None;
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitKind hit = HitTest(x, y, m);
    hover_ = hit;

    if (wasPressed == HitKind::None || hit != wasPressed) {
        return wasPressed != HitKind::None;
    }

    if (hit == HitKind::BtnRetry && onRetry_) {
        onRetry_();
        return true;
    }
    if (hit == HitKind::BtnContinueOffline && onContinueOffline_) {
        onContinueOffline_();
        return true;
    }
    return false;
}

void SplashView::OnDeactivate() {
    animating_ = false;
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
}

void SplashView::OnDiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
}

bool SplashView::WantsHandCursor() const noexcept {
    return hover_ == HitKind::BtnRetry || hover_ == HitKind::BtnContinueOffline;
}

bool SplashView::UpdateAnimation(float dtSeconds) {
    if (!animating_) {
        return false;
    }
    const float dt = (std::clamp)(dtSeconds, 0.001f, 0.05f);
    bootElapsedSec_ += dt;

    // Arc 1: +135 deg/s clockwise; Arc 2: -85 deg/s counter-clockwise
    arc1AngleDeg_ = std::fmod(arc1AngleDeg_ + 135.0f * dt, 360.0f);
    arc2AngleDeg_ = std::fmod(arc2AngleDeg_ - 85.0f * dt + 360.0f, 360.0f);
    shimmerPhase_ = std::fmod(shimmerPhase_ + 0.85f * dt, 1.0f);

    // Pace smoothly across at least kMinSplashDurationMs (1400ms) unless displaying a sync failure
    const float minDurationSec = static_cast<float>(kMinSplashDurationMs) / 1000.0f;
    const float timeCap = (std::clamp)(bootElapsedSec_ / minDurationSec, 0.0f, 1.0f);
    float target = 0.0f;
    bool allowReach100 = true;

    if (progressMode_ == ProgressMode::OfflineBundle) {
        // Phase 42 strict cap: NEVER reach 100% until bundleProgress_.doneAndCleanedUp && authCheckReady_
        allowReach100 = (bundleProgress_.doneAndCleanedUp && authCheckReady_);
        if (allowReach100) {
            target = (std::min)(1.0f, timeCap);
        } else if (bundleProgress_.hadBundleDir && !bundleProgress_.doneAndCleanedUp) {
            target = (std::clamp)(bundleProgress_.overallProgress, 0.0f, 0.98f);
        } else {
            const float realProgress = (std::clamp)(bundleProgress_.overallProgress, 0.0f, 0.98f);
            target = (std::min)(realProgress, (std::min)(timeCap, 0.98f));
        }
    } else if (progressMode_ == ProgressMode::MsOnline) {
        // Phase 41 strict cap: NEVER reach 100% until msProgress_.allVerifiedReady && authCheckReady_
        allowReach100 = (msProgress_.allVerifiedReady && authCheckReady_);
        if (allowReach100) {
            target = (std::min)(1.0f, timeCap);
        } else if (msProgress_.finished && msProgress_.hasRequiredFailures) {
            target = (std::clamp)(msProgress_.overallProgress, 0.0f, 0.98f);
        } else {
            const float realProgress = (std::clamp)(msProgress_.overallProgress, 0.0f, 0.98f);
            target = (std::min)(realProgress, (std::min)(timeCap, 0.98f));
        }
    } else {
        // Legacy 3-phase ToolBootstrapProgress mode (backward compatibility):
        //   Phase 1 (0.00 -> 0.25): Direct2D + Hardware profile
        //   Phase 2 (0.25 -> 0.80): ToolBootstrapProgress::overallProgress
        //   Phase 3 (0.80 -> 1.00): Session check + UI prep
        const float toolProg = (std::clamp)(progress_.overallProgress, 0.0f, 1.0f);
        float realProgress = hardwareReady_ ? 0.25f : 0.18f;
        if (hardwareReady_ || toolProg > 0.0f || progress_.finished) {
            const float phase2 = 0.25f + 0.55f * toolProg;
            realProgress = (std::max)(realProgress, phase2);
        }
        if ((progress_.finished && !progress_.hasFailures) || authCheckReady_) {
            const float phase3 = authCheckReady_ ? 1.00f : 0.88f;
            realProgress = (std::max)(realProgress, phase3);
        }
        target = (progress_.finished && progress_.hasFailures)
            ? realProgress
            : (std::min)(realProgress, timeCap);
    }

    displayProgress_ += (target - displayProgress_) * (1.0f - std::exp(-12.0f * dt));
    if (!allowReach100) {
        displayProgress_ = (std::min)(displayProgress_, 0.98f);
    }
    if (allowReach100 && target >= 0.999f && displayProgress_ >= 0.985f) {
        displayProgress_ = 1.0f;
    } else if (std::fabs(target - displayProgress_) < 0.0005f) {
        displayProgress_ = target;
    }

    return true;
}

bool SplashView::NeedsAnimation() const noexcept {
    return animating_;
}

} // namespace volt
