#include "views/HyperCoreSubView.h"

#include "ui/IconRenderer.h"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace volt {

namespace {

constexpr float kPi = 3.14159265358979323846f;

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

struct TierBtnSpec {
    DeepKernelTier tier;
    const wchar_t* label;
    const wchar_t* tag;
};

constexpr std::array<TierBtnSpec, 3> kTierBtnSpecs = {{
    {DeepKernelTier::Basic,  L"Cơ bản",                 L"An toàn"},
    {DeepKernelTier::Medium, L"Trung bình",             L"Cân bằng"},
    {DeepKernelTier::High,   L"Cao — 54–70 Processes",  L"Tối đa FPS"}
}};

struct ModuleCardSpec {
    const wchar_t* title;
    const wchar_t* detail;
    const wchar_t* subCheckALabel;
    const wchar_t* subCheckBLabel;
    const wchar_t* rightTag;
};

constexpr std::array<ModuleCardSpec, 6> kModuleSpecs = {{
    {
        L"Gỡ App rác Microsoft (Debloat)",
        L"Gỡ 28+ ứng dụng UWP rác, bảo vệ 100% Store, Xbox và thành phần hệ thống lõi.",
        L"Gỡ OneDrive",
        nullptr,
        L"28+ App UWP"
    },
    {
        L"Giảm Process sâu (54–70) & Driver phụ",
        L"Gộp tiến trình hệ thống theo RAM, tắt tác vụ nền và dịch vụ không cần thiết.",
        L"Tắt Spooler",
        L"Tắt Windows Update nền",
        L"54–70 Proc"
    },
    {
        L"Gỡ lớp bảo mật tăng tốc CPU",
        L"Tắt ảo hóa bộ nhớ lõi và giới hạn giảm xung để đẩy cao khung hình game.",
        L"Policy Defender",
        L"Tắt Hypervisor",
        L"Cần khởi động lại"
    },
    {
        L"Đẩy tối đa CPU (PowrProf + Kernel)",
        L"Mở khóa toàn bộ nhân CPU theo đúng 3 hồ sơ máy và tối ưu độ trễ nhân.",
        L"Dynamic Priority Win32",
        nullptr,
        L"Win32 Native"
    },
    {
        L"Đẩy tối đa GPU (HAGS + MSI + Hãng)",
        L"Bật lập lịch phần cứng GPU, ngắt MSI và tinh chỉnh chuẩn từng hãng card.",
        nullptr,
        nullptr,
        L"HAGS + MSI"
    },
    {
        L"RAM, SSD NVMe & Mạng (3 Hồ sơ)",
        L"Tối ưu bộ nhớ đệm, chống ngủ NVMe, giảm trễ Input & khóa driver Wi-Fi an toàn.",
        L"Tắt Hibernation",
        L"Tối ưu NIC LAN dây",
        L"RAMMap + Sync64"
    }
}};

ID2D1PathGeometry* BuildHexagonGeo(ID2D1Factory* factory, float radius) noexcept {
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
    for (int i = 0; i < 6; ++i) {
        const float rad = (-90.0f + static_cast<float>(i) * 60.0f) * (kPi / 180.0f);
        const D2D1_POINT_2F pt = D2D1::Point2F(radius * std::cos(rad), radius * std::sin(rad));
        if (i == 0) {
            sink->BeginFigure(pt, D2D1_FIGURE_BEGIN_HOLLOW);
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

ID2D1PathGeometry* BuildInnerDiamondGeo(ID2D1Factory* factory, float radius) noexcept {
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
    sink->BeginFigure(D2D1::Point2F(0.0f, -radius), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(radius, 0.0f));
    sink->AddLine(D2D1::Point2F(0.0f, radius));
    sink->AddLine(D2D1::Point2F(-radius, 0.0f));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildPowerArcGeo(ID2D1Factory* factory, float radius) noexcept {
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
    const float startRad = -50.0f * (kPi / 180.0f);
    const float endRad   = 230.0f * (kPi / 180.0f);
    const D2D1_POINT_2F p0 = D2D1::Point2F(radius * std::cos(startRad), radius * std::sin(startRad));
    const D2D1_POINT_2F p1 = D2D1::Point2F(radius * std::cos(endRad), radius * std::sin(endRad));

    sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(
        p1,
        D2D1::SizeF(radius, radius),
        0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,
        D2D1_ARC_SIZE_LARGE
    ));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildSpinnerArcGeo(ID2D1Factory* factory, float radius) noexcept {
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
    const float endRad = 150.0f * (kPi / 180.0f);
    sink->BeginFigure(D2D1::Point2F(0.0f, -radius), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(
        D2D1::Point2F(radius * std::cos(endRad), radius * std::sin(endRad)),
        D2D1::SizeF(radius, radius),
        0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,
        D2D1_ARC_SIZE_LARGE
    ));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildMiniCheckGeo(ID2D1Factory* factory) noexcept {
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
    sink->BeginFigure(D2D1::Point2F(-3.4f, 0.2f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(-1.0f, 2.7f));
    sink->AddLine(D2D1::Point2F(3.6f, -2.5f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

IDWriteTextFormat* CreateTrimmedFormat(IDWriteFactory* dw,
                                       float fontSize,
                                       DWRITE_FONT_WEIGHT weight,
                                       IDWriteInlineObject** outEllipsis) noexcept {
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
        &fmt
    );
    if (FAILED(hr) || !fmt) {
        hr = dw->CreateTextFormat(
            Theme::FONT_FAMILY_FALLBACK,
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            fontSize,
            L"vi-VN",
            &fmt
        );
    }
    if (FAILED(hr) || !fmt) {
        return nullptr;
    }
    fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

    if (outEllipsis != nullptr) {
        IDWriteInlineObject* sign = nullptr;
        if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(fmt, &sign)) && sign) {
            const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0u, 0u};
            fmt->SetTrimming(&trim, sign);
            *outEllipsis = sign;
        }
    }
    return fmt;
}

float MeasureStaticWidth(IDWriteFactory* dw, std::wstring_view text, IDWriteTextFormat* fmt) noexcept {
    if (!dw || !fmt || text.empty()) {
        return 0.0f;
    }
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(dw->CreateTextLayout(
            text.data(),
            static_cast<UINT32>(text.size()),
            fmt,
            1200.0f,
            40.0f,
            &layout)) || !layout) {
        return 0.0f;
    }
    DWRITE_TEXT_METRICS tm{};
    float w = 0.0f;
    if (SUCCEEDED(layout->GetMetrics(&tm))) {
        w = std::ceil(tm.widthIncludingTrailingWhitespace);
    }
    layout->Release();
    return w;
}

ID2D1LinearGradientBrush* CreateTwoStopGradient(ID2D1HwndRenderTarget* rt,
                                                const D2D1_COLOR_F& c0,
                                                const D2D1_COLOR_F& c1) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, c0},
        {1.0f, c1}
    };
    ID2D1GradientStopCollection* stopCol = nullptr;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &stopCol)) || !stopCol) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* brush = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(100.0f, 0.0f)
    );
    const HRESULT hr = rt->CreateLinearGradientBrush(props, stopCol, &brush);
    stopCol->Release();
    if (FAILED(hr) || !brush) {
        return nullptr;
    }
    return brush;
}

void DrawCornerBracket(const UiResources& ui,
                       float vx,
                       float vy,
                       float dx,
                       float dy,
                       const D2D1_COLOR_F& color,
                       ID2D1StrokeStyle* stroke) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(eff);
    ui.rt->DrawLine(D2D1::Point2F(vx, vy + dy), D2D1::Point2F(vx, vy), ui.brush, 1.4f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(vx, vy), D2D1::Point2F(vx + dx, vy), ui.brush, 1.4f, stroke);
}

D2D1_COLOR_F TierDotColor(DeepKernelTier tier) noexcept {
    switch (tier) {
        case DeepKernelTier::Basic:  return Theme::HC32_TIER1_ACCENT;
        case DeepKernelTier::Medium: return Theme::HC32_TIER2_ACCENT;
        case DeepKernelTier::High:
        default:                     return Theme::HC32_TIER3_END;
    }
}

} // namespace

// ============================================================================
// Lifecycle & Public State
// ============================================================================

HyperCoreSubView::HyperCoreSubView() {
    status_.machineProfile  = HyperCoreMachineProfile::Laptop;
    status_.wifiDriverLocked = true;
    status_.networkDriverLocked = true;
    status_.hardwareBadge   = HardwareProfileDetector::ProfileDisplayBadge(HyperCoreMachineProfile::Laptop);
    status_.gpuVendorLabel  = L"Đang nhận diện GPU";
    status_.activePowerSchemeName = L"Đang đọc gói nguồn...";
}

