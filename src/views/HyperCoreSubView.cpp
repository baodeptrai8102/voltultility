#include "views/HyperCoreSubView.h"

#include <shellapi.h>

#include "core/WinCompat.h"
#include "ui/IconRenderer.h"
#include "ui/Theme.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <unordered_set>
#include <utility>

namespace volt {
namespace {

constexpr float kPi = 3.14159265358979323846f;

constexpr float kOnboardingDurSec  = 0.65f;
constexpr float kSegSlideDurSec    = 0.18f;
constexpr float kBodySlideDurSec   = 0.22f;
constexpr float kHoldConfirmDurSec = 0.90f;
constexpr float kHoldReleaseDurSec = 0.16f;
constexpr float kApplyStepDurSec   = 0.22f;
constexpr float kDotFadeDurSec     = 0.65f;

constexpr float kTopHeaderH        = 48.0f;
constexpr float kAlertBarH         = 34.0f;
constexpr float kDriftBarH         = 36.0f;
constexpr float kSubTabBarH        = 34.0f;
constexpr float kBottomBarH        = 54.0f;
constexpr float kSectionGap        = 8.0f;
constexpr float kListHeaderH       = 50.0f;
constexpr float kBottomFadeH       = 28.0f;
constexpr float kBottomScrollPad   = 38.0f;
constexpr float kScrollbarW        = 5.0f;

constexpr std::array<const wchar_t*, 4> kTierLabels = {
    L"Gốc",
    L"Cơ bản",
    L"Trung bình",
    L"Cao",
};

constexpr std::array<const wchar_t*, 7> kPurposeLabels = {
    L"Game PC",
    L"Giả lập",
    L"Cân bằng pin",
    L"Làm việc",
    L"Văn phòng",
    L"Máy để bàn",
    L"Win 7–8 / Máy yếu",
};

constexpr std::array<HyperCorePreset, 7> kPurposePresets = {
    HyperCorePreset::GamePc,
    HyperCorePreset::Emulator,
    HyperCorePreset::BatteryBalance,
    HyperCorePreset::WorkStream,
    HyperCorePreset::Office,
    HyperCorePreset::DesktopPc,
    HyperCorePreset::LowSpecLegacy,
};

constexpr std::array<const wchar_t*, kHyperCoreZoneCount> kZoneShortLabels = {
    L"Bộ xử lý",
    L"Đồ họa",
    L"Bộ nhớ",
    L"Lưu trữ",
    L"Mạng",
    L"Windows lõi",
    L"Game & App",
    L"Lớp bảo vệ",
    L"Nhiệt & Nguồn",
};

constexpr std::array<const wchar_t*, kHyperCoreZoneCount> kZoneHoverHints = {
    L"Bộ xử lý: ưu tiên nhân xử lý, giảm độ trễ phản hồi và giữ xung nhịp ổn định.",
    L"Đồ họa: tối ưu hàng đợi khung hình, trình điều khiển và độ trễ hiển thị.",
    L"Bộ nhớ: cân chỉnh tách nhóm dịch vụ và quản lý bộ nhớ theo dung lượng RAM thật.",
    L"Lưu trữ: giữ ổ cứng SSD/NVMe phản hồi nhanh và giảm ngủ sâu không cần thiết.",
    L"Mạng: giảm độ trễ gói tin, bảo vệ tuyệt đối trình điều khiển Wi-Fi trên laptop.",
    L"Windows lõi: giảm dịch vụ nền, tác vụ đo đạc và phần mềm hãng chạy ngầm.",
    L"Game & Ứng dụng: ưu tiên tiến trình trò chơi, tắt lớp phủ và trình cập nhật nền.",
    L"Lớp bảo vệ: tùy chọn rủi ro cao, mặc định tắt và cần giữ 0,9 giây để xác nhận.",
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

void FillGradRect(const UiResources& ui,
                  ID2D1LinearGradientBrush* br,
                  const D2D1_RECT_F& r) noexcept {
    if (!ui.rt || !br || r.right <= r.left || r.bottom <= r.top) {
        return;
    }
    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }
    br->SetStartPoint(D2D1::Point2F(r.left, r.top));
    br->SetEndPoint(D2D1::Point2F(r.left, r.bottom));
    br->SetOpacity(op);
    ui.rt->FillRectangle(r, br);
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

const wchar_t* PresetDisplayLabel(HyperCorePreset p) noexcept {
    switch (p) {
    case HyperCorePreset::GamePc:         return L"Game PC";
    case HyperCorePreset::Emulator:       return L"Giả lập";
    case HyperCorePreset::BatteryBalance: return L"Cân bằng pin";
    case HyperCorePreset::WorkStream:     return L"Làm việc";
    case HyperCorePreset::Office:         return L"Văn phòng";
    case HyperCorePreset::DesktopPc:      return L"Máy để bàn";
    case HyperCorePreset::LowSpecLegacy:  return L"Win 7–8 / Máy yếu";
    case HyperCorePreset::None:
    default:                              return L"Mục đích";
    }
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

std::wstring ShortGpuLabel(const std::wstring& raw) {
    if (raw.empty()) {
        return L"";
    }
    std::wstring s = CleanHardwareDisplayText(raw);
    if (s.find(L"Intel") != std::wstring::npos) {
        if (s.find(L"Iris") != std::wstring::npos) return L"Intel Iris";
        if (s.find(L"Arc") != std::wstring::npos) return L"Intel Arc";
        if (s.find(L"UHD") != std::wstring::npos) return L"Intel UHD";
        return L"Intel Graphics";
    }
    if (s.find(L"NVIDIA") != std::wstring::npos) {
        const size_t pos = s.find(L"RTX");
        if (pos != std::wstring::npos) {
            std::wstring out = s.substr(pos);
            if (out.size() > 16u) out.resize(16u);
            return out;
        }
        const size_t gtx = s.find(L"GTX");
        if (gtx != std::wstring::npos) {
            std::wstring out = s.substr(gtx);
            if (out.size() > 16u) out.resize(16u);
            return out;
        }
    }
    if (s.find(L"Radeon") != std::wstring::npos) {
        const size_t pos = s.find(L"Radeon");
        std::wstring out = s.substr(pos);
        if (out.size() > 18u) out.resize(18u);
        return out;
    }
    if (s.size() > 18u) {
        s.resize(18u);
    }
    return s;
}

std::wstring BuildMachineSummaryLine(const HardwareSnapshot& hw, const HardwareProfile& prof) {
    std::wstring parts = (prof.profile == HyperCoreMachineProfile::Laptop || hw.isLaptop)
        ? L"Laptop"
        : L"PC";
    std::wstring gpu = ShortGpuLabel(hw.gpuName);
    if (gpu.empty()) {
        gpu = ShortGpuLabel(!hw.gpuVendorLabel.empty() ? hw.gpuVendorLabel : prof.gpuVendorLabel);
    }
    if (!gpu.empty() && gpu != L"Unknown") {
        parts += L" • " + gpu;
    } else if (!hw.cpuVendor.empty() && hw.cpuVendor != L"Khác") {
        parts += L" • " + hw.cpuVendor;
    }
    if (hw.ramTotalGB > 0.5) {
        const int ramRounded = static_cast<int>(std::lround(hw.ramTotalGB));
        parts += L" • " + std::to_wstring(ramRounded) + L" GB";
    }
    const auto osv = compat::GetWindowsVersionQuick();
    if (osv.isWin7()) {
        parts += L" • Win 7";
    } else if (osv.isWin8x()) {
        parts += (osv.minor == 3u) ? L" • Win 8.1" : L" • Win 8";
    }
    if (osv.major < 10u || hw.ramTotalGB <= 4.5) {
        parts += prof.systemDriveIsSsd ? L" • SSD" : L" • HDD";
    }
    return parts;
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

bool HasWave53ItemChips(const HyperCorePlanItem& item) noexcept {
    return HasAffect(item.affects, TweakAffects::Display) ||
           HasAffect(item.affects, TweakAffects::Network) ||
           item.expertOnly;
}

float ComputeItemRowHeight(const HyperCorePlanItem& item) noexcept {
    if (!item.applicable || item.locked) {
        return 62.0f;
    }
    float h = 66.0f;
    if (HasWave53ItemChips(item)) {
        h += 22.0f;
    }
    if (item.risk == HyperCoreRisk::Risky && !item.viRiskNote.empty()) {
        h += 20.0f;
    }
    return h;
}

bool IsLiveApplied(HyperCoreItemLiveState s) noexcept {
    return s == HyperCoreItemLiveState::Applied || s == HyperCoreItemLiveState::Partial;
}

int LevelToTierIndex(HyperCoreLevel lvl) noexcept {
    switch (lvl) {
    case HyperCoreLevel::Original: return 0;
    case HyperCoreLevel::Basic:    return 1;
    case HyperCoreLevel::Medium:   return 2;
    case HyperCoreLevel::High:     return 3;
    case HyperCoreLevel::Custom:
    default:                       return 2;
    }
}

HyperCoreLevel TierIndexToLevel(int idx) noexcept {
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
    ClampHiddenExpertDraftItems();
    machineRecommendation_ = machineRecommendation;
    recommendedPreset_ = recommendedPreset;
    RecomputeZonesAndSummary();
    RebuildZoneFilteredIndices();
    currentLevel_ = draftSummary_.inferredLevel;
    if (currentLevel_ != HyperCoreLevel::Custom) {
        const float target = static_cast<float>(LevelToTierIndex(currentLevel_));
        segVisualPos_ = target;
        segAnimStart_ = target;
        segAnimTarget_ = target;
        segAnimating_ = false;
    }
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
    if (!drift_.checked || (drift_.driftedItemIds.empty() && drift_.driftedItems.empty())) {
        driftExpanded_ = false;
    }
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
    SetActiveBodyTab(1);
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
    onboardingStartTickMs_ = ::GetTickCount64();
}

void HyperCoreSubView::SetExpertMode(bool enabled) noexcept {
    if (expertMode_ == enabled) {
        return;
    }
    expertMode_ = enabled;
    if (!expertMode_) {
        if (holdKind_ == HoldTargetKind::RiskyItemRow &&
            holdItemIndex_ >= 0 &&
            static_cast<size_t>(holdItemIndex_) < items_.size() &&
            items_[static_cast<size_t>(holdItemIndex_)].expertOnly) {
            CancelHold();
            holdKind_ = HoldTargetKind::None;
            holdItemIndex_ = -1;
            holdProgress_ = 0.0f;
        }
        ClampHiddenExpertDraftItems();
    }
    RecomputeZonesAndSummary();
    RebuildZoneFilteredIndices();
    if (focusedRowIdx_ >= static_cast<int>(selectedZoneItemIndices_.size())) {
        focusedRowIdx_ = selectedZoneItemIndices_.empty()
            ? -1
            : static_cast<int>(selectedZoneItemIndices_.size()) - 1;
    }
}

void HyperCoreSubView::SetCorporateManagedBanner(bool managed, const std::wstring& text) {
    corporateManaged_ = managed;
    corporateBannerText_ = text;
}

void HyperCoreSubView::SetLegacyRiskyNotice(int count, const std::wstring& summary) {
    legacyRiskyCount_ = (std::max)(0, count);
    legacyRiskySummary_ = summary;
}

void HyperCoreSubView::SetCrashGuardNotice(bool show, const std::wstring& text) {
    crashGuardNoticeOpen_ = show;
    crashGuardNoticeText_ = text;
}

void HyperCoreSubView::SetNewItemIds(std::unordered_set<std::string> newIds) {
    newItemIds_ = std::move(newIds);
}

bool HyperCoreSubView::HasUnsavedDraftChanges() const noexcept {
    return draftSummary_.changeCount > 0;
}

void HyperCoreSubView::SetActiveBodyTab(int tabIdx) noexcept {
    const BodyTab next = (tabIdx == 1) ? BodyTab::Results : BodyTab::Plan;
    if (bodyTab_ != next) {
        bodyTab_ = next;
        openPopup_ = PopupKind::None;
        overflowConfirmArmedIdx_ = -1;
        secBatchArmed_ = false;
        secRestoreArmed_ = false;
        if (next == BodyTab::Results) {
            resultsScroll_.ResetToTop();
        }
        if (SmoothScrollController::IsReducedMotionEnabled()) {
            slideAnimActive_ = false;
            slideAnimElapsed_ = kBodySlideDurSec;
        } else {
            slideAnimActive_ = true;
            slideAnimElapsed_ = 0.0f;
        }
    }
}

void HyperCoreSubView::SetDriftBannerExpanded(bool expanded) noexcept {
    driftExpanded_ = expanded && IsDriftBannerVisible();
}

bool HyperCoreSubView::IsDriftBannerVisible() const noexcept {
    return drift_.checked &&
           (!drift_.driftedItemIds.empty() || !drift_.driftedItems.empty()) &&
           !driftDismissedForSession_;
}

std::wstring HyperCoreSubView::GetApplyDisabledReason() const {
    if (applying_) {
        return !applyProgress_.statusText.empty()
            ? applyProgress_.statusText
            : L"Đang áp dụng kế hoạch tối ưu...";
    }
    if (busy_) {
        return !busyText_.empty() ? busyText_ : L"Đang xử lý tác vụ hệ thống...";
    }
    if (draftSummary_.changeCount == 0) {
        return L"Chưa có thay đổi nào để áp dụng";
    }
    return L"";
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
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 2.0f, D2D1_DASH_STYLE_SOLID, 0.0f
        );
        (void)cachedFactory_->CreateStrokeStyle(solidProps, nullptr, 0, &solidRoundStroke_);

        const float dashes[2] = {4.0f, 3.0f};
        const D2D1_STROKE_STYLE_PROPERTIES dashProps = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 2.0f, D2D1_DASH_STYLE_CUSTOM, 0.0f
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
        SafeRelease(fmtBadge_);
        cachedDw_ = ui.dw;

        fmtTitle_     = CreateFmt(cachedDw_, 14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fmtBody_      = CreateFmt(cachedDw_, 13.0f, DWRITE_FONT_WEIGHT_REGULAR);
        fmtBodyBold_  = CreateFmt(cachedDw_, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fmtSmall_     = CreateFmt(cachedDw_, 12.0f, DWRITE_FONT_WEIGHT_REGULAR);
        fmtSmallBold_ = CreateFmt(cachedDw_, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fmtBadge_     = CreateFmt(cachedDw_, 11.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    }
}

void HyperCoreSubView::EnsureDeviceResources(const UiResources& ui) noexcept {
    if (!ui.rt) {
        return;
    }
    if (ui.rt == cachedRt_ && brApplyPrimary_ && brApplyPrimaryHover_ && brToggleOn_ && brBottomFade_) {
        return;
    }
    ReleaseDeviceResources();
    cachedRt_ = ui.rt;
    brApplyPrimary_      = CreateVertGrad(ui.rt, Theme::BTN_PRIMARY_TOP, Theme::BTN_PRIMARY_BOTTOM);
    brApplyPrimaryHover_ = CreateVertGrad(ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
    brToggleOn_          = CreateVertGrad(ui.rt, Theme::TOGGLE_ON_TOP, Theme::TOGGLE_ON_DEEP_BOT);
    brBottomFade_        = CreateVertGrad(ui.rt, Theme::W54_FADE_TOP, Theme::W54_FADE_BOT);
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
    SafeRelease(fmtBadge_);
    cachedDw_ = nullptr;
}

void HyperCoreSubView::ReleaseDeviceResources() noexcept {
    SafeRelease(brApplyPrimary_);
    SafeRelease(brApplyPrimaryHover_);
    SafeRelease(brToggleOn_);
    SafeRelease(brBottomFade_);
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
        case HyperCoreZoneId::Cpu:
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
        case HyperCoreZoneId::Gpu:
            sink->BeginFigure(D2D1::Point2F(-9.0f, -4.5f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F( 6.0f, -4.5f));
            sink->AddLine(D2D1::Point2F( 9.5f,  4.5f));
            sink->AddLine(D2D1::Point2F(-5.5f,  4.5f));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            AddLineSeg(sink, -4.5f, -1.0f, 4.5f, -1.0f);
            AddLineSeg(sink, -3.0f,  2.0f, 5.5f,  2.0f);
            break;
        case HyperCoreZoneId::Ram:
            AddRectWire(sink, -9.5f, -4.5f, 9.5f, 3.5f);
            AddRectWire(sink, -7.0f, -2.2f, -3.8f, 1.2f);
            AddRectWire(sink, -1.6f, -2.2f,  1.6f, 1.2f);
            AddRectWire(sink,  3.8f, -2.2f,  7.0f, 1.2f);
            AddLineSeg(sink, -6.5f, 3.5f, -6.5f, 6.8f);
            AddLineSeg(sink, -2.0f, 3.5f, -2.0f, 6.8f);
            AddLineSeg(sink,  2.5f, 3.5f,  2.5f, 6.8f);
            AddLineSeg(sink,  6.5f, 3.5f,  6.5f, 6.8f);
            break;
        case HyperCoreZoneId::Storage:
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
        case HyperCoreZoneId::Network:
            sink->BeginFigure(D2D1::Point2F(-8.5f, -1.8f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(8.5f, -1.8f), D2D1::SizeF(10.5f, 10.5f), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL
            ));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->BeginFigure(D2D1::Point2F(-5.2f, 2.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(5.2f, 2.0f), D2D1::SizeF(6.5f, 6.5f), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL
            ));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            AddRectWire(sink, -1.6f, 5.2f, 1.6f, 8.2f);
            break;
        case HyperCoreZoneId::WindowsCore:
            AddRectWire(sink, -8.0f, -8.0f, -1.2f, -1.2f);
            AddRectWire(sink,  1.2f, -8.0f,  8.0f, -1.2f);
            AddRectWire(sink, -8.0f,  1.2f, -1.2f,  8.0f);
            AddRectWire(sink,  1.2f,  1.2f,  8.0f,  8.0f);
            break;
        case HyperCoreZoneId::GameApps:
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
        case HyperCoreZoneId::Security:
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
        case HyperCoreZoneId::ThermalPower:
            // Precision battery/thermal meter with cooling bars (ZERO lightning!)
            AddRectWire(sink, -8.5f, -5.0f, 6.5f, 5.0f);
            AddRectWire(sink,  6.5f, -2.2f, 9.2f, 2.2f);
            AddLineSeg(sink, -5.0f, -2.2f, -5.0f, 2.2f);
            AddLineSeg(sink, -1.2f, -2.2f, -1.2f, 2.2f);
            AddLineSeg(sink,  2.6f, -2.2f,  2.6f, 2.2f);
            break;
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

HyperCoreSubView::AlertKind HyperCoreSubView::ActiveAlertKind() const noexcept {
    if (vssFailedPromptOpen_) {
        return AlertKind::VssFailed;
    }
    if (crashGuardNoticeOpen_) {
        return AlertKind::CrashGuard;
    }
    if (healthGate_.needsAttention) {
        return AlertKind::HealthGate;
    }
    if (legacyRiskyCount_ > 0) {
        return AlertKind::LegacyRisky;
    }
    if (corporateManaged_) {
        return AlertKind::CorporateManaged;
    }
    return AlertKind::None;
}

bool HyperCoreSubView::IsPlanItemNew(const HyperCorePlanItem& item) const noexcept {
    if (!item.applicable || newItemIds_.empty()) {
        return false;
    }
    if (!item.tweakId.empty() && newItemIds_.find(item.tweakId) != newItemIds_.end()) {
        return true;
    }
    return !item.id.empty() && newItemIds_.find(item.id) != newItemIds_.end();
}

void HyperCoreSubView::MarkPlanItemSeenIfNew(const HyperCorePlanItem& item) {
    if (!item.applicable || newItemIds_.empty()) {
        return;
    }
    const bool hadTweakId = !item.tweakId.empty() && newItemIds_.erase(item.tweakId) > 0u;
    const bool hadId = !item.id.empty() && newItemIds_.erase(item.id) > 0u;
    if ((hadTweakId || hadId) && callbacks_.onMarkItemSeen) {
        const std::string reportId = hadTweakId
            ? item.tweakId
            : (hadId ? item.id : (item.tweakId.empty() ? item.id : item.tweakId));
        if (!reportId.empty()) {
            callbacks_.onMarkItemSeen(reportId);
        }
    }
}

void HyperCoreSubView::ClampHiddenExpertDraftItems() noexcept {
    if (expertMode_) {
        return;
    }
    for (auto& item : items_) {
        if (item.expertOnly) {
            item.draftSelected = IsLiveApplied(item.liveState);
        }
    }
}

void HyperCoreSubView::RecomputeZonesAndSummary() {
    std::vector<HyperCorePlanItem> visibleItems;
    const std::vector<HyperCorePlanItem>* viewItems = &items_;
    if (!expertMode_) {
        visibleItems.reserve(items_.size());
        for (const auto& item : items_) {
            if (!item.expertOnly) {
                visibleItems.push_back(item);
            }
        }
        viewItems = &visibleItems;
    }

    zoneSnapshots_ = HyperCoreOrchestrator::BuildZoneSnapshots(*viewItems, hwSnapshot_, compat_, drift_);

    HyperCoreDraftSummary s{};
    for (const auto& item : *viewItems) {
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
    s.inferredLevel     = HyperCoreOrchestrator::InferDraftLevel(*viewItems);

    if (s.changeCount == 0) {
        s.summaryLine = L"Chưa có thay đổi nào để áp dụng";
    } else {
        std::wstring line;
        if (s.applyCount > 0 && s.revertCount > 0) {
            line = L"Sẽ bật " + std::to_wstring(s.applyCount) +
                   L" • tắt " + std::to_wstring(s.revertCount);
        } else if (s.applyCount > 0) {
            line = L"Sẽ bật " + std::to_wstring(s.applyCount) + L" mục";
        } else {
            line = L"Sẽ tắt " + std::to_wstring(s.revertCount) + L" mục";
        }

        const int procEst = (forecast_.exact && forecast_.certainDelta > 0)
            ? forecast_.certainDelta
            : forecast_.estimatedHigh;
        if (procEst > 0) {
            line += L" • dự kiến giảm ~" + std::to_wstring(procEst) + L" tiến trình";
        }
        if (s.needsReboot) {
            line += L" • cần khởi động lại";
        }
        s.summaryLine = std::move(line);
    }

    draftSummary_ = std::move(s);
}

void HyperCoreSubView::ApplyTierLevel(HyperCoreLevel level, bool notifyDraft) {
    activePreset_ = HyperCorePreset::None;
    currentLevel_ = level;
    HyperCoreOrchestrator::ApplyLevelToDraft(items_, level);
    ClampHiddenExpertDraftItems();
    RecomputeZonesAndSummary();

    const float targetPos = static_cast<float>(LevelToTierIndex(level));
    segAnimStart_ = segVisualPos_;
    segAnimTarget_ = targetPos;
    segAnimElapsed_ = 0.0f;
    segAnimating_ = !SmoothScrollController::IsReducedMotionEnabled() &&
                    (std::fabs(segAnimTarget_ - segAnimStart_) > 0.01f);
    if (!segAnimating_) {
        segVisualPos_ = targetPos;
    }

    if (notifyDraft && callbacks_.onDraftChanged) {
        callbacks_.onDraftChanged(items_);
    }
}

void HyperCoreSubView::ApplyPurposePreset(HyperCorePreset preset) {
    activePreset_ = preset;
    HyperCoreOrchestrator::ApplyPresetToDraft(items_, preset, hwProfile_);
    ClampHiddenExpertDraftItems();
    RecomputeZonesAndSummary();
    currentLevel_ = draftSummary_.inferredLevel;

    if (currentLevel_ != HyperCoreLevel::Custom) {
        const float targetPos = static_cast<float>(LevelToTierIndex(currentLevel_));
        segAnimStart_ = segVisualPos_;
        segAnimTarget_ = targetPos;
        segAnimElapsed_ = 0.0f;
        segAnimating_ = !SmoothScrollController::IsReducedMotionEnabled() &&
                        (std::fabs(segAnimTarget_ - segAnimStart_) > 0.01f);
        if (!segAnimating_) {
            segVisualPos_ = targetPos;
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
    MarkPlanItemSeenIfNew(item);
    item.draftSelected = !item.draftSelected;
    activePreset_ = HyperCorePreset::None;
    RecomputeZonesAndSummary();
    currentLevel_ = draftSummary_.inferredLevel;
    if (currentLevel_ != HyperCoreLevel::Custom) {
        const float targetPos = static_cast<float>(LevelToTierIndex(currentLevel_));
        segAnimStart_ = segVisualPos_;
        segAnimTarget_ = targetPos;
        segAnimElapsed_ = 0.0f;
        segAnimating_ = !SmoothScrollController::IsReducedMotionEnabled() &&
                        (std::fabs(segAnimTarget_ - segAnimStart_) > 0.01f);
        if (!segAnimating_) {
            segVisualPos_ = targetPos;
        }
    }
    if (callbacks_.onDraftChanged) {
        callbacks_.onDraftChanged(items_);
    }
}

void HyperCoreSubView::SelectZone(HyperCoreZoneId zone, bool animateSlide) {
    const bool changed = (selectedZone_ != zone) || (bodyTab_ != BodyTab::Plan);
    if (zone != selectedZone_) {
        secBatchArmed_ = false;
        secRestoreArmed_ = false;
    }
    selectedZone_ = zone;
    bodyTab_ = BodyTab::Plan;
    focusedRowIdx_ = -1;
    planScroll_.ResetToTop();
    RebuildZoneFilteredIndices();
    if (animateSlide && changed && !SmoothScrollController::IsReducedMotionEnabled()) {
        slideAnimActive_ = true;
        slideAnimElapsed_ = 0.0f;
    } else {
        slideAnimActive_ = false;
        slideAnimElapsed_ = kBodySlideDurSec;
    }
}

void HyperCoreSubView::StartHold(int itemIndex, bool fromKeyboard) noexcept {
    holdKind_ = HoldTargetKind::RiskyItemRow;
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
    }
}

void HyperCoreSubView::RebuildZoneFilteredIndices() {
    selectedZoneItemIndices_.clear();
    for (size_t i = 0; i < items_.size(); ++i) {
        if (!expertMode_ && items_[i].expertOnly && items_[i].zone != HyperCoreZoneId::Security) {
            continue;
        }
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

SmoothScrollController& HyperCoreSubView::ActiveScroll() noexcept {
    return (bodyTab_ == BodyTab::Plan) ? planScroll_ : resultsScroll_;
}

const SmoothScrollController& HyperCoreSubView::ActiveScroll() const noexcept {
    return (bodyTab_ == BodyTab::Plan) ? planScroll_ : resultsScroll_;
}

HyperCoreSubView::LayoutMetrics HyperCoreSubView::ComputeLayout(const D2D1_RECT_F& bounds) const {
    LayoutMetrics m{};
    const float x0 = bounds.left;
    const float x1 = (std::max)(x0 + 620.0f, bounds.right);
    const float y0 = bounds.top;
    const float y1 = (std::max)(y0 + 380.0f, bounds.bottom);
    const float totalW = x1 - x0;

    // ------------------------------------------------------------------------
    // Tầng 1 — Đầu trang (1 clean row, 48px tall)
    // ------------------------------------------------------------------------
    m.topBarRect = D2D1::RectF(x0, y0, x1, y0 + kTopHeaderH);
    const float ctrlH = 30.0f;
    const float ctrlTop = y0 + (kTopHeaderH - ctrlH) * 0.5f;
    const float padX = 12.0f;

    // Right controls (strictly right-to-left, adaptive scale only if very narrow < 880px)
    const float scale = (totalW < 880.0f) ? (std::clamp)(totalW / 880.0f, 0.84f, 1.0f) : 1.0f;
    const float overflowW = 32.0f;
    const float useRecW   = std::floor(82.0f * scale);
    const float purposeW  = std::floor(122.0f * scale);
    const float segTrackW = std::floor(248.0f * scale);
    const float ctrlGap   = 6.0f;

    float rx = x1 - padX;
    m.btnOverflowRect = D2D1::RectF(rx - overflowW, ctrlTop, rx, ctrlTop + ctrlH);
    rx = m.btnOverflowRect.left - ctrlGap;

    m.btnUseRecRect = D2D1::RectF(rx - useRecW, ctrlTop, rx, ctrlTop + ctrlH);
    rx = m.btnUseRecRect.left - ctrlGap;

    m.btnPurposeRect = D2D1::RectF(rx - purposeW, ctrlTop, rx, ctrlTop + ctrlH);
    rx = m.btnPurposeRect.left - 8.0f;

    m.segTrackRect = D2D1::RectF(rx - segTrackW, ctrlTop, rx, ctrlTop + ctrlH);
    {
        // Proportioned 4-tier segments inside segTrackRect (Gốc | Cơ bản | Trung bình | Cao)
        constexpr std::array<float, 4> kWeights = {0.205f, 0.258f, 0.322f, 0.215f};
        const float innerL = m.segTrackRect.left + 2.0f;
        const float innerR = m.segTrackRect.right - 2.0f;
        const float innerW = (std::max)(40.0f, innerR - innerL);
        float sx = innerL;
        for (size_t i = 0; i < 4u; ++i) {
            const float sw = (i == 3u) ? (innerR - sx) : std::floor(innerW * kWeights[i]);
            m.segRects[i] = D2D1::RectF(sx, m.segTrackRect.top + 2.0f, sx + sw, m.segTrackRect.bottom - 2.0f);
            sx += sw;
        }
    }

    // Left of Tầng 1: HYPERCORE + Layer status chip + Machine Summary
    const float leftLimit = (std::max)(x0 + 180.0f, m.segTrackRect.left - 12.0f);
    m.titleRect = D2D1::RectF(x0 + 14.0f, y0 + 4.0f, x0 + 104.0f, y0 + kTopHeaderH - 4.0f);
    const float chipW = layerStack_.hyperCoreActive ? 116.0f : 44.0f;
    const float chipL = m.titleRect.right + 6.0f;
    m.layerChipRect = D2D1::RectF(chipL, y0 + 13.0f, (std::min)(leftLimit, chipL + chipW), y0 + 35.0f);
    if (m.layerChipRect.right + 10.0f < leftLimit) {
        m.machineSummaryRect = D2D1::RectF(m.layerChipRect.right + 10.0f, y0 + 4.0f, leftLimit, y0 + kTopHeaderH - 4.0f);
    }

    // Floating Popups anchored cleanly under triggers
    {
        constexpr float pMenuW = 192.0f;
        constexpr float pItemH = 30.0f;
        const float pMenuH = 8.0f + static_cast<float>(kPurposeOptionCount) * pItemH;
        const float pLeft = (std::clamp)(m.btnPurposeRect.left, x0 + 6.0f, x1 - pMenuW - 6.0f);
        const float pTop = m.btnPurposeRect.bottom + 5.0f;
        m.purposeMenuRect = D2D1::RectF(pLeft, pTop, pLeft + pMenuW, pTop + pMenuH);
        for (int i = 0; i < kPurposeOptionCount; ++i) {
            const float itTop = pTop + 4.0f + static_cast<float>(i) * pItemH;
            m.purposeMenuItemRects[static_cast<size_t>(i)] =
                D2D1::RectF(pLeft + 4.0f, itTop, pLeft + pMenuW - 4.0f, itTop + pItemH);
        }
    }
    {
        constexpr float oMenuW = 216.0f;
        constexpr float oItemH = 34.0f;
        const float oMenuH = 8.0f + static_cast<float>(kOverflowItemCount) * oItemH;
        const float oLeft = (std::max)(x0 + 6.0f, m.btnOverflowRect.right - oMenuW);
        const float oTop = m.btnOverflowRect.bottom + 5.0f;
        m.overflowMenuRect = D2D1::RectF(oLeft, oTop, oLeft + oMenuW, oTop + oMenuH);
        for (int i = 0; i < kOverflowItemCount; ++i) {
            const float itTop = oTop + 4.0f + static_cast<float>(i) * oItemH;
            m.overflowMenuItemRects[static_cast<size_t>(i)] =
                D2D1::RectF(oLeft + 4.0f, itTop, oLeft + oMenuW - 4.0f, itTop + oItemH);
        }
    }

    float curY = m.topBarRect.bottom + kSectionGap;

    // Optional High-Priority Safety Strip (VSS / CrashGuard / HealthGate / LegacyRisky / Corporate)
    const AlertKind alertKind = ActiveAlertKind();
    m.hasAlertBar = (alertKind != AlertKind::None);
    if (m.hasAlertBar) {
        m.alertBarRect = D2D1::RectF(x0, curY, x1, curY + kAlertBarH);
        const float aBtnH = 24.0f;
        const float aBtnTop = curY + (kAlertBarH - aBtnH) * 0.5f;
        if (alertKind == AlertKind::VssFailed) {
            m.alertSecondaryBtnRect = D2D1::RectF(x1 - 12.0f - 62.0f, aBtnTop, x1 - 12.0f, aBtnTop + aBtnH);
            m.alertPrimaryBtnRect = D2D1::RectF(
                m.alertSecondaryBtnRect.left - 8.0f - 154.0f, aBtnTop,
                m.alertSecondaryBtnRect.left - 8.0f, aBtnTop + aBtnH
            );
        } else if (alertKind == AlertKind::CrashGuard) {
            m.alertPrimaryBtnRect = D2D1::RectF(x1 - 12.0f - 156.0f, aBtnTop, x1 - 12.0f, aBtnTop + aBtnH);
        } else if (alertKind == AlertKind::HealthGate) {
            m.alertPrimaryBtnRect = D2D1::RectF(x1 - 12.0f - 148.0f, aBtnTop, x1 - 12.0f, aBtnTop + aBtnH);
        } else if (alertKind == AlertKind::LegacyRisky) {
            m.alertPrimaryBtnRect = D2D1::RectF(x1 - 12.0f - 134.0f, aBtnTop, x1 - 12.0f, aBtnTop + aBtnH);
        }
        curY = m.alertBarRect.bottom + kSectionGap;
    }

    // Optional Collapsible Drift Banner (ONLY when drift_.checked && !driftedItemIds.empty() && !dismissed)
    m.hasDriftBanner = IsDriftBannerVisible();
    if (m.hasDriftBanner) {
        m.driftBarRect = D2D1::RectF(x0, curY, x1, curY + kDriftBarH);
        const float dBtnH = 24.0f;
        const float dBtnTop = curY + (kDriftBarH - dBtnH) * 0.5f;
        const float dismissW = 104.0f;
        const float reapplyW = 152.0f;
        const float expandW  = driftExpanded_ ? 70.0f : 54.0f;

        m.driftDismissBtnRect = D2D1::RectF(x1 - 10.0f - dismissW, dBtnTop, x1 - 10.0f, dBtnTop + dBtnH);
        m.driftReapplyBtnRect = D2D1::RectF(
            m.driftDismissBtnRect.left - 6.0f - reapplyW, dBtnTop,
            m.driftDismissBtnRect.left - 6.0f, dBtnTop + dBtnH
        );
        m.driftExpandBtnRect = D2D1::RectF(
            m.driftReapplyBtnRect.left - 6.0f - expandW, dBtnTop,
            m.driftReapplyBtnRect.left - 6.0f, dBtnTop + dBtnH
        );
        curY = m.driftBarRect.bottom;

        if (driftExpanded_) {
            const size_t nItems = !drift_.driftedItems.empty()
                ? drift_.driftedItems.size()
                : drift_.driftedItemIds.size();
            const size_t shownRows = (std::min)(nItems, static_cast<size_t>(5u));
            const bool hasOverflowRow = (nItems > 5u);
            const float expH = 12.0f + static_cast<float>(shownRows + (hasOverflowRow ? 1u : 0u)) * 21.0f;
            m.hasDriftExpandedList = true;
            m.driftExpandedRect = D2D1::RectF(x0, curY + 4.0f, x1, curY + 4.0f + expH);
            curY = m.driftExpandedRect.bottom + kSectionGap;
        } else {
            curY += kSectionGap;
        }
    }

    // ------------------------------------------------------------------------
    // Tầng 3 — Sticky Action Bar (54px tall, anchored cleanly at bottom)
    // ------------------------------------------------------------------------
    m.bottomBarRect = D2D1::RectF(x0, y1 - kBottomBarH, x1, y1);
    {
        const float btnH = 34.0f;
        const float btnTop = m.bottomBarRect.top + (kBottomBarH - btnH) * 0.5f;
        if (applying_) {
            const float cancelW = 76.0f;
            const float stepW = 152.0f;
            m.btnCancelRect = D2D1::RectF(x1 - 12.0f - cancelW, btnTop, x1 - 12.0f, btnTop + btnH);
            m.btnApplyRect = D2D1::RectF(
                m.btnCancelRect.left - 8.0f - stepW, btnTop,
                m.btnCancelRect.left - 8.0f, btnTop + btnH
            );
            m.bottomSummaryRect = D2D1::RectF(x0 + 14.0f, m.bottomBarRect.top + 4.0f, m.btnApplyRect.left - 12.0f, m.bottomBarRect.bottom - 4.0f);
        } else {
            const float applyW = 132.0f;
            const float vssW = 194.0f;
            m.btnApplyRect = D2D1::RectF(x1 - 12.0f - applyW, btnTop, x1 - 12.0f, btnTop + btnH);
            m.vssCheckboxRect = D2D1::RectF(
                m.btnApplyRect.left - 12.0f - vssW, btnTop,
                m.btnApplyRect.left - 12.0f, btnTop + btnH
            );
            m.bottomSummaryRect = D2D1::RectF(
                x0 + 14.0f,
                m.bottomBarRect.top + 4.0f,
                (std::max)(x0 + 140.0f, m.vssCheckboxRect.left - 12.0f),
                m.bottomBarRect.bottom - 4.0f
            );
        }
    }

    // ------------------------------------------------------------------------
    // Tầng 2 — Sub-tab Bar (34px) + Body Frame
    // ------------------------------------------------------------------------
    m.tabBarRect = D2D1::RectF(x0, curY, x1, curY + kSubTabBarH);
    m.tabRects[0] = D2D1::RectF(x0 + 4.0f, curY, x0 + 92.0f, curY + kSubTabBarH);
    m.tabRects[1] = D2D1::RectF(m.tabRects[0].right + 16.0f, curY, m.tabRects[0].right + 16.0f + 122.0f, curY + kSubTabBarH);
    m.tabRightHintRect = D2D1::RectF(m.tabRects[1].right + 16.0f, curY, x1 - 4.0f, curY + kSubTabBarH);

    const float bodyTop = m.tabBarRect.bottom + 8.0f;
    const float bodyBot = (std::max)(bodyTop + 180.0f, m.bottomBarRect.top - kSectionGap);

    if (bodyTab_ == BodyTab::Plan) {
        // Left (~40% width): Compact 9-Zone Machine Map
        const float colGap = 12.0f;
        const float mapW = (std::clamp)(std::floor((totalW - colGap) * 0.40f), 312.0f, 412.0f);
        m.mapRect = D2D1::RectF(x0, bodyTop, x0 + mapW, bodyBot);

        // 3x3 Architectural Blueprint Grid inside m.mapRect (zero label overlap at 100%-150% DPI!)
        const float capH = 22.0f;
        m.mapCaptionRect = D2D1::RectF(m.mapRect.left + 10.0f, m.mapRect.bottom - capH - 4.0f, m.mapRect.right - 10.0f, m.mapRect.bottom - 4.0f);
        const float gridL = m.mapRect.left + 10.0f;
        const float gridT = m.mapRect.top + 10.0f;
        const float gridR = m.mapRect.right - 10.0f;
        const float gridB = m.mapCaptionRect.top - 4.0f;
        const float cellW = (gridR - gridL) / 3.0f;
        const float cellH = (gridB - gridT) / 3.0f;
        const float nodeR = (std::clamp)((std::min)(cellW * 0.22f, cellH * 0.23f), 16.0f, 22.0f);

        for (size_t i = 0; i < kHyperCoreZoneCount; ++i) {
            const int row = static_cast<int>(i) / 3;
            const int col = static_cast<int>(i) % 3;
            const float cl = gridL + static_cast<float>(col) * cellW;
            const float ct = gridT + static_cast<float>(row) * cellH;
            const float cx = cl + cellW * 0.5f;
            const float cy = ct + cellH * 0.38f;
            m.nodes[i].center   = D2D1::Point2F(cx, cy);
            m.nodes[i].radius   = nodeR;
            m.nodes[i].cellRect = D2D1::RectF(cl + 3.0f, ct + 3.0f, cl + cellW - 3.0f, ct + cellH - 3.0f);
            m.nodes[i].labelRect = D2D1::RectF(cl + 2.0f, cy + nodeR + 4.0f, cl + cellW - 2.0f, cy + nodeR + 21.0f);
            m.nodes[i].countRect = D2D1::RectF(cl + 2.0f, cy + nodeR + 20.0f, cl + cellW - 2.0f, ct + cellH - 2.0f);
        }

        // Right (~60% width): Selected Zone Scrollable Item List
        m.listCardRect = D2D1::RectF(m.mapRect.right + colGap, bodyTop, x1, bodyBot);
        m.listHeaderRect = D2D1::RectF(m.listCardRect.left, m.listCardRect.top, m.listCardRect.right, m.listCardRect.top + kListHeaderH);
        m.listViewportRect = D2D1::RectF(
            m.listCardRect.left + 8.0f,
            m.listHeaderRect.bottom + 4.0f,
            m.listCardRect.right - 14.0f,
            m.listCardRect.bottom - 6.0f
        );
        m.listFadeRect = D2D1::RectF(
            m.listCardRect.left + 2.0f,
            (std::max)(m.listViewportRect.top, m.listViewportRect.bottom - kBottomFadeH),
            m.listCardRect.right - 12.0f,
            m.listViewportRect.bottom + 1.0f
        );

        const float scrollY = planScroll_.CurrentY();
        const float innerL = m.listViewportRect.left + 2.0f;
        const float innerR = m.listViewportRect.right - 2.0f;
        float cy = m.listViewportRect.top + 4.0f - scrollY;

        if (selectedZone_ == HyperCoreZoneId::ThermalPower) {
            constexpr float ctxH = 74.0f;
            m.contextCardRect = D2D1::RectF(innerL, cy, innerR, cy + ctxH);
            m.biosBtnRect = D2D1::RectF(innerR - 118.0f, cy + ctxH - 32.0f, innerR - 10.0f, cy + ctxH - 8.0f);
            cy += ctxH + 8.0f;
        } else if (selectedZone_ == HyperCoreZoneId::GameApps) {
            constexpr float ctxH = 44.0f;
            m.contextCardRect = D2D1::RectF(innerL, cy, innerR, cy + ctxH);
            cy += ctxH + 8.0f;
        } else if (selectedZone_ == HyperCoreZoneId::Security) {
            const float ctxH = (secBatchArmed_ || secRestoreArmed_) ? 104.0f : 86.0f;
            m.contextCardRect = D2D1::RectF(innerL, cy, innerR, cy + ctxH);
            const float btnH = 26.0f;
            const float btnB = cy + ctxH - 10.0f;
            const float btnT = btnB - btnH;
            const float availW = (std::max)(260.0f, innerR - innerL - 20.0f);
            const float gap = 6.0f;
            const float openW = (std::min)(138.0f, availW * 0.30f);
            const float pairW = (std::max)(100.0f, availW - openW - gap * 2.0f);
            const float optW = pairW * 0.54f;
            m.secOptInBtnRect = D2D1::RectF(innerL + 10.0f, btnT, innerL + 10.0f + optW, btnB);
            m.secRestoreBtnRect = D2D1::RectF(m.secOptInBtnRect.right + gap, btnT, m.secOptInBtnRect.right + gap + (pairW - optW), btnB);
            m.secOpenWinSecBtnRect = D2D1::RectF(m.secRestoreBtnRect.right + gap, btnT, innerR - 10.0f, btnB);
            cy += ctxH + 8.0f;
        }

        m.itemRows.reserve(selectedZoneItemIndices_.size());
        for (int idx : selectedZoneItemIndices_) {
            const auto& item = items_[static_cast<size_t>(idx)];
            const float rowH = ComputeItemRowHeight(item);
            ItemRowLayout rl{};
            rl.itemIndex = idx;
            rl.rect = D2D1::RectF(innerL, cy, innerR, cy + rowH);
            rl.isLocked = (!item.applicable || item.locked);
            rl.isRiskyHold = (!rl.isLocked && item.risk == HyperCoreRisk::Risky && !item.draftSelected);
            if (rl.isRiskyHold) {
                const float hW = 86.0f;
                const float hH = 26.0f;
                const float hCy = cy + 28.0f;
                rl.controlRect = D2D1::RectF(innerR - 10.0f - hW, hCy - hH * 0.5f, innerR - 10.0f, hCy + hH * 0.5f);
            } else {
                const float tW = 40.0f;
                const float tH = 22.0f;
                const float tCy = cy + 28.0f;
                rl.controlRect = D2D1::RectF(innerR - 12.0f - tW, tCy - tH * 0.5f, innerR - 12.0f, tCy + tH * 0.5f);
            }
            m.itemRows.push_back(rl);
            cy += rowH + 7.0f;
        }

        const float rawEndY = cy + scrollY + kBottomScrollPad;
        m.contentHeight = (std::max)(80.0f, rawEndY - m.listViewportRect.top);
        const float vpH = (std::max)(1.0f, m.listViewportRect.bottom - m.listViewportRect.top);
        m.maxScroll = (std::max)(0.0f, m.contentHeight - vpH);

        const float sbR = m.listCardRect.right - 5.0f;
        m.scrollTrackRect = D2D1::RectF(sbR - kScrollbarW, m.listViewportRect.top + 2.0f, sbR, m.listViewportRect.bottom - 2.0f);
        if (m.maxScroll > 0.5f) {
            const float trH = (std::max)(20.0f, m.scrollTrackRect.bottom - m.scrollTrackRect.top);
            const float vis = (std::clamp)(vpH / m.contentHeight, 0.14f, 1.0f);
            const float thH = (std::max)(28.0f, trH * vis);
            const float ratio = (std::clamp)(scrollY / m.maxScroll, 0.0f, 1.0f);
            const float thT = m.scrollTrackRect.top + (trH - thH) * ratio;
            m.scrollThumbRect = D2D1::RectF(m.scrollTrackRect.left, thT, m.scrollTrackRect.right, thT + thH);
        }
    } else {
        // Sub-tab 1: Kết quả & Đo (Full-width scrollable surface)
        m.resultsCardRect = D2D1::RectF(x0, bodyTop, x1, bodyBot);
        m.resultsViewportRect = D2D1::RectF(
            m.resultsCardRect.left + 12.0f,
            m.resultsCardRect.top + 10.0f,
            m.resultsCardRect.right - 16.0f,
            m.resultsCardRect.bottom - 8.0f
        );
        m.resultsFadeRect = D2D1::RectF(
            m.resultsCardRect.left + 2.0f,
            (std::max)(m.resultsViewportRect.top, m.resultsViewportRect.bottom - kBottomFadeH),
            m.resultsCardRect.right - 12.0f,
            m.resultsViewportRect.bottom + 1.0f
        );

        const float scrollY = resultsScroll_.CurrentY();
        const float innerL = m.resultsViewportRect.left;
        const float innerR = m.resultsViewportRect.right;
        const float innerW = (std::max)(240.0f, innerR - innerL);
        float cy = m.resultsViewportRect.top - scrollY;

        if (hasApplyResult_) {
            constexpr float bH = 56.0f;
            m.resultBannerRect = D2D1::RectF(innerL, cy, innerR, cy + bH);
            if (lastApplyResult_.needsReboot) {
                m.resultRestartBtnRect = D2D1::RectF(innerR - 150.0f, cy + 14.0f, innerR - 12.0f, cy + 42.0f);
            }
            cy += bH + 10.0f;
        }

        // Action strip: Đo lại ngay | (Đo FPS 30s) | Xuất báo cáo | Báo cáo hỗ trợ
        {
            const float bH = 30.0f;
            float bx = innerL;
            m.btnRunBenchmarkRect = D2D1::RectF(bx, cy, bx + 114.0f, cy + bH);
            bx = m.btnRunBenchmarkRect.right + 8.0f;
            if (presentMonAvailable_) {
                m.btnRunFpsRect = D2D1::RectF(bx, cy, bx + 104.0f, cy + bH);
                bx = m.btnRunFpsRect.right + 8.0f;
            }
            m.btnExportReportRect = D2D1::RectF(bx, cy, bx + 112.0f, cy + bH);
            bx = m.btnExportReportRect.right + 8.0f;
            m.btnSupportReportRect = D2D1::RectF(bx, cy, (std::min)(innerR, bx + 128.0f), cy + bH);
            cy += bH + 12.0f;
        }

        // Two-column results dashboard: Left (56%) Telemetry Table | Right (44%) Process Field + Recovery hint
        const float colGap = 12.0f;
        const float tableW = std::floor((innerW - colGap) * 0.56f);
        constexpr float tableH = 236.0f;
        m.telemetryTableRect = D2D1::RectF(innerL, cy, innerL + tableW, cy + tableH);

        const float pfL = m.telemetryTableRect.right + colGap;
        constexpr float pfH = 192.0f;
        m.processFieldRect = D2D1::RectF(pfL, cy, innerR, cy + pfH);
        const float wipeX = m.processFieldRect.left + 10.0f + (m.processFieldRect.right - m.processFieldRect.left - 20.0f) * wipeRatio_;
        m.wipeHandleRect = D2D1::RectF(wipeX - 10.0f, m.processFieldRect.top + 22.0f, wipeX + 10.0f, m.processFieldRect.bottom - 6.0f);

        m.recoveryHintRect = D2D1::RectF(pfL, m.processFieldRect.bottom + 8.0f, innerR, m.telemetryTableRect.bottom);
        cy += tableH + 12.0f;

        const float rawEndY = cy + scrollY + kBottomScrollPad;
        m.contentHeight = (std::max)(80.0f, rawEndY - m.resultsViewportRect.top);
        const float vpH = (std::max)(1.0f, m.resultsViewportRect.bottom - m.resultsViewportRect.top);
        m.maxScroll = (std::max)(0.0f, m.contentHeight - vpH);

        const float sbR = m.resultsCardRect.right - 5.0f;
        m.scrollTrackRect = D2D1::RectF(sbR - kScrollbarW, m.resultsViewportRect.top + 2.0f, sbR, m.resultsViewportRect.bottom - 2.0f);
        if (m.maxScroll > 0.5f) {
            const float trH = (std::max)(20.0f, m.scrollTrackRect.bottom - m.scrollTrackRect.top);
            const float vis = (std::clamp)(vpH / m.contentHeight, 0.14f, 1.0f);
            const float thH = (std::max)(28.0f, trH * vis);
            const float ratio = (std::clamp)(scrollY / m.maxScroll, 0.0f, 1.0f);
            const float thT = m.scrollTrackRect.top + (trH - thH) * ratio;
            m.scrollThumbRect = D2D1::RectF(m.scrollTrackRect.left, thT, m.scrollTrackRect.right, thT + thH);
        }
    }

    return m;
}

HyperCoreSubView::HitTarget HyperCoreSubView::HitTest(float x, float y, const LayoutMetrics& m) const {
    // Priority #1: Open floating dropdown or overflow menu intercepts clicks first!
    if (openPopup_ == PopupKind::PurposeDropdown) {
        if (draw::PointInRect(x, y, m.purposeMenuRect)) {
            for (int i = 0; i < kPurposeOptionCount; ++i) {
                if (draw::PointInRect(x, y, m.purposeMenuItemRects[static_cast<size_t>(i)])) {
                    return {HitKind::PurposeMenuItem, i};
                }
            }
            return {HitKind::None, -1};
        }
        if (draw::PointInRect(x, y, m.btnPurposeRect)) {
            return {HitKind::PurposeDropdownBtn, 0};
        }
        return {HitKind::PopupBackdrop, 0};
    }

    if (openPopup_ == PopupKind::OverflowMenu) {
        if (draw::PointInRect(x, y, m.overflowMenuRect)) {
            for (int i = 0; i < kOverflowItemCount; ++i) {
                if (draw::PointInRect(x, y, m.overflowMenuItemRects[static_cast<size_t>(i)])) {
                    return {HitKind::OverflowMenuItem, i};
                }
            }
            return {HitKind::None, -1};
        }
        if (draw::PointInRect(x, y, m.btnOverflowRect)) {
            return {HitKind::OverflowBtn, 0};
        }
        return {HitKind::PopupBackdrop, 0};
    }

    // Tầng 1 controls
    if (!busy_) {
        for (int i = 0; i < 4; ++i) {
            if (draw::PointInRect(x, y, m.segRects[static_cast<size_t>(i)])) {
                return {HitKind::TierSegment, i};
            }
        }
        if (draw::PointInRect(x, y, m.btnPurposeRect)) {
            return {HitKind::PurposeDropdownBtn, 0};
        }
        if (draw::PointInRect(x, y, m.btnUseRecRect)) {
            return {HitKind::UseRecBtn, 0};
        }
    }
    if (draw::PointInRect(x, y, m.btnOverflowRect)) {
        return {HitKind::OverflowBtn, 0};
    }

    // Optional High-Priority Safety Strip
    if (m.hasAlertBar) {
        if (m.alertPrimaryBtnRect.right > m.alertPrimaryBtnRect.left &&
            draw::PointInRect(x, y, m.alertPrimaryBtnRect)) {
            return {HitKind::AlertPrimaryBtn, 0};
        }
        if (m.alertSecondaryBtnRect.right > m.alertSecondaryBtnRect.left &&
            draw::PointInRect(x, y, m.alertSecondaryBtnRect)) {
            return {HitKind::AlertSecondaryBtn, 0};
        }
    }

    // Optional Collapsible Drift Banner
    if (m.hasDriftBanner) {
        if (draw::PointInRect(x, y, m.driftExpandBtnRect)) {
            return {HitKind::DriftExpandBtn, 0};
        }
        if (!busy_ && draw::PointInRect(x, y, m.driftReapplyBtnRect)) {
            return {HitKind::DriftReapplyBtn, 0};
        }
        if (draw::PointInRect(x, y, m.driftDismissBtnRect)) {
            return {HitKind::DriftDismissBtn, 0};
        }
    }

    // Tầng 2 Sub-tabs
    for (int i = 0; i < 2; ++i) {
        if (draw::PointInRect(x, y, m.tabRects[static_cast<size_t>(i)])) {
            return {HitKind::BodyTabBtn, i};
        }
    }

    // Tầng 3 Sticky Bottom Action Bar
    if (applying_) {
        if (draw::PointInRect(x, y, m.btnCancelRect)) {
            return {HitKind::BtnCancelApply, 0};
        }
    } else {
        if (!busy_ && draw::PointInRect(x, y, m.vssCheckboxRect)) {
            return {HitKind::VssCheckbox, 0};
        }
        if (!busy_ && draftSummary_.changeCount > 0 && draw::PointInRect(x, y, m.btnApplyRect)) {
            return {HitKind::BtnApplyPlan, 0};
        }
    }

    // Active Scrollbar
    if (m.maxScroll > 0.5f) {
        const D2D1_RECT_F thumbHit = D2D1::RectF(
            m.scrollThumbRect.left - 5.0f, m.scrollThumbRect.top,
            m.scrollThumbRect.right + 4.0f, m.scrollThumbRect.bottom
        );
        if (draw::PointInRect(x, y, thumbHit)) {
            return {HitKind::ScrollbarThumb, 0};
        }
        const D2D1_RECT_F trackHit = D2D1::RectF(
            m.scrollTrackRect.left - 5.0f, m.scrollTrackRect.top,
            m.scrollTrackRect.right + 4.0f, m.scrollTrackRect.bottom
        );
        if (draw::PointInRect(x, y, trackHit)) {
            return {HitKind::ScrollbarTrack, 0};
        }
    }

    if (bodyTab_ == BodyTab::Plan) {
        // Left 9-zone map
        if (draw::PointInRect(x, y, m.mapRect)) {
            for (int i = 0; i < static_cast<int>(kHyperCoreZoneCount); ++i) {
                if (draw::PointInRect(x, y, m.nodes[static_cast<size_t>(i)].cellRect)) {
                    return {HitKind::MapNode, i};
                }
            }
            return {};
        }

        // Right scrollable item list
        if (draw::PointInRect(x, y, m.listViewportRect)) {
            if (selectedZone_ == HyperCoreZoneId::ThermalPower &&
                m.biosBtnRect.right > m.biosBtnRect.left &&
                draw::PointInRect(x, y, m.biosBtnRect)) {
                return {HitKind::BiosRebootBtn, 0};
            }
            if (selectedZone_ == HyperCoreZoneId::Security) {
                if (m.secOpenWinSecBtnRect.right > m.secOpenWinSecBtnRect.left &&
                    draw::PointInRect(x, y, m.secOpenWinSecBtnRect)) {
                    return {HitKind::SecOpenWinSecBtn, 0};
                }
                if (!busy_) {
                    if (m.secOptInBtnRect.right > m.secOptInBtnRect.left &&
                        draw::PointInRect(x, y, m.secOptInBtnRect)) {
                        return {HitKind::SecOptInBatchBtn, 0};
                    }
                    if (m.secRestoreBtnRect.right > m.secRestoreBtnRect.left &&
                        draw::PointInRect(x, y, m.secRestoreBtnRect)) {
                        return {HitKind::SecRestoreAllBtn, 0};
                    }
                }
            }
            for (const auto& rl : m.itemRows) {
                if (rl.rect.bottom < m.listViewportRect.top || rl.rect.top > m.listViewportRect.bottom) {
                    continue;
                }
                if (draw::PointInRect(x, y, rl.rect)) {
                    if (!rl.isLocked && !busy_) {
                        const D2D1_RECT_F ctrlHit = D2D1::RectF(
                            rl.controlRect.left - 6.0f, rl.controlRect.top - 5.0f,
                            rl.controlRect.right + 6.0f, rl.controlRect.bottom + 5.0f
                        );
                        if (draw::PointInRect(x, y, ctrlHit)) {
                            return {rl.isRiskyHold ? HitKind::ItemHoldBtn : HitKind::ItemToggle, rl.itemIndex};
                        }
                    }
                    return {HitKind::ItemRow, rl.itemIndex};
                }
            }
        }
    } else {
        // Sub-tab 1: Kết quả & Đo
        if (draw::PointInRect(x, y, m.resultsViewportRect)) {
            if (hasApplyResult_ && lastApplyResult_.needsReboot &&
                draw::PointInRect(x, y, m.resultRestartBtnRect)) {
                return {HitKind::BtnRestartNow, 0};
            }
            if (!busy_ && draw::PointInRect(x, y, m.btnRunBenchmarkRect)) {
                return {HitKind::BtnRunBenchmark, 0};
            }
            if (!busy_ && presentMonAvailable_ &&
                m.btnRunFpsRect.right > m.btnRunFpsRect.left &&
                draw::PointInRect(x, y, m.btnRunFpsRect)) {
                return {HitKind::BtnRunFps30s, 0};
            }
            if (draw::PointInRect(x, y, m.btnExportReportRect)) {
                return {HitKind::BtnExportReport, 0};
            }
            if (draw::PointInRect(x, y, m.btnSupportReportRect)) {
                return {HitKind::BtnExportSupportReport, 0};
            }
            if (draw::PointInRect(x, y, m.wipeHandleRect)) {
                return {HitKind::WipeDivider, 0};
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

    if (onboardingAnimActive_ && onboardingStartTickMs_ > 0ULL &&
        (::GetTickCount64() - onboardingStartTickMs_) >= 700ULL) {
        onboardingElapsed_ = kOnboardingDurSec;
        onboardingAnimActive_ = false;
    }

    const float preClampY = ActiveScroll().CurrentY();
    LayoutMetrics m = ComputeLayout(bounds);
    ActiveScroll().SetMaxScroll(m.maxScroll);

    auto shiftRectY = [](D2D1_RECT_F& r, float dy) noexcept {
        if (r.bottom > r.top) {
            r.top += dy;
            r.bottom += dy;
        }
    };

    if (bodyTab_ == BodyTab::Plan) {
        const float snappedY = planScroll_.SnappedY(ui.dpiScale);
        const float dy = preClampY - snappedY;
        if (std::fabs(dy) > 0.0001f) {
            shiftRectY(m.contextCardRect, dy);
            shiftRectY(m.biosBtnRect, dy);
            shiftRectY(m.secOptInBtnRect, dy);
            shiftRectY(m.secRestoreBtnRect, dy);
            shiftRectY(m.secOpenWinSecBtnRect, dy);
            for (auto& rl : m.itemRows) {
                shiftRectY(rl.rect, dy);
                shiftRectY(rl.controlRect, dy);
            }
        }
        if (m.maxScroll > 0.5f) {
            const float trH = (std::max)(20.0f, m.scrollTrackRect.bottom - m.scrollTrackRect.top);
            const float vpH = (std::max)(1.0f, m.listViewportRect.bottom - m.listViewportRect.top);
            const float vis = (std::clamp)(vpH / (std::max)(1.0f, m.contentHeight), 0.14f, 1.0f);
            const float thH = (std::max)(28.0f, trH * vis);
            const float ratio = (std::clamp)(snappedY / m.maxScroll, 0.0f, 1.0f);
            const float thT = m.scrollTrackRect.top + (trH - thH) * ratio;
            m.scrollThumbRect = D2D1::RectF(m.scrollTrackRect.left, thT, m.scrollTrackRect.right, thT + thH);
        }
    } else {
        const float snappedY = resultsScroll_.SnappedY(ui.dpiScale);
        const float dy = preClampY - snappedY;
        if (std::fabs(dy) > 0.0001f) {
            shiftRectY(m.resultBannerRect, dy);
            shiftRectY(m.resultRestartBtnRect, dy);
            shiftRectY(m.btnRunBenchmarkRect, dy);
            shiftRectY(m.btnRunFpsRect, dy);
            shiftRectY(m.btnExportReportRect, dy);
            shiftRectY(m.btnSupportReportRect, dy);
            shiftRectY(m.telemetryTableRect, dy);
            shiftRectY(m.processFieldRect, dy);
            shiftRectY(m.wipeHandleRect, dy);
            shiftRectY(m.recoveryHintRect, dy);
        }
        if (m.maxScroll > 0.5f) {
            const float trH = (std::max)(20.0f, m.scrollTrackRect.bottom - m.scrollTrackRect.top);
            const float vpH = (std::max)(1.0f, m.resultsViewportRect.bottom - m.resultsViewportRect.top);
            const float vis = (std::clamp)(vpH / (std::max)(1.0f, m.contentHeight), 0.14f, 1.0f);
            const float thH = (std::max)(28.0f, trH * vis);
            const float ratio = (std::clamp)(snappedY / m.maxScroll, 0.0f, 1.0f);
            const float thT = m.scrollTrackRect.top + (trH - thH) * ratio;
            m.scrollThumbRect = D2D1::RectF(m.scrollTrackRect.left, thT, m.scrollTrackRect.right, thT + thH);
        }
    }

    const float slideX = (slideAnimActive_ && !ui.reducedMotion && !SmoothScrollController::IsReducedMotionEnabled())
        ? draw::SnapDip(ui, (1.0f - EaseOutCubic(slideAnimElapsed_ / kBodySlideDurSec)) * 16.0f)
        : 0.0f;

    RenderTopHeader(ui, m);
    if (m.hasAlertBar) {
        RenderAlertBar(ui, m);
    }
    if (m.hasDriftBanner) {
        RenderDriftBanner(ui, m);
    }
    RenderSubTabBar(ui, m);

    if (bodyTab_ == BodyTab::Plan) {
        RenderPlanMap(ui, m);
        RenderPlanItemList(ui, m, slideX);
    } else {
        RenderResultsTab(ui, m, slideX);
    }

    RenderBottomBar(ui, m);

    // Floating overlays rendered LAST (strictly above content, ZERO PushLayer!)
    if (openPopup_ != PopupKind::None) {
        RenderPopups(ui, m);
    } else if (bodyTab_ == BodyTab::Plan && !planScroll_.IsAnimating() && hover_.kind == HitKind::ItemRow) {
        RenderHoverTooltip(ui, bounds, m);
    }
}

void HyperCoreSubView::RenderTopHeader(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.topBarRect;
    draw::FillRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BG);
    draw::DrawRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_CANVAS_BORDER, 1.0f);

    // Left: HYPERCORE + Layer chip + Machine summary
    DrawTextNoSnap(ui, L"HYPERCORE", fmtTitle_, m.titleRect, Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING);

    {
        const bool hcOn = layerStack_.hyperCoreActive;
        const std::wstring chipText = hcOn
            ? (L"Đang bật " + std::to_wstring((std::max)(1, layerStack_.hyperCoreItemCount)) + L" mục")
            : L"Gốc";
        draw::FillRoundRect(ui, m.layerChipRect, 11.0f, hcOn ? Theme::HC52_LAYER_HC_BG : Theme::HC52_LAYER_BASE_BG);
        draw::DrawRoundRect(ui, m.layerChipRect, 11.0f, hcOn ? Theme::HC52_LAYER_HC_BORDER : Theme::HC52_LAYER_BASE_BORDER, 1.0f);
        DrawTextNoSnap(
            ui, chipText, fmtBadge_, m.layerChipRect,
            hcOn ? Theme::W54_SEG_ACTIVE_TEXT : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER
        );
    }

    if (m.machineSummaryRect.right > m.machineSummaryRect.left + 40.0f) {
        const std::wstring mach = BuildMachineSummaryLine(hwSnapshot_, hwProfile_);
        DrawTextNoSnap(ui, mach, fmtSmall_, m.machineSummaryRect, Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING);
    }

    // Right 1: Segmented 4-Tier Selector (Gốc | Cơ bản | Trung bình | Cao)
    draw::FillRoundRect(ui, m.segTrackRect, 8.0f, Theme::W54_SEG_TRACK_BG);
    draw::DrawRoundRect(ui, m.segTrackRect, 8.0f, Theme::W54_SEG_TRACK_BORDER, 1.0f);

    if (currentLevel_ != HyperCoreLevel::Custom) {
        const float clampedPos = (std::clamp)(segVisualPos_, 0.0f, 3.0f);
        const int idx0 = (std::clamp)(static_cast<int>(std::floor(clampedPos)), 0, 3);
        const int idx1 = (std::clamp)(idx0 + 1, 0, 3);
        const float frac = clampedPos - static_cast<float>(idx0);
        const D2D1_RECT_F& r0 = m.segRects[static_cast<size_t>(idx0)];
        const D2D1_RECT_F& r1 = m.segRects[static_cast<size_t>(idx1)];
        const D2D1_RECT_F pillR = D2D1::RectF(
            r0.left + (r1.left - r0.left) * frac,
            r0.top,
            r0.right + (r1.right - r0.right) * frac,
            r0.bottom
        );
        draw::FillRoundRect(ui, pillR, 6.0f, Theme::W54_SEG_ACTIVE_BG);
        draw::DrawRoundRect(ui, pillR, 6.0f, Theme::W54_SEG_ACTIVE_BORDER, 1.0f);
    }

    const int activeTier = (currentLevel_ == HyperCoreLevel::Custom) ? -1 : LevelToTierIndex(currentLevel_);
    for (int i = 0; i < 4; ++i) {
        const bool isAct = (i == activeTier);
        const bool isHov = (!isAct && hover_.kind == HitKind::TierSegment && hover_.index == i);
        const D2D1_RECT_F& sr = m.segRects[static_cast<size_t>(i)];
        if (isHov) {
            draw::FillRoundRect(ui, sr, 6.0f, Theme::WithAlpha(Theme::W54_SEG_ACTIVE_BG, 0.55f));
        }
        DrawTextNoSnap(
            ui,
            kTierLabels[static_cast<size_t>(i)],
            isAct ? fmtSmallBold_ : fmtSmall_,
            sr,
            isAct ? Theme::W54_SEG_ACTIVE_TEXT : (isHov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY),
            DWRITE_TEXT_ALIGNMENT_CENTER
        );
    }

    // Right 2: Purpose Dropdown Trigger
    {
        const bool open = (openPopup_ == PopupKind::PurposeDropdown);
        const bool hov = (hover_.kind == HitKind::PurposeDropdownBtn);
        const bool hasPreset = (activePreset_ != HyperCorePreset::None);
        draw::FillRoundRect(
            ui, m.btnPurposeRect, 8.0f,
            (open || hasPreset) ? Theme::HC52_CHIP_ACTIVE_BG : (hov ? Theme::W54_MENU_HOVER : Theme::W54_MENU_BG)
        );
        draw::DrawRoundRect(
            ui, m.btnPurposeRect, 8.0f,
            (open || hasPreset) ? Theme::W54_SEG_ACTIVE_BORDER : (hov ? Theme::BORDER_ACTIVE : Theme::W54_MENU_BORDER),
            1.0f
        );
        const std::wstring lbl = std::wstring(PresetDisplayLabel(activePreset_)) + L" \u25BE";
        DrawTextNoSnap(
            ui, lbl, (hasPreset || open) ? fmtSmallBold_ : fmtSmall_,
            D2D1::RectF(m.btnPurposeRect.left + 8.0f, m.btnPurposeRect.top, m.btnPurposeRect.right - 6.0f, m.btnPurposeRect.bottom),
            (hasPreset || open) ? Theme::W54_SEG_ACTIVE_TEXT : Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_CENTER
        );
    }

    // Right 3: Compact "Dùng gợi ý" Button
    {
        const bool hov = (hover_.kind == HitKind::UseRecBtn);
        const bool prs = (pressed_.kind == HitKind::UseRecBtn);
        draw::DrawSecondaryButton(ui, m.btnUseRecRect, L"Dùng gợi ý", hov && !busy_, prs && !busy_, 8.0f);
    }

    // Right 4: Overflow "⋯" Button
    {
        const bool open = (openPopup_ == PopupKind::OverflowMenu);
        const bool hov = (hover_.kind == HitKind::OverflowBtn);
        draw::FillRoundRect(
            ui, m.btnOverflowRect, 8.0f,
            open ? Theme::HC52_CHIP_ACTIVE_BG : (hov ? Theme::W54_MENU_HOVER : Theme::W54_MENU_BG)
        );
        draw::DrawRoundRect(
            ui, m.btnOverflowRect, 8.0f,
            open ? Theme::W54_SEG_ACTIVE_BORDER : (hov ? Theme::BORDER_ACTIVE : Theme::W54_MENU_BORDER),
            1.0f
        );
        const float ocx = (m.btnOverflowRect.left + m.btnOverflowRect.right) * 0.5f;
        const float ocy = (m.btnOverflowRect.top + m.btnOverflowRect.bottom) * 0.5f;
        const D2D1_COLOR_F dotCol = open ? Theme::W54_SEG_ACTIVE_TEXT : Theme::TEXT_SECONDARY;
        draw::FillCircle(ui, ocx - 5.5f, ocy, 1.6f, dotCol);
        draw::FillCircle(ui, ocx,        ocy, 1.6f, dotCol);
        draw::FillCircle(ui, ocx + 5.5f, ocy, 1.6f, dotCol);
    }
}

void HyperCoreSubView::RenderAlertBar(const UiResources& ui, const LayoutMetrics& m) const {
    const AlertKind kind = ActiveAlertKind();
    if (kind == AlertKind::None) {
        return;
    }
    const D2D1_RECT_F& r = m.alertBarRect;
    const bool isRiskTone = (kind == AlertKind::VssFailed || kind == AlertKind::CrashGuard);
    const bool isCorpTone = (kind == AlertKind::CorporateManaged);

    const D2D1_COLOR_F bgCol = isRiskTone
        ? Theme::W54_RISK_HIGH_BG
        : (isCorpTone ? Theme::W53_CORP_BG : Theme::W54_RISK_WARN_BG);
    const D2D1_COLOR_F bdCol = isRiskTone
        ? Theme::W54_RISK_HIGH_BORDER
        : (isCorpTone ? Theme::W53_CORP_BORDER : Theme::W54_RISK_WARN_BORDER);
    const D2D1_COLOR_F fgCol = isRiskTone
        ? Theme::W54_RISK_HIGH_TEXT
        : (isCorpTone ? Theme::W53_CORP_TEXT : Theme::W54_RISK_WARN_TEXT);

    draw::FillRoundRect(ui, r, 9.0f, bgCol);
    draw::DrawRoundRect(ui, r, 9.0f, bdCol, 1.0f);

    std::wstring msg;
    const wchar_t* priLbl = nullptr;
    const wchar_t* secLbl = nullptr;
    if (kind == AlertKind::VssFailed) {
        msg = vssFailedReason_.empty()
            ? L"Không tạo được điểm khôi phục hệ thống. Bạn có muốn tiếp tục áp dụng không?"
            : (L"Điểm khôi phục thất bại: " + vssFailedReason_);
        priLbl = L"Tiếp tục không cần VSS";
        secLbl = L"Hủy";
    } else if (kind == AlertKind::CrashGuard) {
        msg = crashGuardNoticeText_.empty()
            ? L"Phát hiện lần tắt máy bất thường gần đây — bạn có thể hoàn tác lớp vừa áp."
            : crashGuardNoticeText_;
        priLbl = L"Khôi phục lớp vừa áp";
    } else if (kind == AlertKind::HealthGate) {
        msg = healthGate_.summary.empty()
            ? L"Kiểm tra tự động sau khởi động phát hiện mục cần chú ý."
            : healthGate_.summary;
        priLbl = L"Hoàn tác HyperCore";
    } else if (kind == AlertKind::LegacyRisky) {
        msg = legacyRiskySummary_.empty()
            ? (L"Phát hiện " + std::to_wstring(legacyRiskyCount_) + L" tinh chỉnh đang bật có thể ảnh hưởng ổn định.")
            : legacyRiskySummary_;
        priLbl = L"Xem và khôi phục";
    } else if (kind == AlertKind::CorporateManaged) {
        msg = corporateBannerText_.empty()
            ? L"Máy do công ty quản lý — chính sách tổ chức có thể ghi đè một số tinh chỉnh."
            : corporateBannerText_;
    }

    const float textRight = (priLbl && m.alertPrimaryBtnRect.left > r.left + 80.0f)
        ? (m.alertPrimaryBtnRect.left - 10.0f)
        : (r.right - 12.0f);
    DrawTextNoSnap(ui, msg, fmtSmallBold_, D2D1::RectF(r.left + 12.0f, r.top, textRight, r.bottom), fgCol);

    if (priLbl) {
        draw::DrawSecondaryButton(
            ui, m.alertPrimaryBtnRect, priLbl,
            hover_.kind == HitKind::AlertPrimaryBtn,
            pressed_.kind == HitKind::AlertPrimaryBtn,
            7.0f
        );
    }
    if (secLbl) {
        draw::DrawSecondaryButton(
            ui, m.alertSecondaryBtnRect, secLbl,
            hover_.kind == HitKind::AlertSecondaryBtn,
            pressed_.kind == HitKind::AlertSecondaryBtn,
            7.0f
        );
    }
}

void HyperCoreSubView::RenderDriftBanner(const UiResources& ui, const LayoutMetrics& m) const {
    if (!m.hasDriftBanner) {
        return;
    }

    const D2D1_RECT_F& bar = m.driftBarRect;
    draw::FillRoundRect(ui, bar, 9.0f, Theme::W54_DRIFT_BG);
    draw::DrawRoundRect(ui, bar, 9.0f, Theme::W54_DRIFT_BORDER, 1.0f);

    const float cy = (bar.top + bar.bottom) * 0.5f;
    draw::FillCircle(ui, bar.left + 14.0f, cy, 3.5f, Theme::HC52_WARN_DOT);

    const size_t driftCount = !drift_.driftedItems.empty()
        ? drift_.driftedItems.size()
        : drift_.driftedItemIds.size();
    if (driftCount == 0u) {
        return;
    }
    const std::wstring msg = L"Windows vừa đổi " + std::to_wstring(driftCount) + L" mục";
    DrawTextNoSnap(
        ui, msg, fmtSmallBold_,
        D2D1::RectF(bar.left + 25.0f, bar.top, (std::max)(bar.left + 80.0f, m.driftExpandBtnRect.left - 8.0f), bar.bottom),
        Theme::W54_DRIFT_TEXT
    );

    auto drawDriftBtn = [&](const D2D1_RECT_F& br, const wchar_t* label, bool hov, bool primary) {
        draw::FillRoundRect(
            ui, br, 7.0f,
            primary
                ? (hov ? Theme::W54_DRIFT_BTN_HOVER : Theme::W54_DRIFT_BTN_BG)
                : (hov ? Theme::W54_MENU_BG : Theme::WithAlpha(Theme::W54_MENU_BG, 0.72f))
        );
        draw::DrawRoundRect(ui, br, 7.0f, Theme::W54_DRIFT_BORDER, 1.0f);
        DrawTextNoSnap(ui, label, fmtBadge_, br, Theme::W54_DRIFT_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER);
    };

    drawDriftBtn(m.driftExpandBtnRect, driftExpanded_ ? L"Thu gọn" : L"Xem", hover_.kind == HitKind::DriftExpandBtn, false);
    drawDriftBtn(m.driftReapplyBtnRect, L"Áp dụng lại các mục này", hover_.kind == HitKind::DriftReapplyBtn, true);
    drawDriftBtn(m.driftDismissBtnRect, L"Bỏ qua lần này", hover_.kind == HitKind::DriftDismissBtn, false);

    if (m.hasDriftExpandedList) {
        const D2D1_RECT_F& exp = m.driftExpandedRect;
        draw::FillRoundRect(ui, exp, 9.0f, Theme::W54_DRIFT_BG);
        draw::DrawRoundRect(ui, exp, 9.0f, Theme::W54_DRIFT_BORDER, 1.0f);

        float ry = exp.top + 6.0f;
        const size_t total = !drift_.driftedItems.empty()
            ? drift_.driftedItems.size()
            : drift_.driftedItemIds.size();
        const size_t limit = (std::min)(total, static_cast<size_t>(5u));

        for (size_t i = 0; i < limit; ++i) {
            std::wstring name = L"Cấu hình hệ thống Windows";
            std::wstring zoneLbl;
            if (i < drift_.driftedItems.size()) {
                if (!drift_.driftedItems[i].viName.empty()) {
                    name = drift_.driftedItems[i].viName;
                }
                const size_t zIdx = static_cast<size_t>(drift_.driftedItems[i].zone);
                if (zIdx < kHyperCoreZoneCount) {
                    zoneLbl = kZoneShortLabels[zIdx];
                }
            }
            draw::FillCircle(ui, exp.left + 16.0f, ry + 10.0f, 2.2f, Theme::W54_DRIFT_TEXT);
            const std::wstring line = zoneLbl.empty() ? name : (name + L"  —  " + zoneLbl);
            DrawTextNoSnap(
                ui, line, fmtSmall_,
                D2D1::RectF(exp.left + 26.0f, ry, exp.right - 12.0f, ry + 20.0f),
                Theme::W54_DRIFT_TEXT
            );
            ry += 21.0f;
        }
        if (total > 5u) {
            const std::wstring more = L"... và " + std::to_wstring(total - 5u) + L" mục khác";
            DrawTextNoSnap(
                ui, more, fmtSmall_,
                D2D1::RectF(exp.left + 26.0f, ry, exp.right - 12.0f, ry + 20.0f),
                Theme::W54_DISABLED_REASON
            );
        }
    }
}

void HyperCoreSubView::RenderSubTabBar(const UiResources& ui, const LayoutMetrics& m) const {
    const float divY = m.tabBarRect.bottom - 0.5f;
    draw::DrawLine(ui, m.tabBarRect.left, divY, m.tabBarRect.right, divY, Theme::SUBTAB_DIVIDER, 1.0f);

    static constexpr std::array<const wchar_t*, 2> kTabNames = {
        L"Kế hoạch",
        L"Kết quả & Đo",
    };

    for (int i = 0; i < 2; ++i) {
        const bool isAct = (static_cast<int>(bodyTab_) == i);
        const bool isHov = (!isAct && hover_.kind == HitKind::BodyTabBtn && hover_.index == i);
        const D2D1_RECT_F& tr = m.tabRects[static_cast<size_t>(i)];

        DrawTextNoSnap(
            ui,
            kTabNames[static_cast<size_t>(i)],
            isAct ? fmtBodyBold_ : fmtBody_,
            D2D1::RectF(tr.left, tr.top, tr.right, tr.bottom - 3.0f),
            isAct ? Theme::W54_SEG_ACTIVE_TEXT : (isHov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY),
            DWRITE_TEXT_ALIGNMENT_CENTER
        );

        if (isAct) {
            draw::FillRoundRect(
                ui,
                D2D1::RectF(tr.left + 4.0f, tr.bottom - 2.5f, tr.right - 4.0f, tr.bottom),
                1.25f,
                Theme::SIDEBAR_ACCENT_BAR
            );
        }
    }

    if (m.tabRightHintRect.right - m.tabRightHintRect.left > 140.0f) {
        std::wstring hint;
        if (bodyTab_ == BodyTab::Plan) {
            const auto& zs = zoneSnapshots_[static_cast<size_t>(selectedZone_)];
            hint = zs.viTitle + L": " + std::to_wstring(zs.appliedCount) + L"/" +
                   std::to_wstring(zs.applicableCount) + L" mục đang bật";
            if (zs.draftChangedCount > 0) {
                hint += L" • " + std::to_wstring(zs.draftChangedCount) + L" thay đổi chờ áp";
            }
        } else {
            hint = L"Số liệu đọc thật từ Windows — chưa đo sẽ hiển thị Chưa đo";
        }
        DrawTextNoSnap(ui, hint, fmtSmall_, m.tabRightHintRect, Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_TRAILING);
    }
}

void HyperCoreSubView::RenderPlanMap(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.mapRect;
    draw::FillRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_CANVAS_BG);
    draw::DrawRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_CANVAS_BORDER, 1.0f);

    ui.rt->PushAxisAlignedClip(
        D2D1::RectF(r.left + 1.0f, r.top + 1.0f, r.right - 1.0f, r.bottom - 1.0f),
        D2D1_ANTIALIAS_MODE_ALIASED
    );

    // Subtle architectural circuit bus lines connecting 3x3 rows & central spine
    const D2D1_COLOR_F traceCol = Theme::WithAlpha(Theme::HC52_STROKE_IDLE, 0.35f);
    for (int row = 0; row < 3; ++row) {
        const D2D1_POINT_2F pL = m.nodes[static_cast<size_t>(row * 3)].center;
        const D2D1_POINT_2F pR = m.nodes[static_cast<size_t>(row * 3 + 2)].center;
        draw::DrawLine(ui, pL.x, pL.y, pR.x, pR.y, traceCol, 1.2f);
    }
    draw::DrawLine(ui, m.nodes[1].center.x, m.nodes[1].center.y, m.nodes[7].center.x, m.nodes[7].center.y, traceCol, 1.2f);

    // 9 real-hardware zones with bespoke cached vector glyphs & progress rings
    float effOnboardingElapsed = kOnboardingDurSec;
    bool onboardingRunning = false;
    if (onboardingAnimActive_) {
        const uint64_t wallMs = (onboardingStartTickMs_ > 0ULL)
            ? (::GetTickCount64() - onboardingStartTickMs_)
            : 0ULL;
        effOnboardingElapsed = (std::max)(onboardingElapsed_, static_cast<float>(wallMs) * 0.001f);
        onboardingRunning = (effOnboardingElapsed < kOnboardingDurSec);
    }

    for (size_t i = 0; i < kHyperCoreZoneCount; ++i) {
        const auto& ng = m.nodes[i];
        const auto& zs = zoneSnapshots_[i];

        float reveal = 1.0f;
        if (onboardingRunning) {
            const float delay = static_cast<float>(i) * 0.045f;
            reveal = EaseOutCubic((effOnboardingElapsed - delay) / 0.22f);
            if (reveal <= 0.01f) {
                continue;
            }
        }

        const bool isSelected = (static_cast<int>(selectedZone_) == static_cast<int>(i));
        const bool isHovered  = (hover_.kind == HitKind::MapNode && hover_.index == static_cast<int>(i));
        const bool isFocused  = (focusedZoneIdx_ == static_cast<int>(i));
        const float rNode     = ng.radius * (0.88f + 0.12f * reveal);

        if (isSelected) {
            draw::FillRoundRect(ui, ng.cellRect, 10.0f, Theme::WithAlpha(Theme::HC52_NODE_BG_SELECTED, 0.65f * reveal));
            draw::DrawRoundRect(ui, ng.cellRect, 10.0f, Theme::WithAlpha(Theme::W54_SEG_ACTIVE_BORDER, reveal), 1.0f);
        } else if (isHovered) {
            draw::FillRoundRect(ui, ng.cellRect, 10.0f, Theme::WithAlpha(Theme::HC52_NODE_BG_HOVER, 0.70f * reveal));
        }

        if (isFocused) {
            draw::DrawRoundRect(ui, ng.cellRect, 10.0f, Theme::HC52_FOCUS_RING, 1.8f);
        }

        // Circle surface + ring
        draw::FillCircle(
            ui, ng.center.x, ng.center.y, rNode,
            Theme::WithAlpha(isSelected ? Theme::W54_MENU_BG : Theme::HC52_NODE_BG, reveal)
        );

        if (zs.allInapplicable || zs.applicableCount == 0) {
            draw::DrawCircle(ui, ng.center.x, ng.center.y, rNode, Theme::WithAlpha(Theme::HC52_STROKE_INAPPLICABLE, reveal), 1.0f);
        } else {
            draw::DrawCircle(ui, ng.center.x, ng.center.y, rNode, Theme::WithAlpha(Theme::HC52_STROKE_IDLE, 0.70f * reveal), 1.4f);

            const float frac = (std::clamp)(
                static_cast<float>(zs.appliedCount) / static_cast<float>((std::max)(1, zs.applicableCount)),
                0.0f, 1.0f
            );
            if (frac >= 0.999f || (applying_ && zoneCompletedInApply_[i])) {
                draw::DrawCircle(ui, ng.center.x, ng.center.y, rNode, Theme::WithAlpha(Theme::HC52_STROKE_APPLIED, reveal), 2.3f);
            } else if (frac > 0.001f) {
                DrawArcSegment(
                    ui, ng.center.x, ng.center.y, rNode, -90.0f, 360.0f * frac,
                    Theme::WithAlpha(Theme::HC52_STROKE_APPLIED, reveal), 2.3f, solidRoundStroke_
                );
            }

            if (zs.draftChangedCount > 0 && !(applying_ && zoneCompletedInApply_[i])) {
                const bool isLiveStep = (applying_ && applyStepAnimActive_ && applyStepZone_ == zs.zone);
                const float stepT = isLiveStep ? EaseInOutCubic(applyStepElapsed_ / kApplyStepDurSec) : 0.0f;
                const D2D1_COLOR_F dashCol = draw::ApplyContentAlpha(ui, Theme::WithAlpha(Theme::HC52_STROKE_DRAFT, reveal));
                if (dashCol.a > 0.001f) {
                    ui.brush->SetColor(dashCol);
                    ui.rt->DrawEllipse(D2D1::Ellipse(ng.center, rNode + 2.8f, rNode + 2.8f), ui.brush, 1.6f, dashedStroke_);
                }
                if (isLiveStep && stepT > 0.01f) {
                    DrawArcSegment(
                        ui, ng.center.x, ng.center.y, rNode + 2.8f, -90.0f, 360.0f * stepT,
                        Theme::HC52_STROKE_APPLIED, 2.0f, solidRoundStroke_
                    );
                }
            }
        }

        // Cached custom vector glyph
        if (zoneGlyphs_[i]) {
            D2D1_COLOR_F gCol = Theme::HC52_GLYPH_IDLE;
            if (zs.allInapplicable || zs.applicableCount == 0) {
                gCol = Theme::HC52_GLYPH_MUTED;
            } else if (isSelected || zs.appliedCount > 0 || zs.draftChangedCount > 0) {
                gCol = Theme::HC52_GLYPH_ACTIVE;
            }
            const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, Theme::WithAlpha(gCol, reveal));
            if (eff.a > 0.001f) {
                D2D1::Matrix3x2F prevTx{};
                ui.rt->GetTransform(&prevTx);
                const float gScale = (std::clamp)(rNode / 22.0f, 0.72f, 1.0f);
                ui.rt->SetTransform(
                    D2D1::Matrix3x2F::Scale(gScale, gScale) *
                    D2D1::Matrix3x2F::Translation(ng.center.x, ng.center.y) *
                    prevTx
                );
                ui.brush->SetColor(eff);
                ui.rt->DrawGeometry(zoneGlyphs_[i], ui.brush, 1.7f, solidRoundStroke_);
                ui.rt->SetTransform(prevTx);
            }
        }

        // Orange drift dot ONLY when zoneSnapshots_[i].hasDrift == true!
        if (zs.hasDrift) {
            const float dx = ng.center.x + rNode * 0.74f;
            const float dy = ng.center.y - rNode * 0.74f;
            draw::FillCircle(ui, dx, dy, 4.6f, Theme::HC52_DRAWER_BG);
            draw::FillCircle(ui, dx, dy, 3.2f, Theme::HC52_WARN_DOT);
        }

        // Label + applied/total counter
        DrawTextNoSnap(
            ui,
            kZoneShortLabels[i],
            isSelected ? fmtSmallBold_ : fmtSmall_,
            ng.labelRect,
            (zs.allInapplicable || zs.applicableCount == 0)
                ? Theme::TEXT_MUTED
                : (isSelected ? Theme::W54_SEG_ACTIVE_TEXT : Theme::TEXT_PRIMARY),
            DWRITE_TEXT_ALIGNMENT_CENTER
        );

        const std::wstring cntText = (zs.applicableCount > 0)
            ? (std::to_wstring(zs.appliedCount) + L"/" + std::to_wstring(zs.applicableCount))
            : L"—";
        DrawTextNoSnap(
            ui,
            cntText,
            fmtBadge_,
            ng.countRect,
            (zs.draftChangedCount > 0) ? Theme::W54_SEG_ACTIVE_TEXT : Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_CENTER
        );
    }

    // Bottom 1-line hover/context hint
    std::wstring caption;
    if (hover_.kind == HitKind::MapNode && hover_.index >= 0 &&
        hover_.index < static_cast<int>(kHyperCoreZoneCount)) {
        caption = kZoneHoverHints[static_cast<size_t>(hover_.index)];
    } else if (applying_ && !applyProgress_.statusText.empty()) {
        caption = applyProgress_.statusText;
    } else {
        caption = L"Chọn vùng để xem chi tiết • Dùng Tab hoặc phím mũi tên để điều hướng";
    }
    DrawTextNoSnap(ui, caption, fmtBadge_, m.mapCaptionRect, Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER);

    ui.rt->PopAxisAlignedClip();
}

void HyperCoreSubView::RenderPlanItemList(const UiResources& ui, const LayoutMetrics& m, float slideX) const {
    const D2D1_RECT_F& card = m.listCardRect;
    draw::FillRoundRect(ui, card, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BG);
    draw::DrawRoundRect(ui, card, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BORDER, 1.0f);

    const D2D1_RECT_F& hdr = m.listHeaderRect;
    const auto& zs = zoneSnapshots_[static_cast<size_t>(selectedZone_)];

    // Header: Zone title + optional emerald-teal "N mới" tag + 1-line real hardware sentence
    int zoneNewCount = 0;
    for (int itemIdx : selectedZoneItemIndices_) {
        if (itemIdx >= 0 && static_cast<size_t>(itemIdx) < items_.size() &&
            IsPlanItemNew(items_[static_cast<size_t>(itemIdx)])) {
            ++zoneNewCount;
        }
    }

    float titleRight = hdr.right - 14.0f;
    if (zoneNewCount > 0) {
        const std::wstring tag = std::to_wstring(zoneNewCount) + L" mới";
        const float tagW = (std::clamp)(
            draw::MeasureTextWidth(ui, tag, fmtBadge_ ? fmtBadge_ : ui.fontBadge, 90.0f) + 24.0f,
            52.0f, 92.0f
        );
        const D2D1_RECT_F tagR = D2D1::RectF(hdr.right - 14.0f - tagW, hdr.top + 8.0f, hdr.right - 14.0f, hdr.top + 26.0f);
        titleRight = tagR.left - 8.0f;
        draw::FillRoundRect(ui, tagR, 7.0f, Theme::W54_NEW_BG);
        draw::DrawRoundRect(ui, tagR, 7.0f, Theme::W54_NEW_BORDER, 1.0f);
        draw::FillCircle(ui, tagR.left + 8.5f, (tagR.top + tagR.bottom) * 0.5f, 2.8f, Theme::W54_NEW_DOT);
        DrawTextNoSnap(
            ui, tag, fmtBadge_,
            D2D1::RectF(tagR.left + 14.0f, tagR.top, tagR.right - 4.0f, tagR.bottom),
            Theme::W54_NEW_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER
        );
    }

    const std::wstring hTitle = zs.viTitle + L" (" + std::to_wstring(zs.appliedCount) + L"/" +
                                std::to_wstring(zs.applicableCount) + L")";
    DrawTextNoSnap(
        ui, hTitle, fmtTitle_,
        D2D1::RectF(hdr.left + 14.0f + slideX, hdr.top + 6.0f, titleRight, hdr.top + 26.0f),
        Theme::TEXT_PRIMARY
    );
    const std::wstring hSub = CleanHardwareDisplayText(
        HyperCoreOrchestrator::BuildZoneHeaderSentence(selectedZone_, items_, hwSnapshot_)
    );
    DrawTextNoSnap(
        ui, hSub, fmtSmall_,
        D2D1::RectF(hdr.left + 14.0f + slideX, hdr.top + 27.0f, hdr.right - 14.0f, hdr.bottom - 4.0f),
        Theme::TEXT_SECONDARY
    );
    draw::DrawLine(ui, hdr.left + 10.0f, hdr.bottom, hdr.right - 10.0f, hdr.bottom, Theme::W54_GROUP_DIVIDER, 1.0f);

    // Scrollable item list (PushAxisAlignedClip + ScopedScrollTextMode + integer pixel-snapped scroll)
    ui.rt->PushAxisAlignedClip(m.listViewportRect, D2D1_ANTIALIAS_MODE_ALIASED);
    {
        draw::ScopedScrollTextMode scrollMode(ui, planScroll_.IsAnimating());
        const UiResources scrollUi = scrollMode.MakeUi(ui);

        // Optional Zone Context Card (ThermalPower BIOS hints or GameApps summary) with viewport culling
        const bool ctxVisible = (m.contextCardRect.bottom > m.contextCardRect.top) &&
                                (m.contextCardRect.bottom >= m.listViewportRect.top - 4.0f) &&
                                (m.contextCardRect.top <= m.listViewportRect.bottom + 4.0f);
        if (selectedZone_ == HyperCoreZoneId::ThermalPower && ctxVisible) {
            D2D1_RECT_F cr = m.contextCardRect;
            cr.left += slideX; cr.right += slideX;
            draw::FillRoundRect(scrollUi, cr, 10.0f, Theme::W54_REPORT_CARD_BG);
            draw::DrawRoundRect(scrollUi, cr, 10.0f, Theme::W54_REPORT_CARD_BORDER, 1.0f);
            DrawTextNoSnap(scrollUi, L"Gợi ý phần cứng & BIOS (chỉ đọc)", fmtSmallBold_,
                           D2D1::RectF(cr.left + 10.0f, cr.top + 6.0f, cr.right - 10.0f, cr.top + 23.0f), Theme::TEXT_PRIMARY);
            const std::wstring ramLine = biosRecs_.ramChannelSummary.empty()
                ? L"RAM: chưa có dữ liệu kênh nhớ"
                : biosRecs_.ramChannelSummary;
            const std::wstring hzLine = biosRecs_.displayHzHint.empty()
                ? (L"Màn hình " + std::to_wstring(biosRecs_.displayHz) + L" Hz • Khóa FPS gợi ý: " +
                   std::to_wstring(biosRecs_.recommendedFrameCap))
                : biosRecs_.displayHzHint;
            DrawTextNoSnap(scrollUi, ramLine, fmtSmall_,
                           D2D1::RectF(cr.left + 10.0f, cr.top + 24.0f, cr.right - 10.0f, cr.top + 42.0f), Theme::TEXT_SECONDARY);
            DrawTextNoSnap(scrollUi, hzLine, fmtSmall_,
                           D2D1::RectF(cr.left + 10.0f, cr.top + 43.0f, m.biosBtnRect.left - 8.0f + slideX, cr.top + 64.0f), Theme::TEXT_SECONDARY);
            D2D1_RECT_F br = m.biosBtnRect;
            br.left += slideX; br.right += slideX;
            draw::DrawSecondaryButton(scrollUi, br, L"Vào BIOS UEFI",
                                      hover_.kind == HitKind::BiosRebootBtn,
                                      pressed_.kind == HitKind::BiosRebootBtn, 7.0f);
        } else if (selectedZone_ == HyperCoreZoneId::GameApps && ctxVisible) {
            D2D1_RECT_F cr = m.contextCardRect;
            cr.left += slideX; cr.right += slideX;
            draw::FillRoundRect(scrollUi, cr, 10.0f, Theme::W54_REPORT_CARD_BG);
            draw::DrawRoundRect(scrollUi, cr, 10.0f, Theme::W54_REPORT_CARD_BORDER, 1.0f);
            const std::wstring gLine = gameSummary_.summaryLine.empty()
                ? (L"Phát hiện " + std::to_wstring(gameSummary_.installedGamesCount) +
                   L" trò chơi • Khóa FPS gợi ý: " + std::to_wstring(gameSummary_.recommendedFrameCap) + L" FPS")
                : gameSummary_.summaryLine;
            DrawTextNoSnap(scrollUi, gLine, fmtSmall_,
                           D2D1::RectF(cr.left + 10.0f, cr.top + 4.0f, cr.right - 10.0f, cr.bottom - 4.0f), Theme::TEXT_SECONDARY);
        } else if (selectedZone_ == HyperCoreZoneId::Security && ctxVisible) {
            int applicableSec = 0;
            int activeSec = 0;
            for (int idx : selectedZoneItemIndices_) {
                const auto& it = items_[static_cast<size_t>(idx)];
                if (it.applicable && !it.locked) {
                    ++applicableSec;
                }
                if (it.liveState == HyperCoreItemLiveState::Applied) {
                    ++activeSec;
                }
            }
            D2D1_RECT_F cr = m.contextCardRect;
            cr.left += slideX; cr.right += slideX;
            draw::FillRoundRect(scrollUi, cr, 10.0f, Theme::HC52_WARN_BG);
            draw::DrawRoundRect(scrollUi, cr, 10.0f, Theme::HC52_WARN_BORDER, 1.0f);
            const std::wstring head = secBatchArmed_
                ? (L"Xác nhận tắt " + std::to_wstring(applicableSec) + L" mục bảo mật tương thích? (Bấm lại để áp dụng)")
                : (secRestoreArmed_
                       ? (L"Xác nhận khôi phục gốc " + std::to_wstring(activeSec) + L" mục bảo mật đang bật?")
                       : (L"Nhóm Opt-in bảo mật Windows (KHÔNG bao giờ tự bật) • " +
                          std::to_wstring(activeSec) + L"/" + std::to_wstring(applicableSec) + L" đang bật"));
            DrawTextNoSnap(scrollUi, head, fmtSmallBold_,
                           D2D1::RectF(cr.left + 10.0f, cr.top + 6.0f, cr.right - 10.0f, cr.top + 24.0f), Theme::HC52_RISK_ACCENT);
            const std::wstring warn = secBatchArmed_
                ? L"Cảnh báo: tăng rủi ro virus/mã độc, mạng công cộng, tường lửa 3 hồ sơ & Hyper-V, có thể xung đột anti-cheat (Vanguard/EAC/BattlEye)."
                : L"Tự ẩn/khóa mục không hỗ trợ trên Win 7/8. Có sao lưu gốc và hoàn tác 100%; chỉnh Defender thủ công trong Windows Security.";
            DrawTextNoSnap(scrollUi, warn, fmtSmall_,
                           D2D1::RectF(cr.left + 10.0f, cr.top + 24.0f, cr.right - 10.0f, m.secOptInBtnRect.top - 4.0f), Theme::TEXT_SECONDARY);
            D2D1_RECT_F b1 = m.secOptInBtnRect;
            D2D1_RECT_F b2 = m.secRestoreBtnRect;
            D2D1_RECT_F b3 = m.secOpenWinSecBtnRect;
            b1.left += slideX; b1.right += slideX;
            b2.left += slideX; b2.right += slideX;
            b3.left += slideX; b3.right += slideX;
            draw::DrawSecondaryButton(
                scrollUi, b1,
                secBatchArmed_ ? L"Xác nhận tắt nhóm" : L"Bật nhóm Opt-in",
                hover_.kind == HitKind::SecOptInBatchBtn,
                pressed_.kind == HitKind::SecOptInBatchBtn, 7.0f);
            draw::DrawSecondaryButton(
                scrollUi, b2,
                secRestoreArmed_ ? L"Xác nhận khôi phục" : L"Khôi phục gốc 100%",
                hover_.kind == HitKind::SecRestoreAllBtn,
                pressed_.kind == HitKind::SecRestoreAllBtn, 7.0f);
            draw::DrawSecondaryButton(
                scrollUi, b3,
                L"Mở Windows Security",
                hover_.kind == HitKind::SecOpenWinSecBtn,
                pressed_.kind == HitKind::SecOpenWinSecBtn, 7.0f);
        }

        // Item rows (viewport-culled)
        for (size_t ri = 0; ri < m.itemRows.size(); ++ri) {
            const auto& rl = m.itemRows[ri];
            if (rl.rect.bottom < m.listViewportRect.top - 4.0f || rl.rect.top > m.listViewportRect.bottom + 4.0f) {
                continue;
            }
            const auto& item = items_[static_cast<size_t>(rl.itemIndex)];
            const bool isLocked  = rl.isLocked;
            const bool liveOn    = IsLiveApplied(item.liveState);
            const bool draftDiff = (!isLocked && item.draftSelected != liveOn);
            const bool isHov     = (hover_.index == rl.itemIndex) &&
                                   (hover_.kind == HitKind::ItemRow || hover_.kind == HitKind::ItemToggle || hover_.kind == HitKind::ItemHoldBtn);
            const bool isKeyFoc  = (focusedRowIdx_ == static_cast<int>(ri));

            D2D1_RECT_F rr = rl.rect;
            rr.left += slideX; rr.right += slideX;

            D2D1_COLOR_F rowBg = Theme::HC52_DRAWER_BG;
            if (isLocked)       rowBg = Theme::HC52_DRAWER_ROW_LOCKED;
            else if (draftDiff) rowBg = Theme::HC52_DRAWER_ROW_DRAFT;
            else if (isHov)     rowBg = Theme::HC52_DRAWER_ROW_HOVER;

            draw::FillRoundRect(scrollUi, rr, 10.0f, rowBg);
            draw::DrawRoundRect(
                scrollUi, rr, 10.0f,
                isKeyFoc ? Theme::HC52_FOCUS_RING : (draftDiff ? Theme::HC52_STROKE_DRAFT : Theme::W54_GROUP_DIVIDER),
                isKeyFoc ? 1.8f : 1.0f
            );

            const float textLeft  = rr.left + 12.0f;
            const float textRight = rl.controlRect.left + slideX - 12.0f;

            // Line 1: Title + optional emerald-teal "Mới" + W54_RISK_* badge + optional Reboot + Draft diff
            const bool isNew = IsPlanItemNew(item);
            const std::wstring riskTxt = FormatRiskVietnamese(item.risk);
            const float riskW = (item.risk == HyperCoreRisk::Warn) ? 62.0f : 54.0f;
            const float newW  = isNew ? 36.0f : 0.0f;
            const float badgesTotalW = riskW + (isNew ? (newW + 5.0f) : 0.0f) + (item.requiresReboot ? 80.0f : 0.0f) + (draftDiff ? 56.0f : 0.0f);

            const float maxTitleW = (std::max)(110.0f, (textRight - textLeft) - badgesTotalW - 8.0f);
            const float measuredTitleW = (std::min)(
                maxTitleW,
                draw::MeasureTextWidth(scrollUi, item.viName, fmtBodyBold_ ? fmtBodyBold_ : scrollUi.fontBody, maxTitleW + 16.0f)
            );
            const D2D1_RECT_F nameRect = D2D1::RectF(textLeft, rr.top + 8.0f, textLeft + maxTitleW, rr.top + 27.0f);
            DrawTextNoSnap(scrollUi, item.viName, fmtBodyBold_, nameRect, isLocked ? Theme::TEXT_MUTED : Theme::TEXT_PRIMARY);

            float bx = textLeft + (measuredTitleW > 1.0f ? measuredTitleW : maxTitleW) + 8.0f;
            const float pillTop = rr.top + 9.0f;
            const float pillBot = rr.top + 26.0f;

            if (isNew && bx + newW <= textRight) {
                const D2D1_RECT_F np = D2D1::RectF(bx, pillTop, bx + newW, pillBot);
                draw::FillRoundRect(scrollUi, np, 6.0f, Theme::W54_NEW_BG);
                draw::DrawRoundRect(scrollUi, np, 6.0f, Theme::W54_NEW_BORDER, 1.0f);
                DrawTextNoSnap(scrollUi, L"Mới", fmtBadge_, np, Theme::W54_NEW_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER);
                bx = np.right + 5.0f;
            }

            if (!isLocked && bx + riskW <= textRight) {
                const D2D1_COLOR_F rBg = (item.risk == HyperCoreRisk::Risky)
                    ? Theme::W54_RISK_HIGH_BG
                    : ((item.risk == HyperCoreRisk::Warn) ? Theme::W54_RISK_WARN_BG : Theme::W54_RISK_SAFE_BG);
                const D2D1_COLOR_F rBd = (item.risk == HyperCoreRisk::Risky)
                    ? Theme::W54_RISK_HIGH_BORDER
                    : ((item.risk == HyperCoreRisk::Warn) ? Theme::W54_RISK_WARN_BORDER : Theme::W54_RISK_SAFE_BORDER);
                const D2D1_COLOR_F rFg = (item.risk == HyperCoreRisk::Risky)
                    ? Theme::W54_RISK_HIGH_TEXT
                    : ((item.risk == HyperCoreRisk::Warn) ? Theme::W54_RISK_WARN_TEXT : Theme::W54_RISK_SAFE_TEXT);
                const D2D1_RECT_F rp = D2D1::RectF(bx, pillTop, bx + riskW, pillBot);
                draw::FillRoundRect(scrollUi, rp, 6.0f, rBg);
                draw::DrawRoundRect(scrollUi, rp, 6.0f, rBd, 1.0f);
                DrawTextNoSnap(scrollUi, riskTxt, fmtBadge_, rp, rFg, DWRITE_TEXT_ALIGNMENT_CENTER);
                bx = rp.right + 5.0f;
            }

            if (!isLocked && item.requiresReboot && bx + 74.0f <= textRight) {
                const D2D1_RECT_F rbp = D2D1::RectF(bx, pillTop, bx + 74.0f, pillBot);
                draw::FillRoundRect(scrollUi, rbp, 6.0f, Theme::W54_SEG_TRACK_BG);
                DrawTextNoSnap(scrollUi, L"Khởi động lại", fmtBadge_, rbp, Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER);
                bx = rbp.right + 5.0f;
            }

            if (draftDiff && bx + 48.0f <= textRight) {
                DrawTextNoSnap(
                    scrollUi,
                    item.draftSelected ? L"• Sẽ bật" : L"• Sẽ tắt",
                    fmtBadge_,
                    D2D1::RectF(bx, pillTop, textRight, pillBot),
                    Theme::W54_SEG_ACTIVE_TEXT
                );
            }

            // Line 2: 1-line viEffect (generous ~480px width) OR Lock icon + 1-sentence lockReason
            const float line2Top = rr.top + 31.0f;
            const float line2Bot = rr.top + 50.0f;
            if (isLocked) {
                const float lcy = (line2Top + line2Bot) * 0.5f;
                icons::DrawLockMini(scrollUi, D2D1::RectF(textLeft, lcy - 5.5f, textLeft + 11.0f, lcy + 5.5f), Theme::W54_DISABLED_REASON);
                const std::wstring reason = item.lockReason.empty()
                    ? L"Không áp dụng cho máy này"
                    : item.lockReason;
                DrawTextNoSnap(
                    scrollUi, reason, fmtSmall_,
                    D2D1::RectF(textLeft + 16.0f, line2Top, textRight, line2Bot),
                    Theme::W54_DISABLED_REASON
                );
            } else {
                DrawTextNoSnap(
                    scrollUi, item.viEffect, fmtSmall_,
                    D2D1::RectF(textLeft, line2Top, textRight, line2Bot),
                    Theme::TEXT_SECONDARY
                );
            }

            // Optional Line 3: Wave 53 affects/expert chips or Risky note
            if (!isLocked) {
                float extraTop = rr.top + 54.0f;
                if (HasWave53ItemChips(item)) {
                    float cx = textLeft;
                    auto drawChip = [&](std::wstring_view lbl, float w,
                                        const D2D1_COLOR_F& bg, const D2D1_COLOR_F& bd, const D2D1_COLOR_F& fg) {
                        if (textRight - cx < 46.0f) return;
                        const float cw = (std::min)(w, textRight - cx);
                        const D2D1_RECT_F cr = D2D1::RectF(cx, extraTop, cx + cw, extraTop + 17.0f);
                        draw::FillRoundRect(scrollUi, cr, 5.0f, bg);
                        draw::DrawRoundRect(scrollUi, cr, 5.0f, bd, 1.0f);
                        DrawTextNoSnap(scrollUi, lbl, fmtBadge_, cr, fg, DWRITE_TEXT_ALIGNMENT_CENTER);
                        cx = cr.right + 5.0f;
                    };
                    if (HasAffect(item.affects, TweakAffects::Display)) {
                        drawChip(L"Có thể ảnh hưởng: Màn hình", 162.0f,
                                 Theme::W53_AFFECT_DISPLAY_BG, Theme::W53_AFFECT_DISPLAY_BORDER, Theme::W53_AFFECT_DISPLAY_TEXT);
                    }
                    if (HasAffect(item.affects, TweakAffects::Network)) {
                        drawChip(L"Có thể ảnh hưởng: Mạng", 144.0f,
                                 Theme::W53_AFFECT_NET_BG, Theme::W53_AFFECT_NET_BORDER, Theme::W53_AFFECT_NET_TEXT);
                    }
                    if (item.expertOnly) {
                        drawChip(L"Chuyên gia", 70.0f,
                                 Theme::W53_AFFECT_EXPERT_BG, Theme::W53_AFFECT_EXPERT_BORDER, Theme::W53_AFFECT_EXPERT_TEXT);
                    }
                    extraTop += 21.0f;
                }
                if (item.risk == HyperCoreRisk::Risky && !item.viRiskNote.empty()) {
                    DrawTextNoSnap(
                        scrollUi, item.viRiskNote, fmtBadge_,
                        D2D1::RectF(textLeft, extraTop, textRight, rr.bottom - 4.0f),
                        Theme::W54_RISK_HIGH_TEXT
                    );
                }
            }

            // Right control: uniform brand-blue toggle switch OR 0.9s hold button for Risky OR locked indicator
            D2D1_RECT_F ctrlR = rl.controlRect;
            ctrlR.left += slideX; ctrlR.right += slideX;
            if (isLocked) {
                const float lcy = (ctrlR.top + ctrlR.bottom) * 0.5f;
                draw::FillRoundRect(scrollUi, ctrlR, 11.0f, Theme::LOCK36_PILL_BG);
                draw::DrawRoundRect(scrollUi, ctrlR, 11.0f, Theme::BORDER_DEFAULT, 1.0f);
                icons::DrawLockMini(
                    scrollUi, D2D1::RectF((ctrlR.left + ctrlR.right) * 0.5f - 5.5f, lcy - 5.5f,
                                          (ctrlR.left + ctrlR.right) * 0.5f + 5.5f, lcy + 5.5f),
                    Theme::LOCK36_PILL_TEXT
                );
            } else if (rl.isRiskyHold) {
                const bool holdingThis = (holdKind_ == HoldTargetKind::RiskyItemRow && holdItemIndex_ == rl.itemIndex);
                DrawHoldRing(
                    scrollUi, ctrlR, L"Giữ 0.9s",
                    holdingThis ? holdProgress_ : 0.0f,
                    hover_.kind == HitKind::ItemHoldBtn && hover_.index == rl.itemIndex,
                    !busy_,
                    true
                );
            } else {
                DrawBrandToggleSwitch(
                    scrollUi, ctrlR, item.draftSelected,
                    hover_.kind == HitKind::ItemToggle && hover_.index == rl.itemIndex,
                    !busy_
                );
            }
        }

        // 28px bottom fade (W54_FADE_TOP -> W54_FADE_BOT, ZERO PushLayer!)
        if (m.maxScroll > 0.5f && planScroll_.SnappedY(ui.dpiScale) < m.maxScroll - 2.0f) {
            FillGradRect(scrollUi, brBottomFade_, m.listFadeRect);
        }
    }

    ui.rt->PopAxisAlignedClip();

    // Thin 5px scrollbar
    if (m.maxScroll > 0.5f) {
        const bool activeBar = draggingScrollbar_ || hover_.kind == HitKind::ScrollbarThumb;
        draw::FillRoundRect(
            ui, m.scrollThumbRect, kScrollbarW * 0.5f,
            activeBar ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB
        );
    }
}

void HyperCoreSubView::RenderResultsTab(const UiResources& ui, const LayoutMetrics& m, float slideX) const {
    const D2D1_RECT_F& card = m.resultsCardRect;
    draw::FillRoundRect(ui, card, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BG);
    draw::DrawRoundRect(ui, card, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BORDER, 1.0f);

    ui.rt->PushAxisAlignedClip(m.resultsViewportRect, D2D1_ANTIALIAS_MODE_ALIASED);
    {
        draw::ScopedScrollTextMode scrollMode(ui, resultsScroll_.IsAnimating());
        const UiResources scrollUi = scrollMode.MakeUi(ui);
        auto inResultsVp = [&](const D2D1_RECT_F& r) noexcept {
            return r.bottom >= m.resultsViewportRect.top - 4.0f &&
                   r.top <= m.resultsViewportRect.bottom + 4.0f;
        };

        // 1. Optional Apply Result Card
        if (hasApplyResult_ && inResultsVp(m.resultBannerRect)) {
            D2D1_RECT_F rc = m.resultBannerRect;
            rc.left += slideX; rc.right += slideX;
            const bool anyFail = (lastApplyResult_.failed > 0);
            draw::FillRoundRect(scrollUi, rc, 10.0f, anyFail ? Theme::W54_RISK_WARN_BG : Theme::W54_RISK_SAFE_BG);
            draw::DrawRoundRect(scrollUi, rc, 10.0f, anyFail ? Theme::W54_RISK_WARN_BORDER : Theme::W54_RISK_SAFE_BORDER, 1.0f);

            std::wstring head;
            if (lastApplyResult_.driftedTotal > 0) {
                head = L"Đã khôi phục " + std::to_wstring(lastApplyResult_.driftedRestored) + L"/" +
                       std::to_wstring(lastApplyResult_.driftedTotal) + L" mục bị Windows đổi";
            } else {
                head = std::to_wstring(lastApplyResult_.succeeded) + L" thành công  •  " +
                       std::to_wstring(lastApplyResult_.skipped) + L" bỏ qua  •  " +
                       std::to_wstring(lastApplyResult_.failed) + L" lỗi";
            }
            const float textR = lastApplyResult_.needsReboot ? (m.resultRestartBtnRect.left + slideX - 10.0f) : (rc.right - 12.0f);
            DrawTextNoSnap(
                scrollUi, head, fmtBodyBold_,
                D2D1::RectF(rc.left + 12.0f, rc.top + 8.0f, textR, rc.top + 28.0f),
                anyFail ? Theme::W54_RISK_WARN_TEXT : Theme::W54_RISK_SAFE_TEXT
            );
            const std::wstring sub = !lastApplyResult_.errorDetail.empty()
                ? lastApplyResult_.errorDetail
                : (lastApplyResult_.needsReboot
                       ? L"Một số thay đổi cần khởi động lại máy để có hiệu lực đầy đủ."
                       : L"Hoàn tất áp dụng an toàn — không cần khởi động lại.");
            DrawTextNoSnap(
                scrollUi, sub, fmtSmall_,
                D2D1::RectF(rc.left + 12.0f, rc.top + 29.0f, textR, rc.bottom - 6.0f),
                Theme::TEXT_SECONDARY
            );

            if (lastApplyResult_.needsReboot) {
                D2D1_RECT_F rb = m.resultRestartBtnRect;
                rb.left += slideX; rb.right += slideX;
                draw::DrawSecondaryButton(
                    scrollUi, rb, L"Khởi động lại ngay",
                    hover_.kind == HitKind::BtnRestartNow,
                    pressed_.kind == HitKind::BtnRestartNow, 7.0f
                );
            }
        }

        // 2. Action Toolbar: Đo lại ngay | (Đo FPS 30s) | Xuất báo cáo | Báo cáo hỗ trợ
        if (inResultsVp(m.btnRunBenchmarkRect)) {
            auto drawActionBtn = [&](D2D1_RECT_F br, const wchar_t* lbl, HitKind hk) {
                if (br.right <= br.left) return;
                br.left += slideX; br.right += slideX;
                draw::DrawSecondaryButton(scrollUi, br, lbl, hover_.kind == hk && !busy_, pressed_.kind == hk && !busy_, 8.0f);
            };
            drawActionBtn(m.btnRunBenchmarkRect, L"Đo lại ngay", HitKind::BtnRunBenchmark);
            if (presentMonAvailable_) {
                const std::wstring fpsLbl = afterFps_.available ? FormatDouble1(afterFps_.avgFps, L"FPS") : L"Đo FPS 30s";
                drawActionBtn(m.btnRunFpsRect, fpsLbl.c_str(), HitKind::BtnRunFps30s);
            }
            drawActionBtn(m.btnExportReportRect, L"Xuất báo cáo", HitKind::BtnExportReport);
            drawActionBtn(m.btnSupportReportRect, L"Báo cáo hỗ trợ", HitKind::BtnExportSupportReport);
        }

        // 3. Left: Real Before / After Comparison Table
        if (inResultsVp(m.telemetryTableRect)) {
            D2D1_RECT_F tr = m.telemetryTableRect;
            tr.left += slideX; tr.right += slideX;
            draw::FillRoundRect(scrollUi, tr, 10.0f, Theme::W54_REPORT_CARD_BG);
            draw::DrawRoundRect(scrollUi, tr, 10.0f, Theme::W54_REPORT_CARD_BORDER, 1.0f);

            const float tw = tr.right - tr.left;
            const float col0 = tr.left + 12.0f;
            const float col1 = tr.left + tw * 0.42f;
            const float col2 = tr.left + tw * 0.61f;
            const float col3 = tr.left + tw * 0.80f;
            const float colR = tr.right - 10.0f;

            const D2D1_RECT_F th = D2D1::RectF(tr.left, tr.top, tr.right, tr.top + 28.0f);
            DrawTextNoSnap(scrollUi, L"Thông số đo thật", fmtSmallBold_, D2D1::RectF(col0, th.top, col1, th.bottom), Theme::W54_GROUP_LABEL);
            DrawTextNoSnap(scrollUi, L"Trước", fmtSmallBold_, D2D1::RectF(col1, th.top, col2, th.bottom), Theme::W54_GROUP_LABEL, DWRITE_TEXT_ALIGNMENT_CENTER);
            DrawTextNoSnap(scrollUi, L"Sau", fmtSmallBold_, D2D1::RectF(col2, th.top, col3, th.bottom), Theme::W54_GROUP_LABEL, DWRITE_TEXT_ALIGNMENT_CENTER);
            DrawTextNoSnap(scrollUi, L"Chênh lệch", fmtSmallBold_, D2D1::RectF(col3, th.top, colR, th.bottom), Theme::W54_GROUP_LABEL, DWRITE_TEXT_ALIGNMENT_CENTER);
            draw::DrawLine(scrollUi, tr.left + 8.0f, th.bottom, tr.right - 8.0f, th.bottom, Theme::W54_GROUP_DIVIDER, 1.0f);

            struct CompRow {
                const wchar_t* label;
                std::wstring beforeVal;
                std::wstring afterVal;
                std::wstring deltaVal;
                D2D1_COLOR_F deltaCol;
            };

            auto fmtU32 = [](bool valid, uint32_t v, const wchar_t* suffix = L"") -> std::wstring {
                return valid ? (std::to_wstring(v) + suffix) : L"Chưa đo";
            };
            auto usedRamMB = [](const HyperCoreTelemetrySnapshot& s) -> uint64_t {
                if (!s.valid) return 0ULL;
                return (s.ramTotalMB > s.ramAvailMB) ? (s.ramTotalMB - s.ramAvailMB) : 0ULL;
            };
            auto fmtUsedRam = [&](const HyperCoreTelemetrySnapshot& s) -> std::wstring {
                if (!s.valid) return L"Chưa đo";
                const uint64_t used = usedRamMB(s);
                if (used > 0ULL) return std::to_wstring(used) + L" MB";
                return std::to_wstring(s.ramAvailMB) + L" MB";
            };
            auto fmtTimer = [](const HyperCoreTelemetrySnapshot& s) -> std::wstring {
                if (!s.valid || s.timerResMs < 0.0) return L"Chưa đo";
                return FormatDouble2(s.timerResMs, L"ms");
            };
            auto fmtCpu = [](const HyperCoreTelemetrySnapshot& s) -> std::wstring {
                if (!s.valid || s.cpuFreqMHz == 0u) return L"Chưa đo";
                return std::to_wstring(s.cpuFreqMHz) + L" MHz";
            };
            auto fmtJitter = [](const HyperCoreTelemetrySnapshot& s) -> std::wstring {
                if (!s.valid || s.schedJitterP50Us < 0.0) return L"Chưa đo";
                wchar_t b[48]{};
                ::swprintf_s(b, L"%.0f µs", s.schedJitterP50Us);
                return b;
            };
            auto fmtFps = [](const GameFpsMeasurementResult& f) -> std::wstring {
                if (!f.available || f.avgFps <= 0.1) return L"Chưa đo";
                wchar_t b[64]{};
                ::swprintf_s(b, L"%.0f / %.0f", f.avgFps, f.onePercentLowFps);
                return b;
            };

            auto deltaInt = [](bool ok, int64_t b, int64_t a, bool lowerBetter, const wchar_t* unit = L"") -> std::pair<std::wstring, D2D1_COLOR_F> {
                if (!ok) return {L"—", Theme::W54_DELTA_NEUTRAL};
                const int64_t d = a - b;
                if (d == 0) return {L"0", Theme::W54_DELTA_NEUTRAL};
                const bool good = lowerBetter ? (d < 0) : (d > 0);
                const std::wstring txt = (d > 0 ? L"+" : L"") + std::to_wstring(d) + unit;
                return {txt, good ? Theme::W54_DELTA_GOOD : Theme::W54_DELTA_WARN};
            };

            const bool bothValid = beforeTelemetry_.valid && afterTelemetry_.valid;
            const auto dProc = deltaInt(bothValid, beforeTelemetry_.winProcessCount, afterTelemetry_.winProcessCount, true);
            const auto dRam  = deltaInt(bothValid && usedRamMB(beforeTelemetry_) > 0ULL && usedRamMB(afterTelemetry_) > 0ULL,
                                        static_cast<int64_t>(usedRamMB(beforeTelemetry_)),
                                        static_cast<int64_t>(usedRamMB(afterTelemetry_)), true, L" MB");
            const auto dSvc  = deltaInt(bothValid, beforeTelemetry_.runningServicesCount, afterTelemetry_.runningServicesCount, true);
            const auto dCpu  = deltaInt(bothValid && beforeTelemetry_.cpuFreqMHz > 0u && afterTelemetry_.cpuFreqMHz > 0u,
                                        beforeTelemetry_.cpuFreqMHz, afterTelemetry_.cpuFreqMHz, false, L" MHz");

            std::wstring dTimerTxt = L"—";
            D2D1_COLOR_F dTimerCol = Theme::W54_DELTA_NEUTRAL;
            if (bothValid && beforeTelemetry_.timerResMs > 0.0 && afterTelemetry_.timerResMs > 0.0) {
                const double dt = afterTelemetry_.timerResMs - beforeTelemetry_.timerResMs;
                wchar_t b[48]{};
                ::swprintf_s(b, L"%+.2f ms", dt);
                dTimerTxt = b;
                dTimerCol = (dt <= 0.001) ? Theme::W54_DELTA_GOOD : Theme::W54_DELTA_NEUTRAL;
            }

            std::wstring dJitTxt = L"—";
            D2D1_COLOR_F dJitCol = Theme::W54_DELTA_NEUTRAL;
            if (bothValid && beforeTelemetry_.schedJitterP50Us >= 0.0 && afterTelemetry_.schedJitterP50Us >= 0.0) {
                const double dj = afterTelemetry_.schedJitterP50Us - beforeTelemetry_.schedJitterP50Us;
                wchar_t b[48]{};
                ::swprintf_s(b, L"%+.0f µs", dj);
                dJitTxt = b;
                dJitCol = (dj <= 0.0) ? Theme::W54_DELTA_GOOD : Theme::W54_DELTA_WARN;
            }

            std::wstring dFpsTxt = L"—";
            D2D1_COLOR_F dFpsCol = Theme::W54_DELTA_NEUTRAL;
            if (beforeFps_.available && afterFps_.available && beforeFps_.avgFps > 0.1 && afterFps_.avgFps > 0.1) {
                const double df = afterFps_.avgFps - beforeFps_.avgFps;
                wchar_t b[48]{};
                ::swprintf_s(b, L"%+.1f", df);
                dFpsTxt = b;
                dFpsCol = (df >= 0.0) ? Theme::W54_DELTA_GOOD : Theme::W54_DELTA_WARN;
            }

            const std::array<CompRow, 7> rows = {{
                {L"Tiến trình",         fmtU32(beforeTelemetry_.valid, beforeTelemetry_.winProcessCount),      fmtU32(afterTelemetry_.valid, afterTelemetry_.winProcessCount),      dProc.first, dProc.second},
                {L"RAM đang dùng",      fmtUsedRam(beforeTelemetry_),                                          fmtUsedRam(afterTelemetry_),                                          dRam.first,  dRam.second},
                {L"Dịch vụ đang chạy",  fmtU32(beforeTelemetry_.valid, beforeTelemetry_.runningServicesCount), fmtU32(afterTelemetry_.valid, afterTelemetry_.runningServicesCount), dSvc.first,  dSvc.second},
                {L"Độ phân giải Timer", fmtTimer(beforeTelemetry_),                                            fmtTimer(afterTelemetry_),                                            dTimerTxt,   dTimerCol},
                {L"Xung nhịp CPU",      fmtCpu(beforeTelemetry_),                                              fmtCpu(afterTelemetry_),                                              dCpu.first,  dCpu.second},
                {L"Độ trễ lập lịch",    fmtJitter(beforeTelemetry_),                                           fmtJitter(afterTelemetry_),                                           dJitTxt,     dJitCol},
                {L"FPS / 1% Low",       fmtFps(beforeFps_),                                                    fmtFps(afterFps_),                                                    dFpsTxt,     dFpsCol},
            }};

            float ry = th.bottom + 2.0f;
            constexpr float rowH = 29.0f;
            for (size_t i = 0; i < rows.size(); ++i) {
                if (i > 0u) {
                    draw::DrawLine(scrollUi, tr.left + 8.0f, ry, tr.right - 8.0f, ry, Theme::WithAlpha(Theme::W54_GROUP_DIVIDER, 0.7f), 1.0f);
                }
                DrawTextNoSnap(scrollUi, rows[i].label, fmtSmall_, D2D1::RectF(col0, ry, col1, ry + rowH), Theme::TEXT_PRIMARY);
                DrawTextNoSnap(scrollUi, rows[i].beforeVal, fmtSmall_, D2D1::RectF(col1, ry, col2, ry + rowH), Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER);
                DrawTextNoSnap(scrollUi, rows[i].afterVal, fmtSmallBold_, D2D1::RectF(col2, ry, col3, ry + rowH), Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_CENTER);
                DrawTextNoSnap(scrollUi, rows[i].deltaVal, fmtSmallBold_, D2D1::RectF(col3, ry, colR, ry + rowH), rows[i].deltaCol, DWRITE_TEXT_ALIGNMENT_CENTER);
                ry += rowH;
            }
        }

        // 4. Right: Interactive Process Field Comparison + Recovery Note
        if (inResultsVp(m.processFieldRect)) {
            D2D1_RECT_F pf = m.processFieldRect;
            pf.left += slideX; pf.right += slideX;
            RenderProcessField(scrollUi, pf);
        }
        if (inResultsVp(m.recoveryHintRect)) {
            D2D1_RECT_F hr = m.recoveryHintRect;
            hr.left += slideX; hr.right += slideX;
            draw::FillRoundRect(scrollUi, hr, 8.0f, Theme::HC52_CANVAS_BG);
            draw::DrawRoundRect(scrollUi, hr, 8.0f, Theme::HC52_CANVAS_BORDER, 1.0f);
            DrawTextNoSnap(
                scrollUi,
                L"Gói khôi phục ngoại tuyến luôn được lưu tự động trước khi áp dụng.",
                fmtBadge_,
                D2D1::RectF(hr.left + 10.0f, hr.top, hr.right - 10.0f, hr.bottom),
                Theme::TEXT_SECONDARY
            );
        }

        if (m.maxScroll > 0.5f && resultsScroll_.SnappedY(ui.dpiScale) < m.maxScroll - 2.0f) {
            FillGradRect(scrollUi, brBottomFade_, m.resultsFadeRect);
        }
    }

    ui.rt->PopAxisAlignedClip();

    if (m.maxScroll > 0.5f) {
        const bool activeBar = draggingScrollbar_ || hover_.kind == HitKind::ScrollbarThumb;
        draw::FillRoundRect(
            ui, m.scrollThumbRect, kScrollbarW * 0.5f,
            activeBar ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB
        );
    }
}

void HyperCoreSubView::RenderProcessField(const UiResources& ui, const D2D1_RECT_F& fieldRect) const {
    draw::FillRoundRect(ui, fieldRect, 10.0f, Theme::HC52_CANVAS_BG);
    draw::DrawRoundRect(ui, fieldRect, 10.0f, Theme::HC52_CANVAS_BORDER, 1.0f);

    const D2D1_RECT_F topHdr = D2D1::RectF(fieldRect.left + 10.0f, fieldRect.top + 5.0f, fieldRect.right - 10.0f, fieldRect.top + 23.0f);
    const std::wstring leftHdr = beforeTelemetry_.valid
        ? (L"Trước: " + std::to_wstring(beforeTelemetry_.winProcessCount) + L" tiến trình")
        : L"Cánh đồng tiến trình (Chưa đo)";
    const std::wstring rightHdr = afterTelemetry_.valid
        ? (L"Sau: " + std::to_wstring(afterTelemetry_.winProcessCount) + L" tiến trình")
        : L"Kéo vạch so sánh";

    DrawTextNoSnap(ui, leftHdr, fmtSmallBold_, topHdr, Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING);
    DrawTextNoSnap(ui, rightHdr, fmtSmallBold_, topHdr, Theme::W54_SEG_ACTIVE_TEXT, DWRITE_TEXT_ALIGNMENT_TRAILING);

    const D2D1_RECT_F gridR = D2D1::RectF(
        fieldRect.left + 10.0f,
        fieldRect.top + 26.0f,
        fieldRect.right - 10.0f,
        fieldRect.bottom - 8.0f
    );
    if (!beforeTelemetry_.valid && !afterTelemetry_.valid) {
        DrawTextNoSnap(
            ui,
            L"Bấm \"Đo lại ngay\" để ghi nhận biểu đồ tiến trình thực tế",
            fmtSmall_,
            gridR,
            Theme::W54_DISABLED_REASON,
            DWRITE_TEXT_ALIGNMENT_CENTER
        );
        return;
    }

    const float gw = (std::max)(20.0f, gridR.right - gridR.left);
    const float gh = (std::max)(20.0f, gridR.bottom - gridR.top);
    const float wipeX = gridR.left + gw * wipeRatio_;

    auto dotColorForCat = [](int cat) noexcept -> D2D1_COLOR_F {
        if (cat == 0) return Theme::HC52_DOT_CORE;
        if (cat == 1) return Theme::HC52_DOT_SERVICE;
        return Theme::HC52_DOT_REMOVED;
    };

    constexpr size_t maxDots = 200u;
    constexpr int kCols = 20;
    constexpr int kRows = 10;
    const float cellW = gw / static_cast<float>(kCols);
    const float cellH = gh / static_cast<float>(kRows);

    ui.rt->PushAxisAlignedClip(D2D1::RectF(gridR.left, gridR.top, wipeX, gridR.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    if (beforeTelemetry_.valid) {
        const size_t count = (std::min)(beforeTelemetry_.processDots.size(), maxDots);
        for (size_t i = 0; i < count; ++i) {
            const float dx = gridR.left + (static_cast<float>(i % kCols) + 0.5f) * cellW;
            const float dy = gridR.top + (static_cast<float>(i / kCols) + 0.5f) * cellH;
            draw::FillCircle(ui, dx, dy, 2.4f, dotColorForCat(beforeTelemetry_.processDots[i].category));
        }
    }
    ui.rt->PopAxisAlignedClip();

    ui.rt->PushAxisAlignedClip(D2D1::RectF(wipeX, gridR.top, gridR.right, gridR.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    if (beforeTelemetry_.valid && afterTelemetry_.valid) {
        const size_t count = (std::min)(beforeTelemetry_.processDots.size(), maxDots);
        for (size_t i = 0; i < count; ++i) {
            const float dx = gridR.left + (static_cast<float>(i % kCols) + 0.5f) * cellW;
            const float dy = gridR.top + (static_cast<float>(i / kCols) + 0.5f) * cellH;
            const bool stopped = (i < dotStoppedFlags_.size() && dotStoppedFlags_[i] != 0u);
            if (!stopped) {
                draw::FillCircle(ui, dx, dy, 2.4f, dotColorForCat(beforeTelemetry_.processDots[i].category));
            } else if (dotFadeActive_) {
                const float stagger = (static_cast<float>(i % 20u) / 20.0f) * 0.25f;
                const float alpha = 1.0f - EaseOutCubic((dotFadeElapsed_ - stagger) / (kDotFadeDurSec - 0.25f));
                if (alpha > 0.02f) {
                    draw::FillCircle(ui, dx, dy, 2.4f * (0.4f + 0.6f * alpha), Theme::WithAlpha(Theme::HC52_DOT_REMOVED, alpha));
                }
            }
        }
    } else if (afterTelemetry_.valid) {
        const size_t count = (std::min)(afterTelemetry_.processDots.size(), maxDots);
        for (size_t i = 0; i < count; ++i) {
            const float dx = gridR.left + (static_cast<float>(i % kCols) + 0.5f) * cellW;
            const float dy = gridR.top + (static_cast<float>(i / kCols) + 0.5f) * cellH;
            draw::FillCircle(ui, dx, dy, 2.4f, dotColorForCat(afterTelemetry_.processDots[i].category));
        }
    }
    ui.rt->PopAxisAlignedClip();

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

    const bool canApply = (!busy_ && !applying_ && draftSummary_.changeCount > 0);
    const std::wstring summaryTxt = canApply ? draftSummary_.summaryLine : GetApplyDisabledReason();
    DrawTextNoSnap(
        ui,
        summaryTxt,
        canApply ? fmtBodyBold_ : fmtBody_,
        m.bottomSummaryRect,
        canApply ? Theme::TEXT_PRIMARY : Theme::W54_DISABLED_REASON
    );

    if (applying_) {
        draw::FillRoundRect(ui, m.btnApplyRect, Theme::RADIUS_PRIMARY_BTN, Theme::HC52_CHIP_ACTIVE_BG);
        draw::DrawRoundRect(ui, m.btnApplyRect, Theme::RADIUS_PRIMARY_BTN, Theme::W54_SEG_ACTIVE_BORDER, 1.0f);
        const std::wstring stepTxt = L"Đang áp " + std::to_wstring(applyProgress_.stepIndex) + L"/" +
                                     std::to_wstring((std::max)(1, applyProgress_.totalSteps)) + L"...";
        DrawTextNoSnap(ui, stepTxt, fmtBodyBold_, m.btnApplyRect, Theme::W54_SEG_ACTIVE_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER);

        draw::DrawSecondaryButton(
            ui, m.btnCancelRect, L"Hủy",
            hover_.kind == HitKind::BtnCancelApply,
            pressed_.kind == HitKind::BtnCancelApply,
            Theme::RADIUS_PRIMARY_BTN
        );
    } else {
        // Checkbox: [✓] Tạo điểm khôi phục trước
        const D2D1_RECT_F& vr = m.vssCheckboxRect;
        const float vcy = (vr.top + vr.bottom) * 0.5f;
        const D2D1_RECT_F box = D2D1::RectF(vr.left + 2.0f, vcy - 7.5f, vr.left + 17.0f, vcy + 7.5f);
        draw::FillRoundRect(ui, box, 4.0f, autoCreateVss_ ? Theme::HC52_STROKE_APPLIED : Theme::W54_MENU_BG);
        draw::DrawRoundRect(ui, box, 4.0f, autoCreateVss_ ? Theme::HC52_STROKE_APPLIED : Theme::HC52_STROKE_IDLE, 1.2f);
        if (autoCreateVss_) {
            draw::DrawLine(ui, box.left + 3.2f, vcy + 0.3f, box.left + 6.2f, vcy + 3.3f, Theme::TEXT_ON_ACCENT, 1.7f);
            draw::DrawLine(ui, box.left + 6.2f, vcy + 3.3f, box.right - 3.0f, vcy - 3.0f, Theme::TEXT_ON_ACCENT, 1.7f);
        }
        DrawTextNoSnap(
            ui, L"Tạo điểm khôi phục trước", fmtSmall_,
            D2D1::RectF(box.right + 7.0f, vr.top, vr.right, vr.bottom),
            Theme::TEXT_PRIMARY
        );

        // Primary Áp dụng button
        if (canApply) {
            const bool hov = (hover_.kind == HitKind::BtnApplyPlan);
            FillGradRoundRect(ui, hov ? brApplyPrimaryHover_ : brApplyPrimary_, m.btnApplyRect, Theme::RADIUS_PRIMARY_BTN, Theme::ACCENT_PRIMARY);
            const std::wstring lbl = L"Áp dụng (" + std::to_wstring(draftSummary_.changeCount) + L")";
            DrawTextNoSnap(ui, lbl, fmtBodyBold_, m.btnApplyRect, Theme::TEXT_ON_ACCENT, DWRITE_TEXT_ALIGNMENT_CENTER);
        } else {
            draw::FillRoundRect(ui, m.btnApplyRect, Theme::RADIUS_PRIMARY_BTN, Theme::HC52_DRAWER_ROW_LOCKED);
            draw::DrawRoundRect(ui, m.btnApplyRect, Theme::RADIUS_PRIMARY_BTN, Theme::HC52_CANVAS_BORDER, 1.0f);
            DrawTextNoSnap(ui, L"Áp dụng", fmtBodyBold_, m.btnApplyRect, Theme::W54_DISABLED_REASON, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
}

void HyperCoreSubView::RenderPopups(const UiResources& ui, const LayoutMetrics& m) const {
    if (openPopup_ == PopupKind::PurposeDropdown) {
        const D2D1_RECT_F& mr = m.purposeMenuRect;
        draw::FillRoundRect(ui, D2D1::RectF(mr.left + 1.0f, mr.top + 3.0f, mr.right + 1.0f, mr.bottom + 4.0f),
                            10.0f, Theme::WithAlpha(Theme::TEXT_PRIMARY, 0.08f));
        draw::FillRoundRect(ui, mr, 10.0f, Theme::W54_MENU_BG);
        draw::DrawRoundRect(ui, mr, 10.0f, Theme::W54_MENU_BORDER, 1.0f);

        for (int i = 0; i < kPurposeOptionCount; ++i) {
            const D2D1_RECT_F& ir = m.purposeMenuItemRects[static_cast<size_t>(i)];
            const bool isSel = (activePreset_ == kPurposePresets[static_cast<size_t>(i)]);
            const bool isHov = (hover_.kind == HitKind::PurposeMenuItem && hover_.index == i);
            if (isHov || isSel) {
                draw::FillRoundRect(ui, ir, 7.0f, isSel ? Theme::HC52_CHIP_ACTIVE_BG : Theme::W54_MENU_HOVER);
            }
            const std::wstring lbl = std::wstring(kPurposeLabels[static_cast<size_t>(i)]) +
                                     (kPurposePresets[static_cast<size_t>(i)] == recommendedPreset_ ? L" ★" : L"");
            DrawTextNoSnap(
                ui, lbl, isSel ? fmtSmallBold_ : fmtSmall_,
                D2D1::RectF(ir.left + 10.0f, ir.top, ir.right - 22.0f, ir.bottom),
                isSel ? Theme::W54_SEG_ACTIVE_TEXT : Theme::TEXT_PRIMARY
            );
            if (isSel) {
                const float cy = (ir.top + ir.bottom) * 0.5f;
                draw::DrawLine(ui, ir.right - 16.0f, cy, ir.right - 13.0f, cy + 3.0f, Theme::W54_SEG_ACTIVE_TEXT, 1.6f);
                draw::DrawLine(ui, ir.right - 13.0f, cy + 3.0f, ir.right - 8.0f, cy - 3.0f, Theme::W54_SEG_ACTIVE_TEXT, 1.6f);
            }
        }
    } else if (openPopup_ == PopupKind::OverflowMenu) {
        const D2D1_RECT_F& mr = m.overflowMenuRect;
        draw::FillRoundRect(ui, D2D1::RectF(mr.left + 1.0f, mr.top + 3.0f, mr.right + 1.0f, mr.bottom + 4.0f),
                            10.0f, Theme::WithAlpha(Theme::TEXT_PRIMARY, 0.08f));
        draw::FillRoundRect(ui, mr, 10.0f, Theme::W54_MENU_BG);
        draw::DrawRoundRect(ui, mr, 10.0f, Theme::W54_MENU_BORDER, 1.0f);

        const bool peelEnabled = (!busy_ && !applying_ && layerStack_.hyperCoreActive);
        const bool allEnabled  = (!busy_ && !applying_ && (layerStack_.hyperCoreActive || layerStack_.hasOriginalBackup));

        const std::array<bool, kOverflowItemCount> enabled = { !busy_ && !applying_, peelEnabled, allEnabled };
        const std::array<const wchar_t*, kOverflowItemCount> labels = {
            L"Khám lại máy",
            (overflowConfirmArmedIdx_ == 1) ? L"Nhấn lại để xác nhận Bóc" : L"Bóc HyperCore",
            (overflowConfirmArmedIdx_ == 2) ? L"Nhấn lại để Về gốc 100%" : L"Về gốc 100%",
        };

        for (int i = 0; i < kOverflowItemCount; ++i) {
            const D2D1_RECT_F& ir = m.overflowMenuItemRects[static_cast<size_t>(i)];
            const bool isArmed = (overflowConfirmArmedIdx_ == i);
            const bool isHov = (enabled[static_cast<size_t>(i)] && hover_.kind == HitKind::OverflowMenuItem && hover_.index == i);

            if (isArmed) {
                draw::FillRoundRect(ui, ir, 7.0f, (i == 2) ? Theme::W54_RISK_HIGH_BG : Theme::W54_RISK_WARN_BG);
            } else if (isHov) {
                draw::FillRoundRect(ui, ir, 7.0f, Theme::W54_MENU_HOVER);
            }

            D2D1_COLOR_F fg = Theme::TEXT_PRIMARY;
            if (!enabled[static_cast<size_t>(i)]) {
                fg = Theme::W54_DISABLED_REASON;
            } else if (isArmed || i == 2) {
                fg = (i == 2) ? Theme::W54_RISK_HIGH_TEXT : Theme::W54_RISK_WARN_TEXT;
            }
            DrawTextNoSnap(
                ui, labels[static_cast<size_t>(i)],
                isArmed ? fmtSmallBold_ : fmtSmall_,
                D2D1::RectF(ir.left + 10.0f, ir.top, ir.right - 10.0f, ir.bottom),
                fg
            );
        }
    }
}

void HyperCoreSubView::RenderHoverTooltip(const UiResources& ui,
                                          const D2D1_RECT_F& bounds,
                                          const LayoutMetrics& m) const {
    if (hover_.kind != HitKind::ItemRow || hover_.index < 0 ||
        static_cast<size_t>(hover_.index) >= items_.size()) {
        return;
    }
    const auto& item = items_[static_cast<size_t>(hover_.index)];
    const std::wstring text = (!item.applicable || item.locked)
        ? (item.lockReason.empty() ? L"Không áp dụng cho máy này." : item.lockReason)
        : (item.viRiskNote.empty() ? item.viEffect : (item.viEffect + L"  •  " + item.viRiskNote));
    if (text.size() < 56u) {
        return; // Short effects already fit fully on 1 line with zero truncation
    }

    // Locate hovered row rect for crisp anchor
    D2D1_RECT_F anchor{};
    bool found = false;
    for (const auto& rl : m.itemRows) {
        if (rl.itemIndex == hover_.index) {
            anchor = rl.rect;
            found = true;
            break;
        }
    }
    if (!found) {
        return;
    }

    const float tipW = (std::min)(420.0f, (std::max)(260.0f, (anchor.right - anchor.left) - 40.0f));
    const float tipH = 48.0f;
    float tipL = (std::clamp)(anchor.left + 12.0f, bounds.left + 8.0f, bounds.right - tipW - 8.0f);
    float tipT = anchor.top - tipH - 6.0f;
    if (tipT < bounds.top + 8.0f) {
        tipT = anchor.bottom + 6.0f;
    }
    const D2D1_RECT_F tipR = D2D1::RectF(tipL, tipT, tipL + tipW, tipT + tipH);

    draw::FillRoundRect(ui, D2D1::RectF(tipR.left + 1.0f, tipR.top + 2.0f, tipR.right + 1.0f, tipR.bottom + 3.0f),
                        8.0f, Theme::WithAlpha(Theme::TEXT_PRIMARY, 0.08f));
    draw::FillRoundRect(ui, tipR, 8.0f, Theme::W54_MENU_BG);
    draw::DrawRoundRect(ui, tipR, 8.0f, Theme::W54_MENU_BORDER, 1.0f);
    DrawTextNoSnap(
        ui, text, fmtSmall_,
        D2D1::RectF(tipR.left + 10.0f, tipR.top + 6.0f, tipR.right - 10.0f, tipR.bottom - 6.0f),
        Theme::TEXT_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        true
    );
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
    const D2D1_COLOR_F accent = isDanger ? Theme::W54_RISK_HIGH_TEXT : Theme::W54_SEG_ACTIVE_TEXT;
    const D2D1_COLOR_F bg = !enabled
        ? Theme::HC52_DRAWER_ROW_LOCKED
        : (hovered ? (isDanger ? Theme::W54_RISK_HIGH_BG : Theme::HC52_CHIP_ACTIVE_BG) : Theme::W54_MENU_BG);
    const D2D1_COLOR_F bd = !enabled
        ? Theme::HC52_CANVAS_BORDER
        : (hovered ? accent : (isDanger ? Theme::W54_RISK_HIGH_BORDER : Theme::W54_MENU_BORDER));

    draw::FillRoundRect(ui, rect, 8.0f, bg);
    draw::DrawRoundRect(ui, rect, 8.0f, bd, 1.1f);

    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float ringCx = rect.left + 12.5f;
    constexpr float ringR = 6.0f;

    draw::DrawCircle(ui, ringCx, cy, ringR, enabled ? Theme::HC52_HOLD_TRACK : Theme::HC52_CANVAS_BORDER, 2.0f);
    if (progress01 > 0.005f) {
        DrawArcSegment(ui, ringCx, cy, ringR, -90.0f, 360.0f * (std::clamp)(progress01, 0.0f, 1.0f), accent, 2.2f, solidRoundStroke_);
    } else if (enabled) {
        draw::FillCircle(ui, ringCx, cy, 2.0f, accent);
    }

    DrawTextNoSnap(
        ui, label, fmtBadge_,
        D2D1::RectF(rect.left + 21.0f, rect.top, rect.right - 4.0f, rect.bottom),
        enabled ? (isDanger ? Theme::W54_RISK_HIGH_TEXT : Theme::TEXT_PRIMARY) : Theme::W54_DISABLED_REASON,
        DWRITE_TEXT_ALIGNMENT_CENTER
    );
}

void HyperCoreSubView::DrawBrandToggleSwitch(const UiResources& ui,
                                             const D2D1_RECT_F& rect,
                                             bool isOn,
                                             bool hovered,
                                             bool enabled) const noexcept {
    const float h = rect.bottom - rect.top;
    const float rad = h * 0.5f;
    if (isOn) {
        FillGradRoundRect(ui, brToggleOn_, rect, rad, Theme::TOGGLE_ON_TOP);
    } else {
        draw::FillRoundRect(ui, rect, rad, Theme::TOGGLE_OFF_BG);
        draw::DrawRoundRect(ui, rect, rad, (hovered && enabled) ? Theme::BORDER_ACTIVE : Theme::TOGGLE_OFF_BORDER, 1.0f);
    }
    const float thumbR = (std::max)(2.0f, (h - 6.0f) * 0.5f);
    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float cx = isOn ? (rect.right - rad) : (rect.left + rad);
    draw::FillCircle(ui, cx, cy, thumbR, enabled ? Theme::TEXT_ON_ACCENT : Theme::WithAlpha(Theme::TEXT_ON_ACCENT, 0.85f));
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

    const D2D1_RECT_F drawRect = ui.isScrolling ? rect : draw::SnapRect(ui, rect);
    const D2D1_DRAW_TEXT_OPTIONS opts =
        D2D1_DRAW_TEXT_OPTIONS_NO_SNAP | D2D1_DRAW_TEXT_OPTIONS_CLIP;

    ui.brush->SetColor(eff);
    ui.rt->DrawText(
        text.data(),
        static_cast<UINT32>(text.size()),
        useFmt,
        drawRect,
        ui.brush,
        opts,
        DWRITE_MEASURING_MODE_NATURAL
    );

    useFmt->SetTextAlignment(prevH);
    useFmt->SetParagraphAlignment(prevV);
    useFmt->SetWordWrapping(prevWrap);
}

bool HyperCoreSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;
    const LayoutMetrics m = ComputeLayout(bounds);

    if (draggingWipe_) {
        const float gw = (std::max)(20.0f, (m.processFieldRect.right - 10.0f) - (m.processFieldRect.left + 10.0f));
        wipeRatio_ = (std::clamp)((x - (m.processFieldRect.left + 10.0f)) / gw, 0.08f, 0.92f);
        return true;
    }

    if (draggingScrollbar_ && m.maxScroll > 0.5f) {
        const float trH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float thH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float travel = (std::max)(1.0f, trH - thH);
        const float topY = (std::clamp)(y - dragGrabOffsetY_, m.scrollTrackRect.top, m.scrollTrackRect.top + travel);
        const float desired = ((topY - m.scrollTrackRect.top) / travel) * m.maxScroll;
        ActiveScroll().SetMaxScroll(m.maxScroll);
        ActiveScroll().SetDragTarget(desired);
        return true;
    }

    const HitTarget prev = hover_;
    hover_ = (openPopup_ != PopupKind::None || draw::PointInRect(x, y, bounds)) ? HitTest(x, y, m) : HitTarget{};

    if (holdActive_ && !holdFromKeyboard_) {
        const bool stillOver = (hover_.kind == HitKind::ItemHoldBtn && hover_.index == holdItemIndex_);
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

    if (openPopup_ != PopupKind::None) {
        if (h.kind == HitKind::PopupBackdrop) {
            openPopup_ = PopupKind::None;
            overflowConfirmArmedIdx_ = -1;
            pressed_ = {};
            return true;
        }
        return true;
    }

    if (h.kind == HitKind::WipeDivider) {
        draggingWipe_ = true;
        const float gw = (std::max)(20.0f, (m.processFieldRect.right - 10.0f) - (m.processFieldRect.left + 10.0f));
        wipeRatio_ = (std::clamp)((x - (m.processFieldRect.left + 10.0f)) / gw, 0.08f, 0.92f);
        return true;
    }

    if (h.kind == HitKind::ScrollbarThumb) {
        draggingScrollbar_ = true;
        dragGrabOffsetY_ = y - m.scrollThumbRect.top;
        return true;
    }

    if (h.kind == HitKind::ScrollbarTrack && m.maxScroll > 0.5f) {
        const float trH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float thH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float travel = (std::max)(1.0f, trH - thH);
        const float topY = (std::clamp)(y - thH * 0.5f, m.scrollTrackRect.top, m.scrollTrackRect.top + travel);
        ActiveScroll().SetMaxScroll(m.maxScroll);
        ActiveScroll().SetDragTarget(((topY - m.scrollTrackRect.top) / travel) * m.maxScroll);
        draggingScrollbar_ = true;
        dragGrabOffsetY_ = thH * 0.5f;
        return true;
    }

    if (h.kind == HitKind::ItemHoldBtn && h.index >= 0 && static_cast<size_t>(h.index) < items_.size()) {
        const auto& item = items_[static_cast<size_t>(h.index)];
        if (item.draftSelected) {
            ToggleItemInDraft(h.index);
            return true;
        }
        StartHold(h.index, false);
        return true;
    }

    return h.kind != HitKind::None;
}

bool HyperCoreSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    const LayoutMetrics m = ComputeLayout(bounds);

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
    case HitKind::TierSegment:
        if (!busy_ && wasPressed.index >= 0 && wasPressed.index < 4) {
            ApplyTierLevel(TierIndexToLevel(wasPressed.index), true);
        }
        break;
    case HitKind::PurposeDropdownBtn:
        overflowConfirmArmedIdx_ = -1;
        openPopup_ = (openPopup_ == PopupKind::PurposeDropdown) ? PopupKind::None : PopupKind::PurposeDropdown;
        break;
    case HitKind::PurposeMenuItem:
        if (wasPressed.index >= 0 && wasPressed.index < kPurposeOptionCount) {
            openPopup_ = PopupKind::None;
            ApplyPurposePreset(kPurposePresets[static_cast<size_t>(wasPressed.index)]);
        }
        break;
    case HitKind::UseRecBtn:
        if (!busy_) {
            if (recommendedPreset_ != HyperCorePreset::None) {
                ApplyPurposePreset(recommendedPreset_);
            } else {
                ApplyTierLevel(HyperCoreLevel::Medium, true);
            }
        }
        break;
    case HitKind::OverflowBtn:
        overflowConfirmArmedIdx_ = -1;
        openPopup_ = (openPopup_ == PopupKind::OverflowMenu) ? PopupKind::None : PopupKind::OverflowMenu;
        break;
    case HitKind::OverflowMenuItem:
        if (wasPressed.index == 0) {
            openPopup_ = PopupKind::None;
            overflowConfirmArmedIdx_ = -1;
            if (!busy_ && !applying_) {
                StartOnboardingScanAnimation();
                if (callbacks_.onRescanMachine) {
                    callbacks_.onRescanMachine();
                }
            }
        } else if (wasPressed.index == 1 && !busy_ && !applying_ && layerStack_.hyperCoreActive) {
            if (overflowConfirmArmedIdx_ == 1) {
                openPopup_ = PopupKind::None;
                overflowConfirmArmedIdx_ = -1;
                if (callbacks_.onPeelHyperCore) {
                    callbacks_.onPeelHyperCore();
                } else if (callbacks_.onRollbackAll) {
                    callbacks_.onRollbackAll();
                }
            } else {
                overflowConfirmArmedIdx_ = 1;
            }
        } else if (wasPressed.index == 2 && !busy_ && !applying_ &&
                   (layerStack_.hyperCoreActive || layerStack_.hasOriginalBackup)) {
            if (overflowConfirmArmedIdx_ == 2) {
                openPopup_ = PopupKind::None;
                overflowConfirmArmedIdx_ = -1;
                if (callbacks_.onRestoreAllOriginal) {
                    callbacks_.onRestoreAllOriginal();
                } else if (callbacks_.onRollbackAll) {
                    callbacks_.onRollbackAll();
                }
            } else {
                overflowConfirmArmedIdx_ = 2;
            }
        }
        break;
    case HitKind::AlertPrimaryBtn: {
        const AlertKind kind = ActiveAlertKind();
        if (kind == AlertKind::VssFailed) {
            vssFailedPromptOpen_ = false;
            if (callbacks_.onContinueApplyWithoutVss) {
                callbacks_.onContinueApplyWithoutVss(items_);
            }
        } else if (kind == AlertKind::CrashGuard) {
            if (callbacks_.onRestoreLastLayerFromCrash) {
                callbacks_.onRestoreLastLayerFromCrash();
            } else if (callbacks_.onPeelHyperCore) {
                callbacks_.onPeelHyperCore();
            }
        } else if (kind == AlertKind::HealthGate) {
            if (callbacks_.onPeelHyperCore) {
                callbacks_.onPeelHyperCore();
            }
        } else if (kind == AlertKind::LegacyRisky) {
            if (callbacks_.onReviewLegacyRisky) {
                callbacks_.onReviewLegacyRisky();
            }
        }
        break;
    }
    case HitKind::AlertSecondaryBtn:
        if (vssFailedPromptOpen_) {
            vssFailedPromptOpen_ = false;
            vssFailedReason_.clear();
        }
        break;
    case HitKind::DriftExpandBtn:
        driftExpanded_ = !driftExpanded_;
        break;
    case HitKind::DriftReapplyBtn:
        if (!busy_ && callbacks_.onReapplyDrifted) {
            callbacks_.onReapplyDrifted();
        }
        break;
    case HitKind::DriftDismissBtn:
        driftDismissedForSession_ = true;
        driftExpanded_ = false;
        break;
    case HitKind::BodyTabBtn:
        SetActiveBodyTab(wasPressed.index);
        break;
    case HitKind::MapNode:
        if (wasPressed.index >= 0 && wasPressed.index < static_cast<int>(kHyperCoreZoneCount)) {
            focusedZoneIdx_ = wasPressed.index;
            SelectZone(static_cast<HyperCoreZoneId>(wasPressed.index), true);
        }
        break;
    case HitKind::ItemToggle:
    case HitKind::ItemRow:
        if (!busy_ && wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < items_.size()) {
            const auto& item = items_[static_cast<size_t>(wasPressed.index)];
            MarkPlanItemSeenIfNew(item);
            if (item.locked || !item.applicable) {
                if (callbacks_.onLockedNotice && !item.lockReason.empty()) {
                    callbacks_.onLockedNotice(item.lockReason);
                }
            } else if (item.risk != HyperCoreRisk::Risky || item.draftSelected) {
                ToggleItemInDraft(wasPressed.index);
            }
        }
        break;
    case HitKind::BiosRebootBtn:
        if (callbacks_.onRebootToBios) {
            callbacks_.onRebootToBios();
        }
        break;
    case HitKind::SecOptInBatchBtn:
        if (!busy_) {
            secRestoreArmed_ = false;
            if (!secBatchArmed_) {
                secBatchArmed_ = true;
            } else {
                secBatchArmed_ = false;
                // Lock non-Security zones to their liveState so unrelated draft edits are never applied.
                std::vector<HyperCorePlanItem> scoped = items_;
                for (auto& it : scoped) {
                    if (it.zone == HyperCoreZoneId::Security) {
                        if (it.applicable && !it.locked) {
                            it.draftSelected = true;
                        }
                    } else {
                        it.draftSelected = (it.liveState == HyperCoreItemLiveState::Applied);
                    }
                }
                if (callbacks_.onApplyPlan) {
                    callbacks_.onApplyPlan(scoped, autoCreateVss_);
                }
            }
        }
        break;
    case HitKind::SecRestoreAllBtn:
        if (!busy_) {
            secBatchArmed_ = false;
            if (!secRestoreArmed_) {
                secRestoreArmed_ = true;
            } else {
                secRestoreArmed_ = false;
                std::vector<HyperCorePlanItem> scoped = items_;
                for (auto& it : scoped) {
                    if (it.zone == HyperCoreZoneId::Security) {
                        it.draftSelected = false;
                    } else {
                        it.draftSelected = (it.liveState == HyperCoreItemLiveState::Applied);
                    }
                }
                if (callbacks_.onApplyPlan) {
                    callbacks_.onApplyPlan(scoped, false);
                }
            }
        }
        break;
    case HitKind::SecOpenWinSecBtn:
        if (!compat::GetWindowsVersionQuick().isWin10Plus()) {
            if (callbacks_.onInfoNotice) {
                callbacks_.onInfoNotice(L"Trên Windows 7/8, hãy mở Control Panel → Windows Defender để tự chỉnh bảo vệ.");
            }
        } else {
            HINSTANCE rc = ::ShellExecuteW(nullptr, L"open", L"windowsdefender://threatsettings", nullptr, nullptr, SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(rc) <= 32) {
                rc = ::ShellExecuteW(nullptr, L"open", L"windowsdefender://", nullptr, nullptr, SW_SHOWNORMAL);
            }
            if (reinterpret_cast<INT_PTR>(rc) <= 32 && callbacks_.onInfoNotice) {
                callbacks_.onInfoNotice(L"Không thể mở Windows Security tự động — hãy mở từ Start Menu.");
            }
        }
        break;
    case HitKind::BtnRunBenchmark:
        if (!busy_ && callbacks_.onRunBenchmark) {
            callbacks_.onRunBenchmark();
        }
        break;
    case HitKind::BtnRunFps30s:
        if (!busy_ && presentMonAvailable_ && callbacks_.onRunFpsBenchmark) {
            callbacks_.onRunFpsBenchmark();
        }
        break;
    case HitKind::BtnExportReport:
        if (callbacks_.onExportReport) {
            callbacks_.onExportReport();
        }
        break;
    case HitKind::BtnExportSupportReport:
        if (callbacks_.onExportSupportReport) {
            callbacks_.onExportSupportReport();
        }
        break;
    case HitKind::BtnRestartNow:
        if (callbacks_.onRestartNow) {
            callbacks_.onRestartNow();
        }
        break;
    case HitKind::VssCheckbox:
        autoCreateVss_ = !autoCreateVss_;
        break;
    case HitKind::BtnApplyPlan:
        if (!busy_ && draftSummary_.changeCount > 0 && callbacks_.onApplyPlan) {
            secBatchArmed_ = false;
            secRestoreArmed_ = false;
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
    if (openPopup_ != PopupKind::None) {
        openPopup_ = PopupKind::None;
        overflowConfirmArmedIdx_ = -1;
        return true;
    }
    const LayoutMetrics m = ComputeLayout(bounds);
    auto& sc = ActiveScroll();
    sc.SetMaxScroll(m.maxScroll);
    if (m.maxScroll <= 0.5f) {
        if (sc.CurrentY() > 0.0f || sc.IsAnimating()) {
            sc.ResetToTop();
            return true;
        }
        return false;
    }
    // Never block right-column / drawer / plan / results scroll when hovering over switches, hold buttons, or rows.
    const float prevTarget = sc.TargetY();
    const float prevCur = sc.CurrentY();
    sc.OnWheelDelta(delta);
    return sc.IsAnimating() ||
           (std::fabs(sc.TargetY() - prevTarget) >= 0.05f) ||
           (std::fabs(sc.CurrentY() - prevCur) >= 0.05f);
}

bool HyperCoreSubView::OnKeyDown(WPARAM vk) {
    if (vk == VK_ESCAPE) {
        if (openPopup_ != PopupKind::None) {
            openPopup_ = PopupKind::None;
            overflowConfirmArmedIdx_ = -1;
            return true;
        }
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
        if (bodyTab_ == BodyTab::Results) {
            SetActiveBodyTab(0);
            return true;
        }
        return false;
    }

    if (busy_ || openPopup_ != PopupKind::None) {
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
        SelectZone(static_cast<HyperCoreZoneId>(focusedZoneIdx_), true);
        return true;
    }

    if (vk == VK_LEFT || vk == VK_RIGHT) {
        if (focusedZoneIdx_ >= 0 && bodyTab_ == BodyTab::Plan) {
            const int delta = (vk == VK_RIGHT) ? 1 : -1;
            focusedZoneIdx_ = (focusedZoneIdx_ + delta + static_cast<int>(kHyperCoreZoneCount)) %
                              static_cast<int>(kHyperCoreZoneCount);
            SelectZone(static_cast<HyperCoreZoneId>(focusedZoneIdx_), true);
            return true;
        }
        const int cur = (currentLevel_ == HyperCoreLevel::Custom)
            ? static_cast<int>(std::lround(segVisualPos_))
            : LevelToTierIndex(currentLevel_);
        const int next = (std::clamp)(cur + ((vk == VK_RIGHT) ? 1 : -1), 0, 3);
        ApplyTierLevel(TierIndexToLevel(next), true);
        return true;
    }

    if (vk == VK_DOWN || vk == VK_UP) {
        if (bodyTab_ == BodyTab::Plan && !selectedZoneItemIndices_.empty()) {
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
                        StartHold(itemIdx, true);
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
    openPopup_ = PopupKind::None;
    overflowConfirmArmedIdx_ = -1;
    hover_ = {};
    pressed_ = {};
    draggingWipe_ = false;
    draggingScrollbar_ = false;
    onboardingAnimActive_ = false;
    onboardingElapsed_ = kOnboardingDurSec;
    onboardingStartTickMs_ = 0ULL;
    CancelHold();
    holdProgress_ = 0.0f;
    holdKind_ = HoldTargetKind::None;
    holdItemIndex_ = -1;
    planScroll_.JumpTo(planScroll_.CurrentY());
    resultsScroll_.JumpTo(resultsScroll_.CurrentY());
}

void HyperCoreSubView::OnDiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

bool HyperCoreSubView::HasOpenDropdown() const noexcept {
    return openPopup_ != PopupKind::None;
}

bool HyperCoreSubView::CloseOpenDropdown() noexcept {
    if (openPopup_ == PopupKind::None) {
        return false;
    }
    openPopup_ = PopupKind::None;
    overflowConfirmArmedIdx_ = -1;
    return true;
}

bool HyperCoreSubView::WantsHandCursor() const noexcept {
    switch (hover_.kind) {
    case HitKind::TierSegment:
    case HitKind::PurposeDropdownBtn:
    case HitKind::UseRecBtn:
    case HitKind::OverflowBtn:
    case HitKind::PurposeMenuItem:
    case HitKind::OverflowMenuItem:
    case HitKind::AlertPrimaryBtn:
    case HitKind::AlertSecondaryBtn:
    case HitKind::DriftExpandBtn:
    case HitKind::DriftReapplyBtn:
    case HitKind::DriftDismissBtn:
    case HitKind::BodyTabBtn:
    case HitKind::MapNode:
    case HitKind::ItemRow:
    case HitKind::ItemToggle:
    case HitKind::ItemHoldBtn:
    case HitKind::BiosRebootBtn:
    case HitKind::SecOptInBatchBtn:
    case HitKind::SecRestoreAllBtn:
    case HitKind::SecOpenWinSecBtn:
    case HitKind::WipeDivider:
    case HitKind::BtnRunBenchmark:
    case HitKind::BtnRunFps30s:
    case HitKind::BtnExportReport:
    case HitKind::BtnExportSupportReport:
    case HitKind::BtnRestartNow:
    case HitKind::ScrollbarThumb:
    case HitKind::ScrollbarTrack:
    case HitKind::VssCheckbox:
    case HitKind::BtnApplyPlan:
    case HitKind::BtnCancelApply:
        return true;
    default:
        return draggingWipe_ || draggingScrollbar_;
    }
}

UiCursor HyperCoreSubView::GetDesiredCursor() const noexcept {
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

bool HyperCoreSubView::UpdateAnimation(float dtSeconds) {
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    bool any = false;

    bool scrollMoved = false;
    if (planScroll_.Update(dt)) {
        any = true;
        scrollMoved = true;
    }
    if (resultsScroll_.Update(dt)) {
        any = true;
        scrollMoved = true;
    }
    if (scrollMoved && hasLastBounds_ && !draggingScrollbar_ && !draggingWipe_ &&
        openPopup_ == PopupKind::None && draw::PointInRect(lastMouseX_, lastMouseY_, lastBounds_)) {
        hover_ = HitTest(lastMouseX_, lastMouseY_, ComputeLayout(lastBounds_));
    }

    if (onboardingAnimActive_) {
        const uint64_t wallMs = (onboardingStartTickMs_ > 0ULL)
            ? (::GetTickCount64() - onboardingStartTickMs_)
            : 0ULL;
        onboardingElapsed_ = (std::max)(onboardingElapsed_ + dt, static_cast<float>(wallMs) * 0.001f);
        if (onboardingElapsed_ >= kOnboardingDurSec || wallMs >= 700ULL) {
            onboardingElapsed_ = kOnboardingDurSec;
            onboardingAnimActive_ = false;
        }
        any = true;
    }

    if (segAnimating_) {
        segAnimElapsed_ += dt;
        const float t = segAnimElapsed_ / kSegSlideDurSec;
        if (t >= 1.0f) {
            segVisualPos_ = segAnimTarget_;
            segAnimating_ = false;
        } else {
            segVisualPos_ = segAnimStart_ + (segAnimTarget_ - segAnimStart_) * EaseOutCubic(t);
        }
        any = true;
    }

    if (slideAnimActive_) {
        slideAnimElapsed_ += dt;
        if (slideAnimElapsed_ >= kBodySlideDurSec) {
            slideAnimElapsed_ = kBodySlideDurSec;
            slideAnimActive_ = false;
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

    // Inline 900ms Hold-to-Confirm progress with live input guard so it NEVER sticks!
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
    bool onboardingNeedsAnim = onboardingAnimActive_;
    if (onboardingNeedsAnim && onboardingStartTickMs_ > 0ULL &&
        (::GetTickCount64() - onboardingStartTickMs_) >= 700ULL) {
        onboardingNeedsAnim = false;
    }
    return onboardingNeedsAnim ||
           segAnimating_ ||
           slideAnimActive_ ||
           applyStepAnimActive_ ||
           dotFadeActive_ ||
           holdActive_ ||
           (holdProgress_ > 0.001f) ||
           planScroll_.IsAnimating() ||
           resultsScroll_.IsAnimating();
}

} // namespace volt