HyperCoreSubView::~HyperCoreSubView() {
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

void HyperCoreSubView::SetCallbacks(HyperCoreSubViewCallbacks cb) {
    callbacks_ = std::move(cb);
}

void HyperCoreSubView::SetStatus(const DeepKernelStatus& status) {
    const bool wasActive = status_.active;
    status_ = status;
    if (status_.active && (!wasActive || !userEditedSelection_)) {
        selection_ = status_.applied;
        userEditedSelection_ = false;
    }
    // Hard UI double-lock: never permit subDesktopLanNicTuning on Laptop or DesktopWifi
    if (IsNicLockedOnCurrentProfile()) {
        selection_.subDesktopLanNicTuning = false;
    }
}

void HyperCoreSubView::SetHasHybridBaseline(bool hasBaseline) noexcept {
    hasHybridBaseline_ = hasBaseline;
}

void HyperCoreSubView::SetBusy(bool busy, const std::wstring& statusText) {
    busy_     = busy;
    busyText_ = statusText;
    if (!busy_) {
        busySpinnerDeg_ = 0.0f;
    } else {
        pressed_ = {};
    }
}

bool HyperCoreSubView::IsNicLockedOnCurrentProfile() const noexcept {
    return status_.wifiDriverLocked || status_.machineProfile != HyperCoreMachineProfile::DesktopLan;
}

std::wstring HyperCoreSubView::BuildNicLockNoticeReason() const {
    if (status_.machineProfile == HyperCoreMachineProfile::DesktopWifi) {
        return L"PC dùng Wi-Fi — Đã khóa tối ưu NIC để chống rớt mạng và lỗi Driver Wi-Fi.";
    }
    return L"Đã khóa trên Laptop/Wi-Fi để chống mất mạng và lỗi Driver.";
}

bool HyperCoreSubView::IsModuleSelected(int idx) const noexcept {
    switch (idx) {
        case 0: return selection_.mod1Debloat;
        case 1: return selection_.mod2DeepProcessStrip;
        case 2: return selection_.mod3SecurityStrip;
        case 3: return selection_.mod4MaxCpu;
        case 4: return selection_.mod5MaxGpu;
        case 5: return selection_.mod6RamNvmeInput;
        default: return false;
    }
}

bool HyperCoreSubView::IsModuleApplied(int idx) const noexcept {
    if (!status_.active) {
        return false;
    }
    switch (idx) {
        case 0: return status_.applied.mod1Debloat;
        case 1: return status_.applied.mod2DeepProcessStrip;
        case 2: return status_.applied.mod3SecurityStrip;
        case 3: return status_.applied.mod4MaxCpu;
        case 4: return status_.applied.mod5MaxGpu;
        case 5: return status_.applied.mod6RamNvmeInput;
        default: return false;
    }
}

void HyperCoreSubView::ToggleModule(int idx) noexcept {
    switch (idx) {
        case 0:
            selection_.mod1Debloat = !selection_.mod1Debloat;
            if (!selection_.mod1Debloat) {
                selection_.subRemoveOneDrive = false;
            }
            break;
        case 1:
            selection_.mod2DeepProcessStrip = !selection_.mod2DeepProcessStrip;
            if (!selection_.mod2DeepProcessStrip) {
                selection_.subDisableSpooler = false;
                selection_.subDisableWindowsUpdate = false;
            }
            break;
        case 2:
            selection_.mod3SecurityStrip = !selection_.mod3SecurityStrip;
            if (!selection_.mod3SecurityStrip) {
                selection_.subDefenderPolicy = false;
                selection_.subDisableHypervisor = false;
            }
            break;
        case 3:
            selection_.mod4MaxCpu = !selection_.mod4MaxCpu;
            break;
        case 4:
            selection_.mod5MaxGpu = !selection_.mod5MaxGpu;
            break;
        case 5:
            selection_.mod6RamNvmeInput = !selection_.mod6RamNvmeInput;
            if (!selection_.mod6RamNvmeInput) {
                selection_.subDisableHibernation = false;
                selection_.subDesktopLanNicTuning = false;
            }
            break;
        default:
            break;
    }
    userEditedSelection_ = true;
}

bool HyperCoreSubView::HasSubCheckA(int idx) const noexcept {
    return idx == 0 || idx == 1 || idx == 2 || idx == 3 || idx == 5;
}

bool HyperCoreSubView::HasSubCheckB(int idx) const noexcept {
    return idx == 1 || idx == 2 || idx == 5;
}

bool HyperCoreSubView::IsSubCheckAEnabled(int idx) const noexcept {
    switch (idx) {
        case 0: return selection_.subRemoveOneDrive;
        case 1: return selection_.subDisableSpooler;
        case 2: return selection_.subDefenderPolicy;
        case 3: return selection_.modDynamicPriority;
        case 5: return selection_.subDisableHibernation;
        default: return false;
    }
}

bool HyperCoreSubView::IsSubCheckBEnabled(int idx) const noexcept {
    switch (idx) {
        case 1: return selection_.subDisableWindowsUpdate;
        case 2: return selection_.subDisableHypervisor;
        case 5: return !IsNicLockedOnCurrentProfile() && selection_.subDesktopLanNicTuning;
        default: return false;
    }
}

void HyperCoreSubView::ToggleSubCheckA(int idx) noexcept {
    switch (idx) {
        case 0:
            selection_.subRemoveOneDrive = !selection_.subRemoveOneDrive;
            if (selection_.subRemoveOneDrive) {
                selection_.mod1Debloat = true;
            }
            break;
        case 1:
            selection_.subDisableSpooler = !selection_.subDisableSpooler;
            if (selection_.subDisableSpooler) {
                selection_.mod2DeepProcessStrip = true;
            }
            break;
        case 2:
            selection_.subDefenderPolicy = !selection_.subDefenderPolicy;
            if (selection_.subDefenderPolicy) {
                selection_.mod3SecurityStrip = true;
            }
            break;
        case 3:
            selection_.modDynamicPriority = !selection_.modDynamicPriority;
            break;
        case 5:
            selection_.subDisableHibernation = !selection_.subDisableHibernation;
            if (selection_.subDisableHibernation) {
                selection_.mod6RamNvmeInput = true;
            }
            break;
        default:
            break;
    }
    userEditedSelection_ = true;
}

void HyperCoreSubView::ToggleSubCheckB(int idx) {
    switch (idx) {
        case 1:
            selection_.subDisableWindowsUpdate = !selection_.subDisableWindowsUpdate;
            if (selection_.subDisableWindowsUpdate) {
                selection_.mod2DeepProcessStrip = true;
            }
            userEditedSelection_ = true;
            break;
        case 2:
            selection_.subDisableHypervisor = !selection_.subDisableHypervisor;
            if (selection_.subDisableHypervisor) {
                selection_.mod3SecurityStrip = true;
            }
            userEditedSelection_ = true;
            break;
        case 5:
            if (IsNicLockedOnCurrentProfile()) {
                selection_.subDesktopLanNicTuning = false;
                if (callbacks_.onLockedNotice) {
                    callbacks_.onLockedNotice(BuildNicLockNoticeReason());
                }
                return;
            }
            selection_.subDesktopLanNicTuning = !selection_.subDesktopLanNicTuning;
            if (selection_.subDesktopLanNicTuning) {
                selection_.mod6RamNvmeInput = true;
            }
            userEditedSelection_ = true;
            break;
        default:
            break;
    }
}

int HyperCoreSubView::CountSelectedModules() const noexcept {
    int count = 0;
    for (int i = 0; i < 6; ++i) {
        if (IsModuleSelected(i)) {
            ++count;
        }
    }
    return count;
}

bool HyperCoreSubView::CanRollback() const noexcept {
    return status_.active || status_.hasBackup || hasHybridBaseline_;
}

void HyperCoreSubView::OnDeactivate() {
    hover_   = {};
    pressed_ = {};
}

void HyperCoreSubView::OnDiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
}

bool HyperCoreSubView::WantsHandCursor() const noexcept {
    if (busy_) {
        return false;
    }
    if (hover_.kind == HitKind::BottomRollbackBtn && !CanRollback()) {
        return false;
    }
    if (hover_.kind == HitKind::BottomApplyBtn && CountSelectedModules() == 0) {
        return false;
    }
    return hover_.kind != HitKind::None;
}

bool HyperCoreSubView::UpdateAnimation(float dtSeconds) {
    if (!busy_) {
        return false;
    }
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    busySpinnerDeg_ = std::fmod(busySpinnerDeg_ + 360.0f * dt, 360.0f);
    return true;
}

bool HyperCoreSubView::NeedsAnimation() const noexcept {
    return busy_;
}

// ============================================================================
// Cached D2D & DirectWrite Resources (ZERO Per-Frame Allocations in Render!)
// ============================================================================

void HyperCoreSubView::EnsureIndependentResources(const UiResources& ui) noexcept {
    if (ui.factory && cachedFactory_ != ui.factory) {
        SafeRelease(checkGeo_);
        SafeRelease(spinnerArcGeo_);
        SafeRelease(powerArcGeo_);
        SafeRelease(hexInnerGeo_);
        SafeRelease(hexOuterGeo_);
        SafeRelease(cachedRoundStroke_);

        cachedFactory_ = ui.factory;
        const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND
        );
        (void)ui.factory->CreateStrokeStyle(props, nullptr, 0, &cachedRoundStroke_);
        hexOuterGeo_   = BuildHexagonGeo(ui.factory, 13.5f);
        hexInnerGeo_   = BuildInnerDiamondGeo(ui.factory, 6.6f);
        powerArcGeo_   = BuildPowerArcGeo(ui.factory, 5.8f);
        spinnerArcGeo_ = BuildSpinnerArcGeo(ui.factory, 5.8f);
        checkGeo_      = BuildMiniCheckGeo(ui.factory);
    }

    if (ui.dw && cachedDw_ != ui.dw) {
        for (auto*& sign : ellipsisSigns_) {
            SafeRelease(sign);
        }
        SafeRelease(fmtSubCheck_);
        SafeRelease(fmtCardDetail_);
        SafeRelease(fmtCardTitle_);
        SafeRelease(fmtTierLabel_);
        SafeRelease(fmtActionBtn_);
        SafeRelease(fmtPillBold_);
        SafeRelease(fmtBannerSub_);
        SafeRelease(fmtBannerTitle_);

        cachedDw_       = ui.dw;
        fmtBannerTitle_ = CreateTrimmedFormat(ui.dw, 17.0f, DWRITE_FONT_WEIGHT_BOLD,      &ellipsisSigns_[0]);
        fmtBannerSub_   = CreateTrimmedFormat(ui.dw, 11.4f, DWRITE_FONT_WEIGHT_REGULAR,   &ellipsisSigns_[1]);
        fmtPillBold_    = CreateTrimmedFormat(ui.dw, 10.4f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &ellipsisSigns_[2]);
        fmtActionBtn_   = CreateTrimmedFormat(ui.dw, 12.2f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &ellipsisSigns_[3]);
        fmtTierLabel_   = CreateTrimmedFormat(ui.dw, 12.2f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &ellipsisSigns_[4]);
        fmtCardTitle_   = CreateTrimmedFormat(ui.dw, 12.8f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &ellipsisSigns_[5]);
        fmtCardDetail_  = CreateTrimmedFormat(ui.dw, 11.2f, DWRITE_FONT_WEIGHT_REGULAR,   &ellipsisSigns_[6]);
        fmtSubCheck_    = CreateTrimmedFormat(ui.dw, 11.0f, DWRITE_FONT_WEIGHT_MEDIUM,    &ellipsisSigns_[7]);

        if (fmtBannerTitle_) {
            const float w = MeasureStaticWidth(ui.dw, L"HYPERCORE EXTREME", fmtBannerTitle_);
            if (w > 20.0f) {
                cachedBannerTitleW_ = w;
            }
        }
        if (fmtPillBold_) {
            for (size_t i = 0; i < kModuleSpecs.size(); ++i) {
                if (kModuleSpecs[i].rightTag != nullptr) {
                    const float w = MeasureStaticWidth(ui.dw, kModuleSpecs[i].rightTag, fmtPillBold_);
                    if (w > 12.0f) {
                        cachedRightTagWidths_[i] = w + 6.0f;
                    }
                }
            }
            const float appliedW = MeasureStaticWidth(ui.dw, L"Đã áp dụng", fmtPillBold_);
            if (appliedW > 12.0f) {
                cachedAppliedBadgeW_ = appliedW + 16.0f;
            }
            const float tamperW = MeasureStaticWidth(ui.dw, L"Tamper bật", fmtPillBold_);
            if (tamperW > 12.0f) {
                cachedTamperTagW_ = tamperW + 6.0f;
            }
            const float prioW = MeasureStaticWidth(ui.dw, L"Priority BẬT", fmtPillBold_);
            if (prioW > 12.0f) {
                cachedPriorityBadgeW_ = prioW + 16.0f;
            }
        }
    }
}

void HyperCoreSubView::EnsureDeviceResources(const UiResources& ui) noexcept {
    if (!ui.rt) {
        return;
    }
    if (cachedRt_ == ui.rt && brBannerBg_ && brPrimaryGrad_ && brPrimaryGradHover_ && brToggleOn_) {
        return;
    }

    ReleaseDeviceResources();
    cachedRt_           = ui.rt;
    brBannerBg_         = CreateTwoStopGradient(ui.rt, Theme::HC36_BANNER_TOP, Theme::HC36_BANNER_BOT);
    brPrimaryGrad_      = CreateTwoStopGradient(ui.rt, Theme::AUTH36_BTN_GRAD_START, Theme::AUTH36_BTN_GRAD_END);
    brPrimaryGradHover_ = CreateTwoStopGradient(ui.rt, Theme::ACCENT_PRESSED, Theme::ACCENT_HOVER);
    brToggleOn_         = CreateTwoStopGradient(ui.rt, Theme::TOGGLE_ON_TOP, Theme::TOGGLE_ON_DEEP_BOT);
}

void HyperCoreSubView::ReleaseIndependentResources() noexcept {
    for (auto*& sign : ellipsisSigns_) {
        SafeRelease(sign);
    }
    SafeRelease(fmtSubCheck_);
    SafeRelease(fmtCardDetail_);
    SafeRelease(fmtCardTitle_);
    SafeRelease(fmtTierLabel_);
    SafeRelease(fmtActionBtn_);
    SafeRelease(fmtPillBold_);
    SafeRelease(fmtBannerSub_);
    SafeRelease(fmtBannerTitle_);
    cachedDw_ = nullptr;

    SafeRelease(checkGeo_);
    SafeRelease(spinnerArcGeo_);
    SafeRelease(powerArcGeo_);
    SafeRelease(hexInnerGeo_);
    SafeRelease(hexOuterGeo_);
    SafeRelease(cachedRoundStroke_);
    cachedFactory_ = nullptr;
}

void HyperCoreSubView::ReleaseDeviceResources() noexcept {
    SafeRelease(brToggleOn_);
    SafeRelease(brPrimaryGradHover_);
    SafeRelease(brPrimaryGrad_);
    SafeRelease(brBannerBg_);
    cachedRt_ = nullptr;
}

// ============================================================================
// Responsive Zero-Scrollbar Layout & Hit Testing
// ============================================================================

HyperCoreSubView::LayoutMetrics HyperCoreSubView::ComputeLayout(const D2D1_RECT_F& bounds) const noexcept {
    LayoutMetrics m{};
    const float w = (std::max)(480.0f, bounds.right - bounds.left);
    const float h = (std::max)(420.0f, bounds.bottom - bounds.top);
    const bool compact = (h < 600.0f);

    const float rowGap   = compact ? 8.0f : 10.0f;
    const float bannerH  = compact ? 98.0f : 108.0f;
    const float tierBarH = compact ? 38.0f : 42.0f;
    const float actionH  = compact ? 46.0f : 50.0f;

    float y = bounds.top;

    // 1. Top HYPERCORE EXTREME Banner (r = 14px)
    m.bannerRect = D2D1::RectF(bounds.left, y, bounds.right, y + bannerH);
    const float bannerCy = (m.bannerRect.top + m.bannerRect.bottom) * 0.5f;
    m.badgeRect = D2D1::RectF(
        m.bannerRect.left + 16.0f,
        bannerCy - 21.0f,
        m.bannerRect.left + 16.0f + 42.0f,
        bannerCy + 21.0f
    );

    const float ctaW = (w >= 940.0f) ? 166.0f : 152.0f;
    const float ctaH = 42.0f;
    m.bannerBtnRect = D2D1::RectF(
        m.bannerRect.right - 16.0f - ctaW,
        bannerCy - ctaH * 0.5f,
        m.bannerRect.right - 16.0f,
        bannerCy + ctaH * 0.5f
    );

    // Center-right 3 real live telemetry chips stacked cleanly (Processes / Power Scheme / GPU)
    const float chipW = (w >= 950.0f) ? 246.0f : 216.0f;
    const float chipR = m.bannerBtnRect.left - 12.0f;
    const float chipL = chipR - chipW;
    const float chipH = compact ? 22.0f : 24.0f;
    const float chipGap = compact ? 4.0f : 5.0f;
    const float chipTop = bannerCy - (chipH * 3.0f + chipGap * 2.0f) * 0.5f;
    m.bannerProcChipRect  = D2D1::RectF(chipL, chipTop, chipR, chipTop + chipH);
    m.bannerPowerChipRect = D2D1::RectF(chipL, chipTop + chipH + chipGap, chipR, chipTop + chipH * 2.0f + chipGap);
    m.bannerGpuChipRect   = D2D1::RectF(
        chipL,
        chipTop + (chipH + chipGap) * 2.0f,
        chipR,
        chipTop + chipH * 3.0f + chipGap * 2.0f
    );

    y += bannerH + rowGap;

    // 2. 3-Tier Selector Row (Cơ bản | Trung bình | Cao — 54–70 Processes)
    m.tierBarRect = D2D1::RectF(bounds.left, y, bounds.right, y + tierBarH);
    constexpr float kTierPad = 4.0f;
    constexpr float kTierGap = 6.0f;
    const float tierInnerW = (std::max)(240.0f, (m.tierBarRect.right - m.tierBarRect.left) - kTierPad * 2.0f);
    const float tierBtnW   = (tierInnerW - kTierGap * 2.0f) / 3.0f;
    for (int i = 0; i < 3; ++i) {
        const float x0 = m.tierBarRect.left + kTierPad + static_cast<float>(i) * (tierBtnW + kTierGap);
        const float x1 = (i == 2) ? (m.tierBarRect.right - kTierPad) : (x0 + tierBtnW);
        m.tierBtnRects[static_cast<size_t>(i)] = D2D1::RectF(
            x0,
            m.tierBarRect.top + kTierPad,
            x1,
            m.tierBarRect.bottom - kTierPad
        );
    }

    y += tierBarH + rowGap;

    // 3. 2x3 Grid of 6 Independent Deep Module Cards (2 cols x 3 rows)
    const float actionBarTop = (std::max)(y + 236.0f, bounds.bottom - actionH);
    const float gridTop      = y;
    const float gridBottom   = actionBarTop - rowGap;
    const float gridH        = (std::max)(210.0f, gridBottom - gridTop);
    const float cardGapX     = compact ? 10.0f : 12.0f;
    const float cardGapY     = compact ? 8.0f : 10.0f;
    const float cardW        = (w - cardGapX) * 0.5f;
    const float cardH        = (gridH - cardGapY * 2.0f) / 3.0f;

    constexpr float kToggleW = 38.0f;
    constexpr float kToggleH = 21.0f;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 2; ++c) {
            const size_t idx = static_cast<size_t>(r * 2 + c);
            const float x0 = bounds.left + static_cast<float>(c) * (cardW + cardGapX);
            const float x1 = (c == 1) ? bounds.right : (x0 + cardW);
            const float y0 = gridTop + static_cast<float>(r) * (cardH + cardGapY);
            const float y1 = (r == 2) ? gridBottom : (y0 + cardH);
            const D2D1_RECT_F card = D2D1::RectF(x0, y0, x1, y1);
            m.cardRects[idx] = card;

            const float headTop = card.top + (compact ? 9.0f : 11.0f);
            m.cardToggleRects[idx] = D2D1::RectF(
                card.right - 13.0f - kToggleW,
                headTop,
                card.right - 13.0f,
                headTop + kToggleH
            );

            const float footBot = card.bottom - (compact ? 5.0f : 6.0f);
            const float footTop = footBot - 22.0f;
            const float padL    = card.left + 15.0f;
            const float padR    = card.right - 13.0f;

            if (idx == 0u) {
                // Card 1: Gỡ OneDrive (leaves clean space for "28+ App UWP" / "Đã áp dụng")
                m.cardSubCheckARects[idx] = D2D1::RectF(padL, footTop, (std::min)(padR - 96.0f, padL + 114.0f), footBot);
            } else if (idx == 1u) {
                // Card 2: Tắt Spooler + Tắt Windows Update nền (leaves clean space for "54–70 Proc")
                const float wA = 96.0f;
                const float wB = (cardW >= 460.0f) ? 170.0f : 158.0f;
                m.cardSubCheckARects[idx] = D2D1::RectF(padL, footTop, padL + wA, footBot);
                const float bL = padL + wA + 8.0f;
                m.cardSubCheckBRects[idx] = D2D1::RectF(bL, footTop, (std::min)(padR - 86.0f, bL + wB), footBot);
            } else if (idx == 2u) {
                // Card 3: Policy Defender + Tắt Hypervisor (leaves full room for "Cần khởi động lại" / WSL badge)
                const float wA = 112.0f;
                const float wB = 106.0f;
                m.cardSubCheckARects[idx] = D2D1::RectF(padL, footTop, padL + wA, footBot);
                const float bL = padL + wA + 8.0f;
                m.cardSubCheckBRects[idx] = D2D1::RectF(bL, footTop, (std::min)(padR - 114.0f, bL + wB), footBot);
            } else if (idx == 3u) {
                // Card 4: Dynamic Priority Win32 toggle pill right after "0% CPU ảo" badge (width 78 + 8 = 86px)
                const float aL = padL + 86.0f;
                m.cardSubCheckARects[idx] = D2D1::RectF(aL, footTop, (std::min)(padR - 94.0f, aL + 168.0f), footBot);
            } else if (idx == 5u) {
                // Card 6: Tắt Hibernation + Double-Locked NIC Driver control + full "RAMMap + Sync64" pill (ZERO truncation!)
                const float wA = 108.0f;
                m.cardSubCheckARects[idx] = D2D1::RectF(padL, footTop, padL + wA, footBot);
                const float bL = padL + wA + 8.0f;
                const float reserveRight = (std::max)(114.0f, cachedRightTagWidths_[5] + 6.0f);
                const float desiredB = IsNicLockedOnCurrentProfile() ? 158.0f : 140.0f;
                const float maxBR = (std::max)(bL + 96.0f, padR - reserveRight);
                m.cardSubCheckBRects[idx] = D2D1::RectF(bL, footTop, (std::min)(maxBR, bL + desiredB), footBot);
            }
        }
    }

    // 4. Bottom Action Bar (+ Tạo điểm VSS trước | Khôi phục gốc 100% | Áp dụng cấu hình đã chọn)
    m.actionBarRect = D2D1::RectF(bounds.left, actionBarTop, bounds.right, actionBarTop + actionH);
    const float barCy = (m.actionBarRect.top + m.actionBarRect.bottom) * 0.5f;
    constexpr float kActBtnH = 34.0f;
    const float btnTop = barCy - kActBtnH * 0.5f;
    const float btnBot = barCy + kActBtnH * 0.5f;

    const float vssW      = (w >= 920.0f) ? 204.0f : 186.0f;
    const float applyW    = (w >= 920.0f) ? 202.0f : 186.0f;
    const float rollbackW = (w >= 920.0f) ? 162.0f : 148.0f;

    m.vssBtnRect = D2D1::RectF(m.actionBarRect.left + 12.0f, btnTop, m.actionBarRect.left + 12.0f + vssW, btnBot);
    m.applyBtnRect = D2D1::RectF(m.actionBarRect.right - 12.0f - applyW, btnTop, m.actionBarRect.right - 12.0f, btnBot);
    m.rollbackBtnRect = D2D1::RectF(
        m.applyBtnRect.left - 10.0f - rollbackW,
        btnTop,
        m.applyBtnRect.left - 10.0f,
        btnBot
    );

    return m;
}

HyperCoreSubView::HitTarget HyperCoreSubView::HitTest(float x,
                                                      float y,
                                                      const LayoutMetrics& m) const noexcept {
    if (draw::PointInRect(x, y, m.bannerBtnRect)) {
        return {HitKind::BannerToggleBtn, 0};
    }
    for (int i = 0; i < 3; ++i) {
        if (draw::PointInRect(x, y, m.tierBtnRects[static_cast<size_t>(i)])) {
            return {HitKind::TierBtn, i};
        }
    }
    for (int i = 0; i < 6; ++i) {
        const size_t idx = static_cast<size_t>(i);
        if (HasSubCheckA(i) && draw::PointInRect(x, y, m.cardSubCheckARects[idx])) {
            return {HitKind::ModuleSubCheckA, i};
        }
        if (HasSubCheckB(i) && draw::PointInRect(x, y, m.cardSubCheckBRects[idx])) {
            return {HitKind::ModuleSubCheckB, i};
        }
        if (draw::PointInRect(x, y, m.cardRects[idx])) {
            return {HitKind::ModuleCard, i};
        }
    }
    if (draw::PointInRect(x, y, m.vssBtnRect)) {
        return {HitKind::BottomVssBtn, 0};
    }
    if (draw::PointInRect(x, y, m.rollbackBtnRect)) {
        return {HitKind::BottomRollbackBtn, 0};
    }
    if (draw::PointInRect(x, y, m.applyBtnRect)) {
        return {HitKind::BottomApplyBtn, 0};
    }
    return {};
}

bool HyperCoreSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitTarget next = HitTest(x, y, m);
    if (next != hover_) {
        hover_ = next;
        return true;
    }
    return false;
}

bool HyperCoreSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    if (busy_) {
        return false;
    }
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitTarget hit = HitTest(x, y, m);
    hover_   = hit;
    pressed_ = hit;
    return hit.kind != HitKind::None;
}

bool HyperCoreSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    const HitTarget wasPressed = pressed_;
    pressed_ = {};
    if (busy_ || wasPressed.kind == HitKind::None) {
        return false;
    }
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitTarget hit = HitTest(x, y, m);
    hover_ = hit;
    if (hit != wasPressed) {
        return true;
    }

    switch (hit.kind) {
        case HitKind::BannerToggleBtn:
            if (!status_.active) {
                if (CountSelectedModules() == 0) {
                    selection_ = DeepKernelSelection::ForTier(selection_.tier);
                }
                if (IsNicLockedOnCurrentProfile()) {
                    selection_.subDesktopLanNicTuning = false;
                }
                if (callbacks_.onApplySelection) {
                    callbacks_.onApplySelection(selection_);
                }
            } else {
                if (callbacks_.onRollbackAll) {
                    callbacks_.onRollbackAll();
                }
            }
            return true;

        case HitKind::TierBtn:
            if (hit.index >= 0 && hit.index < 3) {
                selection_ = DeepKernelSelection::ForTier(static_cast<DeepKernelTier>(hit.index));
                if (IsNicLockedOnCurrentProfile()) {
                    selection_.subDesktopLanNicTuning = false;
                }
                userEditedSelection_ = true;
                return true;
            }
            break;

        case HitKind::ModuleSubCheckA:
            if (hit.index >= 0 && hit.index < 6 && HasSubCheckA(hit.index)) {
                ToggleSubCheckA(hit.index);
                return true;
            }
            break;

        case HitKind::ModuleSubCheckB:
            if (hit.index >= 0 && hit.index < 6 && HasSubCheckB(hit.index)) {
                ToggleSubCheckB(hit.index);
                return true;
            }
            break;

        case HitKind::ModuleCard:
            if (hit.index >= 0 && hit.index < 6) {
                ToggleModule(hit.index);
                return true;
            }
            break;

        case HitKind::BottomVssBtn:
            if (callbacks_.onCreateVssBefore) {
                callbacks_.onCreateVssBefore();
            }
            return true;

        case HitKind::BottomRollbackBtn:
            if (CanRollback() && callbacks_.onRollbackAll) {
                callbacks_.onRollbackAll();
            }
            return true;

        case HitKind::BottomApplyBtn:
            if (CountSelectedModules() > 0 && callbacks_.onApplySelection) {
                if (IsNicLockedOnCurrentProfile()) {
                    selection_.subDesktopLanNicTuning = false;
                }
                callbacks_.onApplySelection(selection_);
            }
            return true;

        default:
            break;
    }

    return false;
}

// ============================================================================
// Crisp Vector Icons (ZERO Lightning Icons!)
// ============================================================================

void HyperCoreSubView::DrawCoreHexBadgeIcon(const UiResources& ui,
                                            float cx,
                                            float cy,
                                            const D2D1_COLOR_F& color) const noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }

    draw::FillCircle(ui, cx, cy, 15.0f, Theme::WithAlpha(color, 0.13f));
    draw::FillCircle(ui, cx, cy, 8.5f, Theme::WithAlpha(color, 0.10f));

    D2D1_MATRIX_3X2_F prevXf{};
    ui.rt->GetTransform(&prevXf);
    ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * prevXf);

    if (hexOuterGeo_) {
        ui.brush->SetColor(eff);
        ui.rt->DrawGeometry(hexOuterGeo_, ui.brush, 1.75f, cachedRoundStroke_);
    }
    if (hexInnerGeo_) {
        ui.brush->SetColor(Theme::WithAlpha(eff, eff.a * 0.90f));
        ui.rt->DrawGeometry(hexInnerGeo_, ui.brush, 1.4f, cachedRoundStroke_);
    }
    ui.brush->SetColor(eff);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 2.1f, 2.1f), ui.brush);

    ui.rt->SetTransform(prevXf);
}

void HyperCoreSubView::DrawPowerRingIcon(const UiResources& ui,
                                         float cx,
                                         float cy,
                                         const D2D1_COLOR_F& color) const noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    D2D1_MATRIX_3X2_F prevXf{};
    ui.rt->GetTransform(&prevXf);
    ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * prevXf);

    ui.brush->SetColor(eff);
    if (powerArcGeo_) {
        ui.rt->DrawGeometry(powerArcGeo_, ui.brush, 1.85f, cachedRoundStroke_);
    }
    ui.rt->DrawLine(D2D1::Point2F(0.0f, -6.8f), D2D1::Point2F(0.0f, -1.4f), ui.brush, 1.85f, cachedRoundStroke_);

    ui.rt->SetTransform(prevXf);
}

void HyperCoreSubView::DrawBusySpinnerIcon(const UiResources& ui,
                                           float cx,
                                           float cy,
                                           const D2D1_COLOR_F& color) const noexcept {
    if (!ui.rt || !ui.brush || !spinnerArcGeo_) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    draw::DrawCircle(ui, cx, cy, 5.8f, Theme::WithAlpha(color, 0.25f), 1.85f);

    D2D1_MATRIX_3X2_F prevXf{};
    ui.rt->GetTransform(&prevXf);
    ui.rt->SetTransform(
        D2D1::Matrix3x2F::Rotation(busySpinnerDeg_, D2D1::Point2F(0.0f, 0.0f)) *
        D2D1::Matrix3x2F::Translation(cx, cy) *
        prevXf
    );
    ui.brush->SetColor(eff);
    ui.rt->DrawGeometry(spinnerArcGeo_, ui.brush, 1.85f, cachedRoundStroke_);
    ui.rt->SetTransform(prevXf);
}

void HyperCoreSubView::DrawCheckMark(const UiResources& ui,
                                     float cx,
                                     float cy,
                                     const D2D1_COLOR_F& color) const noexcept {
    if (!ui.rt || !ui.brush || !checkGeo_) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    D2D1_MATRIX_3X2_F prevXf{};
    ui.rt->GetTransform(&prevXf);
    ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * prevXf);
    ui.brush->SetColor(eff);
    ui.rt->DrawGeometry(checkGeo_, ui.brush, 1.7f, cachedRoundStroke_);
    ui.rt->SetTransform(prevXf);
}

void HyperCoreSubView::DrawModuleToggle(const UiResources& ui,
                                        const D2D1_RECT_F& rect,
                                        bool checked,
                                        bool hovered) const noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float h      = rect.bottom - rect.top;
    const float radius = h * 0.5f;
    const float alpha  = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);

    if (checked) {
        if (brToggleOn_) {
            brToggleOn_->SetStartPoint(D2D1::Point2F(rect.left, rect.top));
            brToggleOn_->SetEndPoint(D2D1::Point2F(rect.left, rect.bottom));
            brToggleOn_->SetOpacity(busy_ ? alpha * 0.55f : alpha);
            ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brToggleOn_);
        } else {
            draw::FillRoundRect(ui, rect, radius, hovered ? Theme::ACCENT_HOVER : Theme::ACCENT_PRIMARY);
        }
    } else {
        draw::FillRoundRect(ui, rect, radius, Theme::TOGGLE_OFF_BG);
        draw::DrawRoundRect(ui, rect, radius, hovered ? Theme::BORDER_ACTIVE : Theme::TOGGLE_OFF_BORDER, 1.0f);
    }

    const float thumbR = (std::max)(2.0f, (h - 6.0f) * 0.5f);
    const float cy     = (rect.top + rect.bottom) * 0.5f;
    const float cx     = checked ? (rect.right - radius) : (rect.left + radius);
    draw::FillCircle(ui, cx, cy, thumbR, Theme::TEXT_ON_ACCENT);
    if (!checked) {
        draw::DrawCircle(ui, cx, cy, thumbR, Theme::TOGGLE_OFF_BORDER, 1.0f);
    }
}

void HyperCoreSubView::DrawSubCheckbox(const UiResources& ui,
                                       const D2D1_RECT_F& rect,
                                       const wchar_t* label,
                                       bool checked,
                                       bool hovered,
                                       float footCy) const noexcept {
    if (!label || rect.right <= rect.left + 16.0f) {
        return;
    }
    constexpr float kBoxSz = 14.5f;
    const D2D1_RECT_F boxR = D2D1::RectF(
        rect.left,
        footCy - kBoxSz * 0.5f,
        rect.left + kBoxSz,
        footCy + kBoxSz * 0.5f
    );
    if (checked) {
        draw::FillRoundRect(ui, boxR, 4.0f, Theme::ACCENT_PRIMARY);
        DrawCheckMark(ui, (boxR.left + boxR.right) * 0.5f, (boxR.top + boxR.bottom) * 0.5f, Theme::TEXT_ON_ACCENT);
    } else {
        draw::FillRoundRect(ui, boxR, 4.0f, hovered ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD);
        draw::DrawRoundRect(ui, boxR, 4.0f, hovered ? Theme::ACCENT_PRIMARY : Theme::AUTH36_INPUT_BORDER, 1.2f);
    }
    draw::DrawTextClipped(
        ui,
        label,
        fmtSubCheck_ ? fmtSubCheck_ : ui.fontSmall,
        D2D1::RectF(boxR.right + 5.0f, rect.top, rect.right, rect.bottom),
        checked ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
}

// ============================================================================
// Rendering (ZERO Per-Frame D2D/DWrite Allocations, ZERO PushLayer!)
// ============================================================================

void HyperCoreSubView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush || bounds.right <= bounds.left || bounds.bottom <= bounds.top) {
        return;
    }

    EnsureIndependentResources(ui);
    EnsureDeviceResources(ui);

    const LayoutMetrics m = ComputeLayout(bounds);

    const D2D1_ANTIALIAS_MODE prevAa = ui.rt->GetAntialiasMode();
    ui.rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    RenderBanner(ui, m);
    RenderTierSelector(ui, m);
    RenderModuleCards(ui, m);
    RenderBottomActionBar(ui, m);

    ui.rt->SetAntialiasMode(prevAa);
}

void HyperCoreSubView::RenderBanner(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.bannerRect;
    constexpr float kBannerRadius = 14.0f;
    const float alpha = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);

    // 1. HC36_BANNER_TOP -> HC36_BANNER_BOT gradient surface
    if (brBannerBg_) {
        brBannerBg_->SetStartPoint(D2D1::Point2F(r.left, r.top));
        brBannerBg_->SetEndPoint(D2D1::Point2F(r.left, r.bottom));
        brBannerBg_->SetOpacity(alpha);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(r, kBannerRadius, kBannerRadius), brBannerBg_);
    } else {
        draw::FillRoundRect(ui, r, kBannerRadius, Theme::HC36_BANNER_TOP);
    }

    const D2D1_COLOR_F bannerBorder = status_.active ? Theme::HC32_BANNER_BORDER_ON : Theme::HC32_BANNER_BORDER;
    draw::DrawRoundRect(ui, r, kBannerRadius, bannerBorder, 1.25f);

    // 2. 4 delicate Cyan/Emerald L-brackets
    constexpr float kInset = 8.0f;
    constexpr float kArm   = 9.0f;
    const D2D1_COLOR_F cornerCol = status_.active
        ? Theme::WithAlpha(Theme::HC36_PROC_GREEN, 0.85f)
        : Theme::HC32_CORNER_CYAN;
    DrawCornerBracket(ui, r.left + kInset,  r.top + kInset,     kArm,  kArm, cornerCol, cachedRoundStroke_);
    DrawCornerBracket(ui, r.right - kInset, r.top + kInset,    -kArm,  kArm, cornerCol, cachedRoundStroke_);
    DrawCornerBracket(ui, r.left + kInset,  r.bottom - kInset,  kArm, -kArm, cornerCol, cachedRoundStroke_);
    DrawCornerBracket(ui, r.right - kInset, r.bottom - kInset, -kArm, -kArm, cornerCol, cachedRoundStroke_);

    // 3. Left 42x42 Core Hex Badge (ZERO lightning!)
    const D2D1_COLOR_F glowCol = status_.active ? Theme::HC36_PROC_GREEN : Theme::HC32_BADGE_GLOW_OFF;
    draw::FillRoundRect(ui, m.badgeRect, 11.0f, Theme::HC32_BADGE_BG);
    draw::DrawRoundRect(ui, m.badgeRect, 11.0f, Theme::WithAlpha(glowCol, 0.45f), 1.0f);
    DrawCoreHexBadgeIcon(
        ui,
        (m.badgeRect.left + m.badgeRect.right) * 0.5f,
        (m.badgeRect.top + m.badgeRect.bottom) * 0.5f,
        glowCol
    );

    // 4. Left Title + Status Pill + Exact 3-Profile Hardware Badge + Subtitle
    const float textLeft  = m.badgeRect.right + 13.0f;
    const float textRight = (std::max)(textLeft + 140.0f, m.bannerProcChipRect.left - 12.0f);
    const float bannerH   = r.bottom - r.top;
    const float row1Top   = r.top + ((bannerH >= 104.0f) ? 12.0f : 9.0f);
    const float row1Bot   = row1Top + 23.0f;

    const D2D1_RECT_F titleRect = D2D1::RectF(
        textLeft,
        row1Top,
        (std::min)(textRight, textLeft + cachedBannerTitleW_ + 6.0f),
        row1Bot
    );
    draw::DrawTextClipped(
        ui,
        L"HYPERCORE EXTREME",
        fmtBannerTitle_ ? fmtBannerTitle_ : ui.fontTitle,
        titleRect,
        Theme::TEXT_ON_ACCENT,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    const float pillL = titleRect.right + 8.0f;
    constexpr float kStatusPillW = 80.0f;
    if (pillL + kStatusPillW <= textRight) {
        const D2D1_RECT_F sPill = D2D1::RectF(pillL, row1Top + 2.0f, pillL + kStatusPillW, row1Bot - 1.0f);
        if (status_.active) {
            draw::FillRoundRect(ui, sPill, 10.0f, Theme::HC32_PILL_ON_BG);
            draw::DrawRoundRect(ui, sPill, 10.0f, Theme::HC32_PILL_ON_BORDER, 1.0f);
            draw::FillCircle(ui, sPill.left + 9.5f, (sPill.top + sPill.bottom) * 0.5f, 2.6f, Theme::HC36_PROC_GREEN);
            draw::DrawTextClipped(
                ui,
                L"ĐANG BẬT",
                fmtPillBold_ ? fmtPillBold_ : ui.fontBadge,
                D2D1::RectF(sPill.left + 16.0f, sPill.top, sPill.right - 5.0f, sPill.bottom),
                Theme::HC32_PILL_ON_TEXT,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        } else {
            draw::FillRoundRect(ui, sPill, 10.0f, Theme::HC32_PILL_OFF_BG);
            draw::DrawRoundRect(ui, sPill, 10.0f, Theme::WithAlpha(Theme::HC32_PILL_OFF_TEXT, 0.28f), 1.0f);
            draw::DrawTextClipped(
                ui,
                L"CHƯA BẬT",
                fmtPillBold_ ? fmtPillBold_ : ui.fontBadge,
                sPill,
                Theme::HC32_PILL_OFF_TEXT,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        }
    }

    // Row 2: Exact 1 of 3 Profile Badges from HardwareProfileDetector::ProfileDisplayBadge
    const std::wstring profileBadge = !status_.hardwareBadge.empty()
        ? status_.hardwareBadge
        : HardwareProfileDetector::ProfileDisplayBadge(status_.machineProfile);
    const bool wifiLocked = IsNicLockedOnCurrentProfile();
    const float row2Top   = row1Bot + 5.0f;
    const float row2Bot   = row2Top + 23.0f;
    const D2D1_RECT_F profR = D2D1::RectF(textLeft, row2Top, textRight, row2Bot);
    draw::FillRoundRect(
        ui,
        profR,
        7.0f,
        wifiLocked ? Theme::HC32_BADGE_BG : Theme::HC32_PILL_ON_BG
    );
    draw::DrawRoundRect(
        ui,
        profR,
        7.0f,
        wifiLocked
            ? Theme::WithAlpha(Theme::HC32_CORNER_CYAN, 0.45f)
            : Theme::HC32_PILL_ON_BORDER,
        1.0f
    );
    const float profCy = (profR.top + profR.bottom) * 0.5f;
    if (wifiLocked) {
        icons::DrawLockMini(
            ui,
            D2D1::RectF(profR.left + 7.5f, profCy - 5.2f, profR.left + 18.0f, profCy + 5.2f),
            Theme::HC32_BADGE_GLOW_OFF
        );
    } else {
        draw::FillCircle(ui, profR.left + 12.0f, profCy, 3.0f, Theme::HC36_PROC_GREEN);
    }
    draw::DrawTextClipped(
        ui,
        profileBadge,
        fmtPillBold_ ? fmtPillBold_ : ui.fontBadge,
        D2D1::RectF(profR.left + 22.0f, profR.top, profR.right - 8.0f, profR.bottom),
        wifiLocked ? Theme::TEXT_ON_ACCENT : Theme::HC32_PILL_ON_TEXT,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // Row 3: Subtitle / Live busy status
    const std::wstring_view subText = (busy_ && !busyText_.empty())
        ? std::wstring_view(busyText_)
        : std::wstring_view(L"Tối ưu bền vững tầng sâu • Hoàn tác nguyên trạng 100%");
    draw::DrawTextClipped(
        ui,
        subText,
        fmtBannerSub_ ? fmtBannerSub_ : ui.fontSmall,
        D2D1::RectF(textLeft, row2Bot + 4.0f, textRight, r.bottom - 8.0f),
        Theme::HC32_BANNER_SUB,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // 5. Center-Right 3 Live Telemetry Chips (ZERO fake numbers, ellipsis-safe)
    {
        // Chip 1: Process Counter (Tiến trình: Baseline -> Hiện tại, HC36_PROC_GREEN when reduced)
        const D2D1_RECT_F& prR = m.bannerProcChipRect;
        const bool reduced =
            (status_.processCountBaseline > 0u &&
             status_.processCountCurrent > 0u &&
             status_.processCountCurrent < status_.processCountBaseline);
        std::wstring procText;
        if (status_.processCountBaseline > 0u && status_.processCountCurrent > 0u) {
            procText = L"Tiến trình: " + std::to_wstring(status_.processCountBaseline) +
                       L" → " + std::to_wstring(status_.processCountCurrent);
        } else if (status_.processCountCurrent > 0u) {
            procText = L"Tiến trình: " + std::to_wstring(status_.processCountCurrent);
        } else {
            procText = L"Tiến trình: Đang đo...";
        }

        draw::FillRoundRect(ui, prR, 7.0f, reduced ? Theme::HC32_PILL_ON_BG : Theme::HC32_BADGE_BG);
        draw::DrawRoundRect(
            ui,
            prR,
            7.0f,
            reduced ? Theme::HC32_PILL_ON_BORDER : Theme::WithAlpha(Theme::HC32_PILL_OFF_TEXT, 0.28f),
            1.0f
        );
        draw::FillCircle(
            ui,
            prR.left + 10.5f,
            (prR.top + prR.bottom) * 0.5f,
            2.8f,
            reduced ? Theme::HC36_PROC_GREEN : Theme::HC32_BADGE_GLOW_OFF
        );
        draw::DrawTextClipped(
            ui,
            procText,
            fmtPillBold_ ? fmtPillBold_ : ui.fontBadge,
            D2D1::RectF(prR.left + 19.0f, prR.top, prR.right - 7.0f, prR.bottom),
            reduced ? Theme::HC36_PROC_GREEN : Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        // Chip 2: Active Power Scheme Friendly Name
        const D2D1_RECT_F& pwR = m.bannerPowerChipRect;
        const std::wstring powerText = L"Nguồn: " + (status_.activePowerSchemeName.empty()
                                                         ? std::wstring(L"Đang đọc...")
                                                         : status_.activePowerSchemeName);
        draw::FillRoundRect(ui, pwR, 7.0f, Theme::HC32_BADGE_BG);
        draw::DrawRoundRect(ui, pwR, 7.0f, Theme::WithAlpha(Theme::HC32_CORNER_CYAN, 0.30f), 1.0f);
        draw::FillCircle(ui, pwR.left + 10.5f, (pwR.top + pwR.bottom) * 0.5f, 2.8f, Theme::HC32_CORNER_CYAN);
        draw::DrawTextClipped(
            ui,
            powerText,
            fmtPillBold_ ? fmtPillBold_ : ui.fontBadge,
            D2D1::RectF(pwR.left + 19.0f, pwR.top, pwR.right - 7.0f, pwR.bottom),
            Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        // Chip 3: Detected GPU Vendor
        const D2D1_RECT_F& gpR = m.bannerGpuChipRect;
        const std::wstring gpuText = L"GPU: " + (status_.gpuVendorLabel.empty()
                                                     ? std::wstring(L"Đang nhận diện...")
                                                     : status_.gpuVendorLabel);
        draw::FillRoundRect(ui, gpR, 7.0f, Theme::HC32_BADGE_BG);
        draw::DrawRoundRect(ui, gpR, 7.0f, Theme::WithAlpha(Theme::HC32_TIER1_ACCENT, 0.40f), 1.0f);
        draw::FillCircle(ui, gpR.left + 10.5f, (gpR.top + gpR.bottom) * 0.5f, 2.8f, Theme::ACCENT_PRIMARY);
        draw::DrawTextClipped(
            ui,
            gpuText,
            fmtPillBold_ ? fmtPillBold_ : ui.fontBadge,
            D2D1::RectF(gpR.left + 19.0f, gpR.top, gpR.right - 7.0f, gpR.bottom),
            Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // 6. Right Primary Toggle Pill (Bật HYPERCORE / Tắt & Khôi phục)
    const D2D1_RECT_F& btn = m.bannerBtnRect;
    constexpr float kBtnRadius = 11.0f;
    const bool btnHover = (!busy_ && hover_.kind == HitKind::BannerToggleBtn);
    const bool btnPress = (!busy_ && pressed_.kind == HitKind::BannerToggleBtn && btnHover);

    D2D1_RECT_F drawBtn = btn;
    if (btnPress) {
        drawBtn.top    += 1.0f;
        drawBtn.bottom += 1.0f;
    }

    const wchar_t* btnLabel = L"Bật HYPERCORE";
    D2D1_COLOR_F iconColor  = Theme::TEXT_ON_ACCENT;
    D2D1_COLOR_F labelColor = Theme::TEXT_ON_ACCENT;

    if (busy_) {
        draw::FillRoundRect(ui, drawBtn, kBtnRadius, Theme::HC32_PILL_OFF_BG);
        draw::DrawRoundRect(ui, drawBtn, kBtnRadius, Theme::HC32_BANNER_BORDER, 1.2f);
        btnLabel   = L"Đang xử lý...";
        iconColor  = Theme::HC32_BADGE_GLOW_OFF;
        labelColor = Theme::WithAlpha(Theme::TEXT_ON_ACCENT, 0.85f);
    } else if (!status_.active) {
        ID2D1LinearGradientBrush* grad = btnHover ? brPrimaryGradHover_ : brPrimaryGrad_;
        if (grad) {
            grad->SetStartPoint(D2D1::Point2F(drawBtn.left, drawBtn.top));
            grad->SetEndPoint(D2D1::Point2F(drawBtn.right, drawBtn.bottom));
            grad->SetOpacity(alpha);
            ui.rt->FillRoundedRectangle(D2D1::RoundedRect(drawBtn, kBtnRadius, kBtnRadius), grad);
        } else {
            draw::FillRoundRect(ui, drawBtn, kBtnRadius, Theme::AUTH36_BTN_GRAD_START);
        }
        if (btnHover) {
            draw::DrawRoundRect(ui, drawBtn, kBtnRadius, Theme::WithAlpha(Theme::TEXT_ON_ACCENT, 0.35f), 1.0f);
        }
        btnLabel = L"Bật HYPERCORE";
    } else if (btnHover) {
        draw::FillRoundRect(ui, drawBtn, kBtnRadius, Theme::HC32_BTN_STOP_BG);
        draw::DrawRoundRect(ui, drawBtn, kBtnRadius, Theme::HC32_BTN_STOP_BORDER, 1.4f);
        btnLabel  = L"Tắt & Khôi phục";
        iconColor = Theme::TEXT_ON_ACCENT;
    } else {
        draw::FillRoundRect(ui, drawBtn, kBtnRadius, Theme::HC32_BTN_ON_BG);
        draw::DrawRoundRect(ui, drawBtn, kBtnRadius, Theme::HC32_BTN_ON_BORDER, 1.4f);
        btnLabel  = L"Tắt & Khôi phục";
        iconColor = Theme::HC36_PROC_GREEN;
    }

    const float btnCy  = (drawBtn.top + drawBtn.bottom) * 0.5f;
    const float iconCx = drawBtn.left + 20.0f;
    if (busy_) {
        DrawBusySpinnerIcon(ui, iconCx, btnCy, iconColor);
    } else {
        DrawPowerRingIcon(ui, iconCx, btnCy, iconColor);
    }
    draw::DrawTextClipped(
        ui,
        btnLabel,
        fmtActionBtn_ ? fmtActionBtn_ : ui.fontBody,
        D2D1::RectF(drawBtn.left + 32.0f, drawBtn.top, drawBtn.right - 8.0f, drawBtn.bottom),
        labelColor,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
}

void HyperCoreSubView::RenderTierSelector(const UiResources& ui, const LayoutMetrics& m) const noexcept {
    draw::FillRoundRect(ui, m.tierBarRect, 12.0f, Theme::SET32_SEG_WRAP_BG);
    draw::DrawRoundRect(ui, m.tierBarRect, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

    for (int i = 0; i < 3; ++i) {
        const TierBtnSpec& spec   = kTierBtnSpecs[static_cast<size_t>(i)];
        const D2D1_RECT_F& btnR   = m.tierBtnRects[static_cast<size_t>(i)];
        const bool isSelected     = (selection_.tier == spec.tier);
        const bool isHovered      = (!busy_ && hover_.kind == HitKind::TierBtn && hover_.index == i);
        const D2D1_COLOR_F dotCol = TierDotColor(spec.tier);

        if (isSelected) {
            draw::FillRoundRect(ui, btnR, 9.0f, Theme::SET32_SEG_ACTIVE_BG);
            draw::DrawRoundRect(ui, btnR, 9.0f, Theme::WithAlpha(dotCol, 0.55f), 1.1f);
        } else if (isHovered) {
            draw::FillRoundRect(ui, btnR, 9.0f, Theme::BG_CARD);
            draw::DrawRoundRect(ui, btnR, 9.0f, Theme::BORDER_ACTIVE, 1.0f);
        }

        const float cy = (btnR.top + btnR.bottom) * 0.5f;
        draw::FillCircle(ui, btnR.left + 14.0f, cy, 3.5f, dotCol);

        constexpr float kTagW = 68.0f;
        constexpr float kTagH = 19.0f;
        const D2D1_RECT_F tagR = D2D1::RectF(
            btnR.right - 9.0f - kTagW,
            cy - kTagH * 0.5f,
            btnR.right - 9.0f,
            cy + kTagH * 0.5f
        );
        draw::FillRoundRect(ui, tagR, 6.0f, isSelected ? Theme::HC32_BADGE_BG : Theme::BG_CARD);
        draw::DrawTextClipped(
            ui,
            spec.tag,
            fmtPillBold_ ? fmtPillBold_ : ui.fontBadge,
            tagR,
            isSelected ? Theme::HC32_BADGE_GLOW_OFF : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        draw::DrawTextClipped(
            ui,
            spec.label,
            fmtTierLabel_ ? fmtTierLabel_ : ui.fontBody,
            D2D1::RectF(btnR.left + 25.0f, btnR.top, tagR.left - 8.0f, btnR.bottom),
            isSelected ? Theme::SET32_SEG_ACTIVE_TEXT : Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }
}

void HyperCoreSubView::RenderModuleCards(const UiResources& ui, const LayoutMetrics& m) const noexcept {
    constexpr float kCardRadius = 12.0f;

    for (int i = 0; i < 6; ++i) {
        const size_t idx         = static_cast<size_t>(i);
        const ModuleCardSpec& sp = kModuleSpecs[idx];
        const D2D1_RECT_F& card  = m.cardRects[idx];
        const D2D1_RECT_F& togR  = m.cardToggleRects[idx];

        const bool selected    = IsModuleSelected(i);
        const bool applied     = IsModuleApplied(i);
        const bool cardHover   = (!busy_ && hover_.index == i &&
                                  (hover_.kind == HitKind::ModuleCard ||
                                   hover_.kind == HitKind::ModuleSubCheckA ||
                                   hover_.kind == HitKind::ModuleSubCheckB));
        const bool toggleHover = (!busy_ && hover_.index == i && hover_.kind == HitKind::ModuleCard);
        const float cardH      = card.bottom - card.top;
        const bool compact     = (cardH < 114.0f);

        // 1. Crisp white card surface (#FFFFFF) + 1px semantic border
        draw::FillRoundRect(ui, card, kCardRadius, Theme::BG_CARD);
        const D2D1_COLOR_F borderCol = applied
            ? Theme::HC32_BTN_ON_BORDER
            : (selected
                   ? (cardHover ? Theme::ACCENT_HOVER : Theme::CARD_BENTO_ON_BORDER)
                   : (cardHover ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT));
        draw::DrawRoundRect(ui, card, kCardRadius, borderCol, (applied || selected) ? 1.25f : 1.0f);

        // 2. Left 3px status accent bar
        if (applied || selected) {
            const D2D1_RECT_F bar = D2D1::RectF(
                card.left + 1.5f,
                card.top + 11.0f,
                card.left + 4.5f,
                card.bottom - 11.0f
            );
            draw::FillRoundRect(
                ui,
                bar,
                1.5f,
                applied ? Theme::HC32_SIDEBAR_ACTIVE_DOT : Theme::ACCENT_PRIMARY
            );
        }

        const float padL = card.left + 15.0f;
        const float padR = card.right - 13.0f;

        // 3. Header row: Status Dot + Ellipsis-Trimmed Title + optional amber "Nâng cao" pill (Card 3) + Right Toggle
        const float headCy = (togR.top + togR.bottom) * 0.5f;
        const D2D1_COLOR_F dotCol = applied
            ? Theme::HC32_SIDEBAR_ACTIVE_DOT
            : (selected ? Theme::ACCENT_PRIMARY : Theme::TEXT_MUTED);
        draw::FillCircle(ui, padL + 4.0f, headCy, 3.5f, dotCol);

        float titleMaxR = togR.left - 8.0f;
        if (i == 2) {
            constexpr float kAdvW = 62.0f;
            const D2D1_RECT_F advR = D2D1::RectF(
                togR.left - 8.0f - kAdvW,
                headCy - 9.5f,
                togR.left - 8.0f,
                headCy + 9.5f
            );
            draw::DrawPastelBadge(ui, advR, L"Nâng cao", Theme::STATUS_WARN_BG, Theme::STATUS_WARN, 6.0f);
            titleMaxR = advR.left - 6.0f;
        }

        draw::DrawTextClipped(
            ui,
            sp.title,
            fmtCardTitle_ ? fmtCardTitle_ : ui.fontCardTitle,
            D2D1::RectF(padL + 14.0f, togR.top - 1.0f, titleMaxR, togR.bottom + 1.0f),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        DrawModuleToggle(ui, togR, selected, toggleHover);

        // 4. Detail line (ellipsis-trimmed)
        const float footH     = compact ? 27.0f : 30.0f;
        const float divY      = card.bottom - footH - 2.0f;
        const float detailTop = togR.bottom + (compact ? 3.0f : 5.0f);
        const float detailBot = (std::max)(detailTop + 16.0f, divY - 3.0f);
        draw::DrawTextClipped(
            ui,
            sp.detail,
            fmtCardDetail_ ? fmtCardDetail_ : ui.fontSmall,
            D2D1::RectF(padL, detailTop, padR, detailBot),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        // 5. Footer divider + Interactive Sub-Options / Semantic Badges / Double-Locked NIC Control
        draw::DrawLine(ui, padL, divY, padR, divY, Theme::DIVIDER_SOFT, 1.0f);
        const float footTop = divY + 2.0f;
        const float footBot = card.bottom - (compact ? 4.0f : 5.0f);
        const float footCy  = (footTop + footBot) * 0.5f;
        float leftCursor    = padL;

        if (i == 0) {
            // Card 1: Gỡ OneDrive
            const D2D1_RECT_F& subA = m.cardSubCheckARects[idx];
            const bool hovA = (!busy_ && hover_.kind == HitKind::ModuleSubCheckA && hover_.index == i);
            DrawSubCheckbox(ui, subA, sp.subCheckALabel, IsSubCheckAEnabled(i), hovA, footCy);
            leftCursor = subA.right + 6.0f;
        } else if (i == 1) {
            // Card 2: Tắt Spooler + Tắt Windows Update nền
            const D2D1_RECT_F& subA = m.cardSubCheckARects[idx];
            const D2D1_RECT_F& subB = m.cardSubCheckBRects[idx];
            const bool hovA = (!busy_ && hover_.kind == HitKind::ModuleSubCheckA && hover_.index == i);
            const bool hovB = (!busy_ && hover_.kind == HitKind::ModuleSubCheckB && hover_.index == i);
            DrawSubCheckbox(ui, subA, sp.subCheckALabel, IsSubCheckAEnabled(i), hovA, footCy);
            DrawSubCheckbox(ui, subB, sp.subCheckBLabel, IsSubCheckBEnabled(i), hovB, footCy);
            leftCursor = subB.right + 6.0f;
        } else if (i == 2) {
            // Card 3: Policy Defender + Tắt Hypervisor (+ amber warning pill when WSL/Docker detected)
            const D2D1_RECT_F& subA = m.cardSubCheckARects[idx];
            const D2D1_RECT_F& subB = m.cardSubCheckBRects[idx];
            const bool hovA = (!busy_ && hover_.kind == HitKind::ModuleSubCheckA && hover_.index == i);
            const bool hovB = (!busy_ && hover_.kind == HitKind::ModuleSubCheckB && hover_.index == i);
            DrawSubCheckbox(ui, subA, sp.subCheckALabel, IsSubCheckAEnabled(i), hovA, footCy);
            DrawSubCheckbox(ui, subB, sp.subCheckBLabel, IsSubCheckBEnabled(i), hovB, footCy);
            leftCursor = subB.right + 6.0f;
        } else if (i == 3) {
            // Card 4: Green badge "0% CPU ảo" + Interactive "Dynamic Priority Win32" toggle pill
            constexpr float kZeroW = 78.0f;
            const D2D1_RECT_F zR = D2D1::RectF(padL, footCy - 9.5f, padL + kZeroW, footCy + 9.5f);
            draw::DrawPastelBadge(
                ui,
                zR,
                L"0% CPU ảo",
                Theme::HC32_MON_ACTIVE_BG,
                Theme::BTN_OK_BORDER,
                Theme::HC32_MON_ACTIVE_TEXT,
                6.0f
            );

            const D2D1_RECT_F& dynR = m.cardSubCheckARects[idx];
            const bool dynOn  = selection_.modDynamicPriority;
            const bool dynHov = (!busy_ && hover_.kind == HitKind::ModuleSubCheckA && hover_.index == i);
            const D2D1_RECT_F pillR = D2D1::RectF(dynR.left, footCy - 9.5f, dynR.right, footCy + 9.5f);
            draw::FillRoundRect(
                ui,
                pillR,
                6.0f,
                dynOn ? Theme::HEADER_PILL_BG : (dynHov ? Theme::BG_SURFACE_HOVER : Theme::BG_SURFACE_SUBTLE)
            );
            draw::DrawRoundRect(
                ui,
                pillR,
                6.0f,
                dynOn ? Theme::HEADER_PILL_BORDER : (dynHov ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT),
                1.0f
            );
            if (dynOn) {
                DrawCheckMark(ui, pillR.left + 10.5f, footCy, Theme::HEADER_PILL_TEXT);
            } else {
                draw::DrawCircle(ui, pillR.left + 10.5f, footCy, 3.6f, Theme::TEXT_MUTED, 1.2f);
            }
            draw::DrawTextClipped(
                ui,
                sp.subCheckALabel,
                fmtPillBold_ ? fmtPillBold_ : ui.fontBadge,
                D2D1::RectF(pillR.left + 19.0f, pillR.top, pillR.right - 6.0f, pillR.bottom),
                dynOn ? Theme::HEADER_PILL_TEXT : Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
            leftCursor = pillR.right + 6.0f;
        } else if (i == 4) {
            // Card 5: Live detected GPU vendor badge
            const std::wstring_view gpuLbl = status_.gpuVendorLabel.empty()
                ? std::wstring_view(L"Đang nhận diện GPU")
                : std::wstring_view(status_.gpuVendorLabel);
            const float gpuPillW = (std::min)(padR - padL - 82.0f, 210.0f);
            if (gpuPillW >= 68.0f) {
                const D2D1_RECT_F gR = D2D1::RectF(padL, footCy - 9.5f, padL + gpuPillW, footCy + 9.5f);
                draw::FillRoundRect(ui, gR, 6.0f, Theme::HEADER_PILL_BG);
                draw::DrawRoundRect(ui, gR, 6.0f, Theme::HEADER_PILL_BORDER, 1.0f);
                draw::DrawTextClipped(
                    ui,
                    gpuLbl,
                    fmtPillBold_ ? fmtPillBold_ : ui.fontBadge,
                    D2D1::RectF(gR.left + 8.0f, gR.top, gR.right - 8.0f, gR.bottom),
                    Theme::HEADER_PILL_TEXT,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
                leftCursor = gR.right + 8.0f;
            }
        } else if (i == 5) {
            // Card 6: Tắt Hibernation + Double-Locked NIC Driver control
            const D2D1_RECT_F& subA = m.cardSubCheckARects[idx];
            const D2D1_RECT_F& subB = m.cardSubCheckBRects[idx];
            const bool hovA = (!busy_ && hover_.kind == HitKind::ModuleSubCheckA && hover_.index == i);
            const bool hovB = (!busy_ && hover_.kind == HitKind::ModuleSubCheckB && hover_.index == i);
            DrawSubCheckbox(ui, subA, sp.subCheckALabel, IsSubCheckAEnabled(i), hovA, footCy);

            if (IsNicLockedOnCurrentProfile()) {
                const D2D1_RECT_F lockR = D2D1::RectF(subB.left, footCy - 9.5f, subB.right, footCy + 9.5f);
                draw::FillRoundRect(ui, lockR, 6.0f, Theme::LOCK36_PILL_BG);
                draw::DrawRoundRect(
                    ui,
                    lockR,
                    6.0f,
                    hovB ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT,
                    1.0f
                );
                icons::DrawLockMini(
                    ui,
                    D2D1::RectF(lockR.left + 6.0f, footCy - 5.2f, lockR.left + 16.5f, footCy + 5.2f),
                    Theme::LOCK36_PILL_TEXT
                );
                const wchar_t* lockLbl = (status_.machineProfile == HyperCoreMachineProfile::DesktopWifi)
                    ? L"PC Wi-Fi • Khóa driver"
                    : L"Khóa Wi-Fi trên Laptop";
                draw::DrawTextClipped(
                    ui,
                    lockLbl,
                    fmtPillBold_ ? fmtPillBold_ : ui.fontBadge,
                    D2D1::RectF(lockR.left + 19.0f, lockR.top, lockR.right - 6.0f, lockR.bottom),
                    Theme::LOCK36_PILL_TEXT,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
            } else {
                DrawSubCheckbox(ui, subB, sp.subCheckBLabel, IsSubCheckBEnabled(i), hovB, footCy);
            }
            leftCursor = subB.right + 6.0f;
        }

        // Right footer status pill/tag
        if (i == 2 && status_.hasHyperVOrWslOrDocker) {
            const float warnW = (std::min)(136.0f, (std::max)(0.0f, padR - leftCursor - 2.0f));
            if (warnW >= 74.0f) {
                const D2D1_RECT_F wR = D2D1::RectF(padR - warnW, footCy - 9.5f, padR, footCy + 9.5f);
                draw::DrawPastelBadge(
                    ui,
                    wR,
                    L"Đang dùng WSL/Docker",
                    Theme::STATUS_WARN_BG,
                    Theme::WithAlpha(Theme::RISK_WARN_ICON, 0.45f),
                    Theme::STATUS_WARN,
                    6.0f
                );
            }
        } else {
            const std::wstring_view rightLbl = applied
                ? std::wstring_view(L"Đã áp dụng")
                : ((i == 2 && status_.tamperProtectionActive)
                       ? std::wstring_view(L"Tamper bật")
                       : ((i == 3 && status_.dynamicPriorityActive)
                              ? std::wstring_view(L"Priority BẬT")
                              : std::wstring_view(sp.rightTag ? sp.rightTag : L"")));
            if (!rightLbl.empty()) {
                const bool isStatusBadge = applied || (i == 3 && status_.dynamicPriorityActive);
                const float desiredTagW = applied
                    ? cachedAppliedBadgeW_
                    : ((i == 2 && status_.tamperProtectionActive)
                           ? cachedTamperTagW_
                           : ((i == 3 && status_.dynamicPriorityActive)
                                  ? cachedPriorityBadgeW_
                                  : cachedRightTagWidths_[idx]));
                const float availRight = padR - leftCursor - 4.0f;
                const float tagW = (std::min)((std::max)(desiredTagW, 74.0f), availRight);
                if (tagW >= 54.0f) {
                    const D2D1_RECT_F tagR = D2D1::RectF(padR - tagW, footCy - 9.5f, padR, footCy + 9.5f);
                    if (isStatusBadge) {
                        draw::DrawPastelBadge(
                            ui,
                            tagR,
                            rightLbl,
                            Theme::HC32_MON_ACTIVE_BG,
                            Theme::HC32_MON_ACTIVE_TEXT,
                            6.0f
                        );
                    } else {
                        draw::DrawTextClipped(
                            ui,
                            rightLbl,
                            fmtPillBold_ ? fmtPillBold_ : ui.fontBadge,
                            tagR,
                            Theme::TEXT_MUTED,
                            DWRITE_TEXT_ALIGNMENT_TRAILING,
                            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                        );
                    }
                }
            }
        }
    }
}

void HyperCoreSubView::RenderBottomActionBar(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& bar = m.actionBarRect;
    const float alpha = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);

    draw::FillRoundRect(ui, bar, 12.0f, Theme::BG_CARD);
    draw::DrawRoundRect(ui, bar, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

    // 1. Left: + Tạo điểm VSS trước
    {
        const D2D1_RECT_F& r = m.vssBtnRect;
        const bool hov = (!busy_ && hover_.kind == HitKind::BottomVssBtn);
        const bool prs = (!busy_ && pressed_.kind == HitKind::BottomVssBtn && hov);
        const D2D1_COLOR_F bg = busy_
            ? Theme::BG_SURFACE_SUBTLE
            : (prs ? Theme::ACCENT_SOFT_BG : (hov ? Theme::BTN_SEC_HOVER_BG : Theme::BTN_SEC_BG));
        const D2D1_COLOR_F bd = busy_
            ? Theme::BORDER_DEFAULT
            : ((hov || prs) ? Theme::BORDER_ACTIVE : Theme::BTN_SEC_BORDER);
        const D2D1_COLOR_F fg = busy_ ? Theme::TEXT_MUTED : Theme::BTN_SEC_TEXT;

        draw::FillRoundRect(ui, r, 9.0f, bg);
        draw::DrawRoundRect(ui, r, 9.0f, bd, 1.0f);
        draw::DrawTextClipped(
            ui,
            L"+ Tạo điểm VSS trước",
            fmtActionBtn_ ? fmtActionBtn_ : ui.fontSmall,
            D2D1::RectF(r.left + 8.0f, r.top, r.right - 8.0f, r.bottom),
            fg,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // 2. Center status summary (selected module count + immutable backup status)
    const float midL = m.vssBtnRect.right + 10.0f;
    const float midR = m.rollbackBtnRect.left - 10.0f;
    if (midR - midL >= 110.0f) {
        std::wstring info = L"Đã chọn " + std::to_wstring(CountSelectedModules()) + L"/6 mô-đun";
        if (status_.hasBackup || hasHybridBaseline_) {
            info += L" • Có sao lưu gốc";
        }
        draw::DrawTextClipped(
            ui,
            info,
            fmtPillBold_ ? fmtPillBold_ : ui.fontBadge,
            D2D1::RectF(midL, bar.top, midR, bar.bottom),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // 3. Right-Mid: Khôi phục gốc 100% (subtle red border)
    {
        const D2D1_RECT_F& r  = m.rollbackBtnRect;
        const bool enabled    = (!busy_ && CanRollback());
        const bool hov        = (enabled && hover_.kind == HitKind::BottomRollbackBtn);
        const bool prs        = (enabled && pressed_.kind == HitKind::BottomRollbackBtn && hov);
        const D2D1_COLOR_F bg = !enabled
            ? Theme::BG_SURFACE_SUBTLE
            : (prs ? Theme::DANGER_BTN_BG : (hov ? Theme::BTN_DANGER_SOFT_BG : Theme::BG_CARD));
        const D2D1_COLOR_F bd = !enabled
            ? Theme::BORDER_DEFAULT
            : ((hov || prs) ? Theme::DANGER_BTN_BORDER : Theme::BTN_DANGER_SOFT_BORDER);
        const D2D1_COLOR_F fg = enabled ? Theme::DANGER_BTN_TEXT : Theme::TEXT_MUTED;

        draw::FillRoundRect(ui, r, 9.0f, bg);
        draw::DrawRoundRect(ui, r, 9.0f, bd, 1.1f);
        draw::DrawTextClipped(
            ui,
            L"Khôi phục gốc 100%",
            fmtActionBtn_ ? fmtActionBtn_ : ui.fontSmall,
            D2D1::RectF(r.left + 6.0f, r.top, r.right - 6.0f, r.bottom),
            fg,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // 4. Far-Right: Áp dụng cấu hình đã chọn (primary blue gradient)
    {
        const D2D1_RECT_F& r = m.applyBtnRect;
        const bool enabled   = (!busy_ && CountSelectedModules() > 0);
        const bool hov       = (enabled && hover_.kind == HitKind::BottomApplyBtn);
        const bool prs       = (enabled && pressed_.kind == HitKind::BottomApplyBtn && hov);

        D2D1_RECT_F drawR = r;
        if (prs) {
            drawR.top    += 1.0f;
            drawR.bottom += 1.0f;
        }

        if (!enabled) {
            draw::FillRoundRect(ui, drawR, 9.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, drawR, 9.0f, Theme::BORDER_DEFAULT, 1.0f);
        } else {
            ID2D1LinearGradientBrush* grad = hov ? brPrimaryGradHover_ : brPrimaryGrad_;
            if (grad) {
                grad->SetStartPoint(D2D1::Point2F(drawR.left, drawR.top));
                grad->SetEndPoint(D2D1::Point2F(drawR.right, drawR.bottom));
                grad->SetOpacity(alpha);
                ui.rt->FillRoundedRectangle(D2D1::RoundedRect(drawR, 9.0f, 9.0f), grad);
            } else {
                draw::FillRoundRect(ui, drawR, 9.0f, Theme::AUTH36_BTN_GRAD_START);
            }
        }

        draw::DrawTextClipped(
            ui,
            busy_ ? L"Đang áp dụng..." : L"Áp dụng cấu hình đã chọn",
            fmtActionBtn_ ? fmtActionBtn_ : ui.fontSmall,
            D2D1::RectF(drawR.left + 8.0f, drawR.top, drawR.right - 8.0f, drawR.bottom),
            enabled ? Theme::TEXT_ON_ACCENT : Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }
}

} // namespace volt
