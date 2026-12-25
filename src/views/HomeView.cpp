#include "views/HomeView.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include "core/AppBrand.h"
#include "ui/BrandAssets.h"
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

// Restored Sora Utility Aero-Tech (Porcelain White x Ice Sky Blue x Electric Blue-Cyan)
constexpr D2D1_COLOR_F kCardGradTop   = {1.0f, 1.0f, 1.0f, 1.0f};            // #FFFFFF
constexpr D2D1_COLOR_F kCardGradBot   = {0.969f, 0.984f, 1.0f, 1.0f};        // #F7FBFF
constexpr D2D1_COLOR_F kCardBorder    = {0.831f, 0.902f, 0.980f, 1.0f};      // #D4E6FA
constexpr D2D1_COLOR_F kAccentBlue    = {0.145f, 0.388f, 0.922f, 1.0f};      // #2563EB
constexpr D2D1_COLOR_F kAccentCyan    = {0.024f, 0.714f, 0.831f, 1.0f};      // #06B6D4
constexpr D2D1_COLOR_F kAccentSky     = {0.055f, 0.647f, 0.914f, 1.0f};      // #0EA5E9
constexpr D2D1_COLOR_F kAccentRoyal   = {0.231f, 0.510f, 0.965f, 1.0f};      // #3B82F6
constexpr D2D1_COLOR_F kTextMain      = {0.059f, 0.090f, 0.165f, 1.0f};      // #0F172A
constexpr D2D1_COLOR_F kTextSub       = {0.278f, 0.333f, 0.412f, 1.0f};      // #475569
constexpr D2D1_COLOR_F kTextMuted     = {0.392f, 0.455f, 0.545f, 1.0f};      // #64748B
constexpr D2D1_COLOR_F kSoftIceBg     = {0.937f, 0.965f, 1.0f, 1.0f};        // #EFF6FF
constexpr D2D1_COLOR_F kSoftIceHover  = {0.878f, 0.941f, 1.0f, 1.0f};        // #E0F0FF
constexpr D2D1_COLOR_F kSoftIceBorder = {0.749f, 0.859f, 0.996f, 1.0f};      // #BFDBFE
constexpr D2D1_COLOR_F kTrackBg       = {0.886f, 0.933f, 0.976f, 1.0f};      // #E2EEF9
constexpr D2D1_COLOR_F kWarnAmber     = {0.851f, 0.467f, 0.024f, 1.0f};      // #D97706
constexpr D2D1_COLOR_F kCritRed       = {0.863f, 0.149f, 0.149f, 1.0f};      // #DC2626
constexpr D2D1_COLOR_F kOkGreen       = {0.086f, 0.639f, 0.290f, 1.0f};      // #16A34A

constexpr float kPadX = 24.0f;
constexpr float kPadTop = 14.0f;
constexpr float kGap = 14.0f;
constexpr float kCardRadius = 14.0f;

constexpr std::array<std::wstring_view, 4> kPowerPlanLabels = {
    L"Tiết kiệm điện",
    L"Cân bằng",
    L"Hiệu năng cao",
    L"Hiệu năng tối đa"
};

constexpr std::array<std::wstring_view, 4> kPowerPlanSubs = {
    L"Êm mát, tiết kiệm điện và kéo dài pin",
    L"Tự động điều chỉnh xung nhịp theo tải",
    L"Giữ xung ổn định cho tác vụ nặng",
    L"Độ trễ thấp nhất khi chơi game"
};

constexpr std::array<std::wstring_view, 4> kQuickActionLabels = {
    L"Dọn rác",
    L"Xóa DNS",
    L"Tải lại Explorer",
    L"Xả RAM"
};

bool PtInRectF(float x, float y, const D2D1_RECT_F& r) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

std::wstring FormatGB(uint64_t bytes) {
    const double gb = static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0);
    wchar_t buf[32]{};
    if (gb >= 100.0) {
        swprintf_s(buf, L"%.0f GB", gb);
    } else {
        swprintf_s(buf, L"%.1f GB", gb);
    }
    return buf;
}

std::wstring FormatGBVal(double gb) {
    wchar_t buf[32]{};
    if (gb >= 100.0) {
        swprintf_s(buf, L"%.0f GB", gb);
    } else {
        swprintf_s(buf, L"%.1f GB", gb);
    }
    return buf;
}

std::wstring FormatGhz(double ghz) {
    if (ghz <= 0.1) {
        return L"-- GHz";
    }
    wchar_t buf[24]{};
    swprintf_s(buf, L"%.2f GHz", ghz);
    return buf;
}

void DrawKpiVectorIcon(const UiResources& ui,
                       int kind,
                       float cx,
                       float cy,
                       const D2D1_COLOR_F& col,
                       ID2D1StrokeStyle* stroke) noexcept {
    if (!ui.rt || !ui.brush) return;
    ui.brush->SetColor(col);
    switch (kind) {
        case 0: { // CPU chip
            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 4.4f, cy - 4.4f, cx + 4.4f, cy + 4.4f), 1.4f, 1.4f), ui.brush, 1.3f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx - 2.0f, cy - 6.6f), D2D1::Point2F(cx - 2.0f, cy - 4.4f), ui.brush, 1.2f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx + 2.0f, cy - 6.6f), D2D1::Point2F(cx + 2.0f, cy - 4.4f), ui.brush, 1.2f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx - 2.0f, cy + 4.4f), D2D1::Point2F(cx - 2.0f, cy + 6.6f), ui.brush, 1.2f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx + 2.0f, cy + 4.4f), D2D1::Point2F(cx + 2.0f, cy + 6.6f), ui.brush, 1.2f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx - 6.6f, cy - 2.0f), D2D1::Point2F(cx - 4.4f, cy - 2.0f), ui.brush, 1.2f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx - 6.6f, cy + 2.0f), D2D1::Point2F(cx - 4.4f, cy + 2.0f), ui.brush, 1.2f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx + 4.4f, cy - 2.0f), D2D1::Point2F(cx + 6.6f, cy - 2.0f), ui.brush, 1.2f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx + 4.4f, cy + 2.0f), D2D1::Point2F(cx + 6.6f, cy + 2.0f), ui.brush, 1.2f, stroke);
            break;
        }
        case 1: { // GPU monitor frame
            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 6.2f, cy - 4.6f, cx + 6.2f, cy + 3.2f), 1.4f, 1.4f), ui.brush, 1.3f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx - 2.8f, cy + 5.8f), D2D1::Point2F(cx + 2.8f, cy + 5.8f), ui.brush, 1.3f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx, cy + 3.2f), D2D1::Point2F(cx, cy + 5.8f), ui.brush, 1.2f, stroke);
            break;
        }
        case 2: { // RAM stick
            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 6.6f, cy - 3.8f, cx + 6.6f, cy + 3.4f), 1.4f, 1.4f), ui.brush, 1.3f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx - 3.2f, cy - 1.4f), D2D1::Point2F(cx - 3.2f, cy + 1.2f), ui.brush, 1.3f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx, cy - 1.4f), D2D1::Point2F(cx, cy + 1.2f), ui.brush, 1.3f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx + 3.2f, cy - 1.4f), D2D1::Point2F(cx + 3.2f, cy + 1.2f), ui.brush, 1.3f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx - 4.2f, cy + 5.4f), D2D1::Point2F(cx + 4.2f, cy + 5.4f), ui.brush, 1.15f, stroke);
            break;
        }
        default: { // Network globe
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 5.6f, 5.6f), ui.brush, 1.25f, stroke);
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.5f, 5.6f), ui.brush, 1.1f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx - 5.6f, cy), D2D1::Point2F(cx + 5.6f, cy), ui.brush, 1.1f, stroke);
            break;
        }
    }
}

void DrawDriveMiniIcon(const UiResources& ui,
                       float cx,
                       float cy,
                       const D2D1_COLOR_F& col,
                       ID2D1StrokeStyle* stroke) noexcept {
    if (!ui.rt || !ui.brush) return;
    ui.brush->SetColor(col);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 6.0f, cy - 4.4f, cx + 6.0f, cy + 4.4f), 1.8f, 1.8f), ui.brush, 1.3f, stroke);
    ui.rt->DrawLine(D2D1::Point2F(cx - 5.4f, cy + 1.2f), D2D1::Point2F(cx + 5.4f, cy + 1.2f), ui.brush, 1.1f, stroke);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 3.2f, cy + 2.8f), 0.9f, 0.9f), ui.brush);
}

void DrawMiniVectorIcon(const UiResources& ui,
                        int kind,
                        float cx,
                        float cy,
                        float r,
                        const D2D1_COLOR_F& col,
                        ID2D1StrokeStyle* stroke) noexcept {
    if (!ui.rt || !ui.brush) return;
    ui.brush->SetColor(col);
    switch (kind) {
        case 0: { // Dọn rác (trash can)
            ui.rt->DrawLine(D2D1::Point2F(cx - r * 0.75f, cy - r * 0.45f), D2D1::Point2F(cx + r * 0.75f, cy - r * 0.45f), ui.brush, 1.4f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx - r * 0.30f, cy - r * 0.72f), D2D1::Point2F(cx + r * 0.30f, cy - r * 0.72f), ui.brush, 1.4f, stroke);
            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - r * 0.52f, cy - r * 0.40f, cx + r * 0.52f, cy + r * 0.72f), 1.5f, 1.5f), ui.brush, 1.35f, stroke);
            break;
        }
        case 1: { // Xóa DNS (globe)
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r * 0.74f, r * 0.74f), ui.brush, 1.35f, stroke);
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r * 0.34f, r * 0.74f), ui.brush, 1.2f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx - r * 0.74f, cy), D2D1::Point2F(cx + r * 0.74f, cy), ui.brush, 1.2f, stroke);
            break;
        }
        case 2: { // Tải lại Explorer (refresh arc)
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r * 0.62f, r * 0.62f), ui.brush, 1.35f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx + r * 0.28f, cy - r * 0.78f), D2D1::Point2F(cx + r * 0.62f, cy - r * 0.42f), ui.brush, 1.35f, stroke);
            ui.rt->DrawLine(D2D1::Point2F(cx + r * 0.62f, cy - r * 0.42f), D2D1::Point2F(cx + r * 0.18f, cy - r * 0.34f), ui.brush, 1.35f, stroke);
            break;
        }
        case 3:
        default: { // Xả RAM (memory module)
            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - r * 0.78f, cy - r * 0.46f, cx + r * 0.78f, cy + r * 0.46f), 1.8f, 1.8f), ui.brush, 1.35f, stroke);
            for (int i = -1; i <= 1; ++i) {
                const float x = cx + static_cast<float>(i) * r * 0.36f;
                ui.rt->DrawLine(D2D1::Point2F(x, cy - r * 0.18f), D2D1::Point2F(x, cy + r * 0.18f), ui.brush, 1.4f, stroke);
            }
            break;
        }
    }
}

} // namespace

HomeView::HomeView() {
    RefreshDriveRowSpaces();
}

HomeView::~HomeView() {
    ReleaseCachedResources();
}

void HomeView::SetCallbacks(HomeViewCallbacks cbs) {
    cbs_ = std::move(cbs);
}

void HomeView::SetSnapshot(const HardwareSnapshot& snap) {
    snap_ = snap;
    if (!snap.windowsVersionLabel.empty()) {
        osNameDisplay_ = snap.windowsVersionLabel;
    }
    if (snap.ramTotalGB > 0.1) {
        ramTotalGB_ = snap.ramTotalGB;
        ramUsedGB_  = snap.ramUsedGB;
    }
    if (snap.totalProcesses > 0) {
        totalProcs_ = snap.totalProcesses;
    }
    if (snap.totalTweaksCount > 0) {
        enabledTweaks_ = snap.activeTweaksCount;
        totalTweaks_   = snap.totalTweaksCount;
    }
    restorePointCount_ = (std::max)(0, snap.restorePointCount);
    RefreshDriveRowSpaces();
}

void HomeView::SetOsAndStatus(const std::wstring& osName,
                              const std::wstring& osBuild,
                              int enabledTweaks,
                              int totalTweaks,
                              int restorePointCount,
                              bool turboActive) {
    if (!osName.empty()) osNameDisplay_ = osName;
    if (!osBuild.empty()) osBuildDisplay_ = osBuild;
    enabledTweaks_     = (std::max)(0, enabledTweaks);
    totalTweaks_       = (std::max)(0, totalTweaks);
    restorePointCount_ = (std::max)(0, restorePointCount);
    turboActive_       = turboActive;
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
    if (totalGB > 0.05) {
        ramUsedGB_  = usedGB;
        ramTotalGB_ = totalGB;
    }
    if (totalProcs > 0) {
        totalProcs_ = totalProcs;
    }
}

void HomeView::SetLiveEnabled(bool enabled) {
    liveEnabled_ = enabled;
}

void HomeView::SetSelectedMetric(HomeMetricKind kind) {
    selectedMetric_ = kind;
}

void HomeView::SetMetricSnapshot(const HomeLiveSample& sample, const MetricRingStats& ring) {
    latestSample_ = sample;
    const size_t idx = (std::min)(static_cast<size_t>(selectedMetric_), rings_.size() - 1);
    rings_[idx] = ring;
}

void HomeView::SetAllMetricSnapshots(const HomeLiveSample& sample,
                                     const MetricRingStats& cpuRing,
                                     const MetricRingStats& gpuRing,
                                     const MetricRingStats& ramRing,
                                     const MetricRingStats& pingRing) {
    latestSample_ = sample;
    rings_[0] = cpuRing;
    rings_[1] = gpuRing;
    rings_[2] = ramRing;
    rings_[3] = pingRing;
}

void HomeView::SetPowerPlanState(const PowerPlanState& state) {
    powerState_ = state;
}

void HomeView::SetFixedDrives(const std::vector<wchar_t>& drives, wchar_t selectedDrive) {
    if (!drives.empty()) {
        fixedDrives_ = drives;
    }
    selectedDrive_ = selectedDrive;
    RefreshDriveRowSpaces();
}

void HomeView::SetDiskBreakdown(const DiskBreakdownResult& breakdown, bool scanning) {
    diskBreakdown_ = breakdown;
    diskScanning_  = scanning;
    if (breakdown.driveLetter != 0) {
        for (auto& row : driveRows_) {
            if (towupper(row.letter) == towupper(breakdown.driveLetter)) {
                if (breakdown.totalBytes > 0) {
                    row.totalBytes = breakdown.totalBytes;
                    row.freeBytes  = breakdown.freeBytes;
                    const uint64_t used = (row.totalBytes > row.freeBytes) ? (row.totalBytes - row.freeBytes) : 0;
                    row.usedPct = static_cast<int>(std::lround(static_cast<double>(used) * 100.0 / static_cast<double>(row.totalBytes)));
                }
            }
        }
    }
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
    shutdownActive_     = active;
    shutdownShortLabel_ = shortLabel.empty() ? L"Chưa đặt" : shortLabel;
}

void HomeView::SetPerfDiagnosis(const PerfDiagnosisReport& report, bool auditing) {
    perfReport_    = report;
    hasPerfReport_ = true;
    perfAuditing_  = auditing;
}

void HomeView::RefreshDriveRowSpaces() {
    driveRows_.clear();
    std::vector<wchar_t> letters = fixedDrives_;
    if (letters.empty()) {
        const DWORD mask = ::GetLogicalDrives();
        for (int i = 0; i < 26; ++i) {
            if ((mask & (1u << i)) == 0) continue;
            const wchar_t ch = static_cast<wchar_t>(L'A' + i);
            const wchar_t root[4] = {ch, L':', L'\\', L'\0'};
            if (::GetDriveTypeW(root) == DRIVE_FIXED) {
                letters.push_back(ch);
            }
        }
        if (letters.empty()) letters.push_back(L'C');
    }

    for (size_t i = 0; i < letters.size() && static_cast<int>(i) < kMaxDriveRows; ++i) {
        const wchar_t ch = static_cast<wchar_t>(towupper(letters[i]));
        const wchar_t root[4] = {ch, L':', L'\\', L'\0'};
        ULARGE_INTEGER avail{}, total{}, freeBytes{};
        HomeDriveRowInfo info{};
        info.letter = ch;
        if (::GetDiskFreeSpaceExW(root, &avail, &total, &freeBytes) && total.QuadPart > 0) {
            info.totalBytes = total.QuadPart;
            info.freeBytes  = freeBytes.QuadPart;
            const uint64_t used = (total.QuadPart > freeBytes.QuadPart) ? (total.QuadPart - freeBytes.QuadPart) : 0;
            info.usedPct = (std::clamp)(
                static_cast<int>(std::lround(static_cast<double>(used) * 100.0 / static_cast<double>(total.QuadPart))),
                0, 100);
        }
        driveRows_.push_back(info);
    }
}

void HomeView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (!ui.dw || !ui.rt) return;
    if (cachedDw_ != ui.dw) {
        const_cast<HomeView*>(this)->ReleaseCachedResources();
        cachedDw_      = ui.dw;
        cachedFactory_ = ui.factory;

        auto makeFmt = [&](float sz, DWRITE_FONT_WEIGHT w) -> IDWriteTextFormat* {
            IDWriteTextFormat* f = nullptr;
            if (FAILED(ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sz, L"vi-VN", &f)) || !f) {
                ui.dw->CreateTextFormat(Theme::FONT_FAMILY_FALLBACK, nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sz, L"vi-VN", &f);
            }
            if (f) f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            return f;
        };
        fontPageTitle_ = makeFmt(20.0f, DWRITE_FONT_WEIGHT_BOLD);
        fontCardTitle_ = makeFmt(14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fontKpiLabel_  = makeFmt(11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fontKpiVal_    = makeFmt(23.0f, DWRITE_FONT_WEIGHT_BOLD);
        fontKpiSub_    = makeFmt(11.0f, DWRITE_FONT_WEIGHT_REGULAR);
        fontBody_      = makeFmt(12.5f, DWRITE_FONT_WEIGHT_REGULAR);
        fontBodySemi_  = makeFmt(12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fontSmall_     = makeFmt(11.5f, DWRITE_FONT_WEIGHT_REGULAR);
        fontMicro_     = makeFmt(10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    }
    auto makeLinBrush = [&](const D2D1_COLOR_F& c0, const D2D1_COLOR_F& c1) -> ID2D1LinearGradientBrush* {
        const D2D1_GRADIENT_STOP stops[2] = {{0.0f, c0}, {1.0f, c1}};
        ID2D1GradientStopCollection* sc = nullptr;
        if (FAILED(ui.rt->CreateGradientStopCollection(stops, 2, &sc)) || !sc) return nullptr;
        ID2D1LinearGradientBrush* br = nullptr;
        const auto props = D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, 1.0f));
        (void)ui.rt->CreateLinearGradientBrush(props, sc, &br);
        sc->Release();
        return br;
    };
    if (!cardBgBrush_) {
        cardBgBrush_ = makeLinBrush(kCardGradTop, kCardGradBot);
    }
    if (!accentBrushes_[0]) {
        accentBrushes_[0] = makeLinBrush(kAccentBlue, kAccentCyan);
    }
    if (!accentBrushes_[1]) {
        accentBrushes_[1] = makeLinBrush(Theme::HexColor(0x1E40AF), Theme::HexColor(0x0284C7));
    }
    if (!accentBrushes_[2]) {
        accentBrushes_[2] = makeLinBrush(Theme::HexColor(0x1D4ED8), Theme::HexColor(0x0891B2));
    }
    if (!roundStroke_ && ui.factory) {
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties();
        props.startCap  = D2D1_CAP_STYLE_ROUND;
        props.endCap    = D2D1_CAP_STYLE_ROUND;
        props.lineJoin  = D2D1_LINE_JOIN_ROUND;
        ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStroke_);
    }
    if (!dashStroke_ && ui.factory) {
        const float dashes[2] = {3.0f, 3.0f};
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties();
        props.dashStyle = D2D1_DASH_STYLE_CUSTOM;
        props.dashCap   = D2D1_CAP_STYLE_ROUND;
        ui.factory->CreateStrokeStyle(props, dashes, 2, &dashStroke_);
    }
    if (ui.factory && !geoFooterUpdate_) {
        if (SUCCEEDED(ui.factory->CreatePathGeometry(&geoFooterUpdate_)) && geoFooterUpdate_) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(geoFooterUpdate_->Open(&sink)) && sink) {
                sink->BeginFigure(D2D1::Point2F(5.2f, -2.0f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(2.6f, -4.8f), D2D1::SizeF(5.5f, 5.5f), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                sink->Release();
            }
        }
    }
    if (ui.factory && !geoFooterDiscord_) {
        if (SUCCEEDED(ui.factory->CreatePathGeometry(&geoFooterDiscord_)) && geoFooterDiscord_) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(geoFooterDiscord_->Open(&sink)) && sink) {
                sink->BeginFigure(D2D1::Point2F(-4.6f, -4.6f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(0.0f, -5.6f), D2D1::Point2F(4.6f, -4.6f)));
                sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(6.9f, -3.6f), D2D1::Point2F(8.0f, 0.5f), D2D1::Point2F(7.5f, 4.0f)));
                sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(5.5f, 5.5f), D2D1::Point2F(3.6f, 6.0f)));
                sink->AddLine(D2D1::Point2F(2.6f, 4.4f));
                sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(0.0f, 5.0f), D2D1::Point2F(-2.6f, 4.4f)));
                sink->AddLine(D2D1::Point2F(-3.6f, 6.0f));
                sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(-5.5f, 5.5f), D2D1::Point2F(-7.5f, 4.0f)));
                sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(-8.0f, 0.5f), D2D1::Point2F(-6.9f, -3.6f), D2D1::Point2F(-4.6f, -4.6f)));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                sink->Release();
            }
        }
    }
    if (ui.factory && !geoFooterLegal_) {
        if (SUCCEEDED(ui.factory->CreatePathGeometry(&geoFooterLegal_)) && geoFooterLegal_) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(geoFooterLegal_->Open(&sink)) && sink) {
                sink->BeginFigure(D2D1::Point2F(0.0f, -6.2f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(5.0f, -4.1f));
                sink->AddLine(D2D1::Point2F(4.6f, 1.0f));
                sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(3.0f, 4.5f), D2D1::Point2F(0.0f, 6.2f)));
                sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(-3.0f, 4.5f), D2D1::Point2F(-4.6f, 1.0f)));
                sink->AddLine(D2D1::Point2F(-5.0f, -4.1f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                sink->Release();
            }
        }
    }
}

void HomeView::ReleaseCachedResources() noexcept {
    SafeRelease(roundStroke_);
    SafeRelease(dashStroke_);
    SafeRelease(cardBgBrush_);
    for (auto*& br : accentBrushes_) {
        SafeRelease(br);
    }
    for (auto& sc : sparkCaches_) {
        SafeRelease(sc.fillGeo);
        SafeRelease(sc.lineGeo);
        SafeRelease(sc.fillBrush);
        sc.count = 0;
    }
    SafeRelease(geoFooterUpdate_);
    SafeRelease(geoFooterDiscord_);
    SafeRelease(geoFooterLegal_);
    SafeRelease(fontPageTitle_);
    SafeRelease(fontCardTitle_);
    SafeRelease(fontKpiLabel_);
    SafeRelease(fontKpiVal_);
    SafeRelease(fontKpiSub_);
    SafeRelease(fontBody_);
    SafeRelease(fontBodySemi_);
    SafeRelease(fontSmall_);
    SafeRelease(fontMicro_);
    cachedDw_      = nullptr;
    cachedFactory_ = nullptr;
}

void HomeView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

void HomeView::OnDeactivate() {
    hover_   = {};
    pressed_ = {};
}

bool HomeView::WantsHandCursor() const noexcept {
    return hover_.kind != HitKind::None;
}

HomeView::LayoutMetrics HomeView::ComputeLayout(const D2D1_RECT_F& bounds) const noexcept {
    LayoutMetrics m{};
    const float x0 = bounds.left + kPadX;
    const float x1 = bounds.right - kPadX;
    const float fullW = (std::max)(640.0f, x1 - x0);
    // Reserve full clearance above floating 8-icon BottomDock
    const float bottomLimit = bounds.bottom - Theme::BOTTOM_DOCK_CLEARANCE - 8.0f;
    float y = bounds.top + kPadTop;

    // Compact page title header (34px)
    m.headerRect = D2D1::RectF(x0, y, x1, y + 34.0f);
    m.liveToggleRect = D2D1::RectF(x1 - 122.0f, y + 4.0f, x1, y + 30.0f);
    y += 34.0f + 12.0f;

    const float availH = (std::max)(440.0f, bottomLimit - y);
    const float tier3H = 60.0f;
    const float tier1H = (std::clamp)(availH * 0.265f, 130.0f, 156.0f);
    const float tier2H = (std::max)(230.0f, availH - tier1H - tier3H - kGap * 2.0f);

    // Tier 1: 4 equal KPI sparkline cards
    const float kpiW = (fullW - kGap * 3.0f) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        const float cx = x0 + static_cast<float>(i) * (kpiW + kGap);
        m.kpiCards[static_cast<size_t>(i)] = D2D1::RectF(cx, y, cx + kpiW, y + tier1H);
    }
    y += tier1H + kGap;

    // Tier 2: 3 balanced columns (34% | 33% | 33%)
    const float innerW = fullW - kGap * 2.0f;
    const float col1W = std::floor(innerW * 0.34f);
    const float col2W = std::floor(innerW * 0.33f);
    const float col3W = innerW - col1W - col2W;

    m.statusCard = D2D1::RectF(x0, y, x0 + col1W, y + tier2H);
    {
        const float px = m.statusCard.left + 16.0f;
        const float pw = m.statusCard.right - 16.0f;
        const float btnH = 38.0f;
        m.openTweaksBtn = D2D1::RectF(px, m.statusCard.bottom - 14.0f - btnH, pw, m.statusCard.bottom - 14.0f);
        const float rowsTop = m.statusCard.top + 48.0f;
        const float rowsBot = m.openTweaksBtn.top - 12.0f;
        const float rowH = (std::max)(36.0f, (rowsBot - rowsTop) / 4.0f);
        for (int i = 0; i < 4; ++i) {
            const float ry = rowsTop + static_cast<float>(i) * rowH;
            m.statusRows[static_cast<size_t>(i)] = D2D1::RectF(px, ry, pw, ry + rowH - 2.0f);
        }
    }

    const float c2x = m.statusCard.right + kGap;
    m.drivesCard = D2D1::RectF(c2x, y, c2x + col2W, y + tier2H);
    {
        m.openPartitionsLink = D2D1::RectF(m.drivesCard.right - 102.0f, m.drivesCard.top + 13.0f, m.drivesCard.right - 14.0f, m.drivesCard.top + 37.0f);
        const int count = (std::min)(static_cast<int>(driveRows_.size()), kMaxDriveRows);
        m.driveRowCount = count;
        const float px = m.drivesCard.left + 16.0f;
        const float pw = m.drivesCard.right - 16.0f;
        const float rowsTop = m.drivesCard.top + 50.0f;
        const float rowGap = 9.0f;
        const float rowH = (count <= 2) ? 74.0f : (std::max)(48.0f, (m.drivesCard.bottom - 16.0f - rowsTop - rowGap * (count - 1)) / static_cast<float>((std::max)(1, count)));
        for (int i = 0; i < count; ++i) {
            const float ry = rowsTop + static_cast<float>(i) * (rowH + rowGap);
            const D2D1_RECT_F rr = D2D1::RectF(px, ry, pw, ry + rowH);
            m.driveRows[static_cast<size_t>(i)] = rr;
            const float bW = 70.0f;
            const float bH = 26.0f;
            const float by = rr.top + (rowH - bH) * 0.5f;
            m.driveCleanBtns[static_cast<size_t>(i)] = D2D1::RectF(rr.right - 10.0f - bW, by, rr.right - 10.0f, by + bH);
        }
    }

    const float c3x = m.drivesCard.right + kGap;
    m.powerCard = D2D1::RectF(c3x, y, c3x + col3W, y + tier2H);
    {
        const float px = m.powerCard.left + 16.0f;
        const float pw = m.powerCard.right - 16.0f;
        const float rowsTop = m.powerCard.top + 50.0f;
        const float rowsBot = m.powerCard.bottom - 14.0f;
        const float rg = 7.0f;
        const float rh = (std::max)(40.0f, (rowsBot - rowsTop - rg * 3.0f) / 4.0f);
        for (int i = 0; i < 4; ++i) {
            const float ry = rowsTop + static_cast<float>(i) * (rh + rg);
            m.powerRows[static_cast<size_t>(i)] = D2D1::RectF(px, ry, pw, ry + rh);
        }
    }

    y += tier2H + kGap;

    // Tier 3: Horizontal 4-button quick strip + Right compact brand/links strip
    const float rightStripW = 460.0f;
    m.tier3LeftCard  = D2D1::RectF(x0, y, x1 - rightStripW - kGap, y + tier3H);
    m.tier3RightCard = D2D1::RectF(m.tier3LeftCard.right + kGap, y, x1, y + tier3H);
    {
        const float lp = 12.0f;
        const float bg = 8.0f;
        const float availW = (m.tier3LeftCard.right - lp) - (m.tier3LeftCard.left + lp);
        const float bw = (availW - bg * 3.0f) / 4.0f;
        const float by0 = m.tier3LeftCard.top + 11.0f;
        const float by1 = m.tier3LeftCard.bottom - 11.0f;
        for (int i = 0; i < 4; ++i) {
            const float bx = m.tier3LeftCard.left + lp + static_cast<float>(i) * (bw + bg);
            m.quickBtns[static_cast<size_t>(i)] = D2D1::RectF(bx, by0, bx + bw, by1);
        }
    }
    {
        const float ry0 = m.tier3RightCard.top + 16.0f;
        const float ry1 = m.tier3RightCard.bottom - 16.0f;
        float rx = m.tier3RightCard.right - 10.0f;
        m.linkLegal   = D2D1::RectF(rx - 90.0f, ry0, rx, ry1); rx -= 94.0f;
        m.linkDiscord = D2D1::RectF(rx - 76.0f, ry0, rx, ry1); rx -= 80.0f;
        m.linkUpdate  = D2D1::RectF(rx - 104.0f, ry0, rx, ry1);
    }

    return m;
}

HomeView::HitResult HomeView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (PtInRectF(x, y, m.liveToggleRect)) return {HitKind::LiveTogglePill, 0};
    for (int i = 0; i < 4; ++i) {
        if (PtInRectF(x, y, m.kpiCards[static_cast<size_t>(i)])) return {HitKind::KpiCard, i};
    }
    if (PtInRectF(x, y, m.openTweaksBtn)) return {HitKind::OpenTweaksBtn, 0};
    if (PtInRectF(x, y, m.statusRows[2])) return {HitKind::StatusRestoreRow, 2};
    if (PtInRectF(x, y, m.statusRows[3])) return {HitKind::StatusShutdownRow, 3};
    if (PtInRectF(x, y, m.openPartitionsLink)) return {HitKind::OpenPartitionsLink, 0};
    for (int i = 0; i < m.driveRowCount; ++i) {
        if (PtInRectF(x, y, m.driveCleanBtns[static_cast<size_t>(i)])) return {HitKind::DriveCleanBtn, i};
        if (PtInRectF(x, y, m.driveRows[static_cast<size_t>(i)])) return {HitKind::DriveRow, i};
    }
    for (int i = 0; i < 4; ++i) {
        if (PtInRectF(x, y, m.powerRows[static_cast<size_t>(i)])) return {HitKind::PowerPlanRow, i};
    }
    for (int i = 0; i < 4; ++i) {
        if (PtInRectF(x, y, m.quickBtns[static_cast<size_t>(i)])) return {HitKind::QuickActionBtn, i};
    }
    if (PtInRectF(x, y, m.linkUpdate)) return {HitKind::LinkUpdate, 0};
    if (PtInRectF(x, y, m.linkDiscord)) return {HitKind::LinkDiscord, 0};
    if (PtInRectF(x, y, m.linkLegal)) return {HitKind::LinkLegal, 0};
    return {};
}

void HomeView::DrawPrimaryGradBtn(const UiResources& ui,
                                  const D2D1_RECT_F& rect,
                                  float radius,
                                  bool hover,
                                  bool pressed) const noexcept {
    if (!ui.rt) return;
    const size_t idx = pressed ? 2u : (hover ? 1u : 0u);
    if (ID2D1LinearGradientBrush* br = accentBrushes_[idx]) {
        br->SetStartPoint(D2D1::Point2F(rect.left, rect.top));
        br->SetEndPoint(D2D1::Point2F(rect.right, rect.bottom));
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), br);
    } else {
        draw::FillRoundRect(ui, rect, radius, pressed ? Theme::HexColor(0x1D4ED8) : (hover ? Theme::HexColor(0x1E40AF) : kAccentBlue));
    }
}

void HomeView::DrawAeroCard(const UiResources& ui, const D2D1_RECT_F& rect, float radius) const noexcept {
    if (!ui.rt) return;
    if (cardBgBrush_) {
        cardBgBrush_->SetStartPoint(D2D1::Point2F(rect.left, rect.top));
        cardBgBrush_->SetEndPoint(D2D1::Point2F(rect.left, rect.bottom));
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), cardBgBrush_);
    } else {
        draw::FillRoundRect(ui, rect, radius, kCardGradTop);
    }
    draw::DrawRoundRect(ui, rect, radius, kCardBorder, 1.0f);
}

void HomeView::DrawSparkline(const UiResources& ui,
                             int slot,
                             const D2D1_RECT_F& plotRect,
                             const MetricRingStats& ring,
                             float maxVal,
                             const D2D1_COLOR_F& lineColor,
                             const D2D1_COLOR_F& fillColor) const noexcept {
    if (!ui.rt || !ui.factory || !ui.brush) return;
    const float w = plotRect.right - plotRect.left;
    const float h = plotRect.bottom - plotRect.top;
    if (w < 8.0f || h < 8.0f) return;

    const float yMin = plotRect.top + 4.0f;
    const float yMax = plotRect.bottom - 3.0f;
    const float plotH = (std::max)(2.0f, yMax - yMin);

    // Subtle horizontal 25% / 50% / 75% dashed hairlines + crisp baseline
    ui.brush->SetColor(Theme::WithAlpha(Theme::HOME_GRAPH_GRID, 0.90f));
    ID2D1StrokeStyle* gridStyle = dashStroke_ ? dashStroke_ : nullptr;
    for (int g = 1; g <= 3; ++g) {
        const float frac = static_cast<float>(g) * 0.25f;
        const float gy = std::floor(yMax - frac * plotH) + 0.5f;
        ui.rt->DrawLine(D2D1::Point2F(plotRect.left, gy), D2D1::Point2F(plotRect.right, gy), ui.brush, 1.0f, gridStyle);
    }
    ui.brush->SetColor(Theme::WithAlpha(kCardBorder, 0.85f));
    const float baseY = std::floor(plotRect.bottom - 1.0f) + 0.5f;
    ui.rt->DrawLine(D2D1::Point2F(plotRect.left, baseY), D2D1::Point2F(plotRect.right, baseY), ui.brush, 1.0f);

    if (ring.count < 2) {
        // Gentle baseline bar while first live sample settles
        ui.brush->SetColor(Theme::WithAlpha(lineColor, 0.35f));
        ui.rt->DrawLine(D2D1::Point2F(plotRect.left, baseY - 2.0f), D2D1::Point2F(plotRect.right, baseY - 2.0f), ui.brush, 1.5f, roundStroke_);
        return;
    }

    const int n = (std::min)(ring.count, static_cast<int>(ring.values.size()));
    const float denom = (maxVal > 0.01f) ? maxVal : 100.0f;
    SparklineCache& cache = sparkCaches_[static_cast<size_t>((std::clamp)(slot, 0, 3))];
    const bool rectMatch =
        std::fabs(cache.rect.left - plotRect.left) < 0.25f &&
        std::fabs(cache.rect.top - plotRect.top) < 0.25f &&
        std::fabs(cache.rect.right - plotRect.right) < 0.25f &&
        std::fabs(cache.rect.bottom - plotRect.bottom) < 0.25f;
    bool dataMatch = (cache.count == n && std::fabs(cache.maxVal - denom) < 0.01f && rectMatch);
    if (dataMatch) {
        for (int i = 0; i < n; ++i) {
            if (std::fabs(cache.values[static_cast<size_t>(i)] - ring.values[static_cast<size_t>(i)]) > 0.01f) {
                dataMatch = false;
                break;
            }
        }
    }
    if (!cache.fillBrush) {
        const D2D1_GRADIENT_STOP stops[2] = {
            {0.0f, Theme::WithAlpha(lineColor, 0.22f)},
            {1.0f, Theme::WithAlpha(lineColor, 0.01f)}
        };
        ID2D1GradientStopCollection* sc = nullptr;
        if (SUCCEEDED(ui.rt->CreateGradientStopCollection(stops, 2, &sc)) && sc) {
            const auto props = D2D1::LinearGradientBrushProperties(
                D2D1::Point2F(plotRect.left, yMin),
                D2D1::Point2F(plotRect.left, plotRect.bottom - 1.0f));
            (void)ui.rt->CreateLinearGradientBrush(props, sc, &cache.fillBrush);
            sc->Release();
        }
    }
    if (!dataMatch || !cache.fillGeo || !cache.lineGeo) {
        SafeRelease(cache.fillGeo);
        SafeRelease(cache.lineGeo);
        if (FAILED(ui.factory->CreatePathGeometry(&cache.fillGeo)) || !cache.fillGeo) return;
        if (FAILED(ui.factory->CreatePathGeometry(&cache.lineGeo)) || !cache.lineGeo) {
            SafeRelease(cache.fillGeo);
            return;
        }
        std::array<D2D1_POINT_2F, 60> pts{};
        for (int i = 0; i < n; ++i) {
            const float val = (std::clamp)(ring.values[static_cast<size_t>(i)], 0.0f, denom);
            const float t = static_cast<float>(i) / static_cast<float>(n - 1);
            pts[static_cast<size_t>(i)] = D2D1::Point2F(
                plotRect.left + t * w,
                (std::clamp)(yMax - (val / denom) * plotH, yMin, yMax));
        }

        // Smooth Catmull-Rom -> Cubic Bezier spline with Y-clamping to [yMin, yMax]
        ID2D1GeometrySink* fs = nullptr;
        ID2D1GeometrySink* ls = nullptr;
        if (SUCCEEDED(cache.fillGeo->Open(&fs)) && SUCCEEDED(cache.lineGeo->Open(&ls))) {
            fs->BeginFigure(D2D1::Point2F(pts[0].x, plotRect.bottom - 1.0f), D2D1_FIGURE_BEGIN_FILLED);
            fs->AddLine(pts[0]);
            ls->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_HOLLOW);

            for (int i = 0; i < n - 1; ++i) {
                const D2D1_POINT_2F p0 = pts[static_cast<size_t>((std::max)(0, i - 1))];
                const D2D1_POINT_2F p1 = pts[static_cast<size_t>(i)];
                const D2D1_POINT_2F p2 = pts[static_cast<size_t>(i + 1)];
                const D2D1_POINT_2F p3 = pts[static_cast<size_t>((std::min)(n - 1, i + 2))];

                const D2D1_POINT_2F cp1 = D2D1::Point2F(
                    (std::clamp)(p1.x + (p2.x - p0.x) / 6.0f, p1.x, p2.x),
                    (std::clamp)(p1.y + (p2.y - p0.y) / 6.0f, yMin, yMax));
                const D2D1_POINT_2F cp2 = D2D1::Point2F(
                    (std::clamp)(p2.x - (p3.x - p1.x) / 6.0f, p1.x, p2.x),
                    (std::clamp)(p2.y - (p3.y - p1.y) / 6.0f, yMin, yMax));

                const D2D1_BEZIER_SEGMENT seg = D2D1::BezierSegment(cp1, cp2, p2);
                fs->AddBezier(seg);
                ls->AddBezier(seg);
            }

            const D2D1_POINT_2F lastPt = pts[static_cast<size_t>(n - 1)];
            fs->AddLine(D2D1::Point2F(lastPt.x, plotRect.bottom - 1.0f));
            fs->EndFigure(D2D1_FIGURE_END_CLOSED);
            ls->EndFigure(D2D1_FIGURE_END_OPEN);
            fs->Close();
            ls->Close();

            cache.lastX = lastPt.x;
            cache.lastY = lastPt.y;
        }
        SafeRelease(fs);
        SafeRelease(ls);
        cache.rect   = plotRect;
        cache.maxVal = denom;
        cache.count  = n;
        cache.values = ring.values;
    }

    if (cache.fillBrush) {
        cache.fillBrush->SetStartPoint(D2D1::Point2F(plotRect.left, yMin));
        cache.fillBrush->SetEndPoint(D2D1::Point2F(plotRect.left, plotRect.bottom - 1.0f));
        ui.rt->FillGeometry(cache.fillGeo, cache.fillBrush);
    } else {
        ui.brush->SetColor(fillColor);
        ui.rt->FillGeometry(cache.fillGeo, ui.brush);
    }
    ui.brush->SetColor(lineColor);
    ui.rt->DrawGeometry(cache.lineGeo, ui.brush, 2.0f, roundStroke_);

    // Crisp highlighted current-value endpoint dot (soft outer halo ring + white cutout + core dot)
    const D2D1_POINT_2F tip = D2D1::Point2F(cache.lastX, cache.lastY);
    ui.brush->SetColor(Theme::WithAlpha(lineColor, 0.18f));
    ui.rt->FillEllipse(D2D1::Ellipse(tip, 6.2f, 6.2f), ui.brush);
    ui.brush->SetColor(Theme::WithAlpha(lineColor, 0.38f));
    ui.rt->DrawEllipse(D2D1::Ellipse(tip, 6.2f, 6.2f), ui.brush, 1.0f);
    ui.brush->SetColor(kCardGradTop);
    ui.rt->FillEllipse(D2D1::Ellipse(tip, 3.8f, 3.8f), ui.brush);
    ui.brush->SetColor(lineColor);
    ui.rt->FillEllipse(D2D1::Ellipse(tip, 2.5f, 2.5f), ui.brush);
}

void HomeView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt) return;
    EnsureCachedResources(ui);
    const LayoutMetrics m = ComputeLayout(bounds);

    RenderHeader(ui, m);
    RenderTier1Kpis(ui, m);
    RenderTier2StatusCard(ui, m);
    RenderTier2DrivesCard(ui, m);
    RenderTier2PowerCard(ui, m);
    RenderTier3Strip(ui, m);
}

void HomeView::RenderHeader(const UiResources& ui, const LayoutMetrics& m) const {
    draw::DrawTextEllipsis(
        ui, L"Trang chủ", fontPageTitle_,
        D2D1::RectF(m.headerRect.left, m.headerRect.top, m.headerRect.left + 220.0f, m.headerRect.bottom),
        kTextMain, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    // Subtle CPU / device subtitle next to title
    std::wstring sub = snap_.cpuName.empty() ? L"Tổng quan hiệu năng & trạng thái hệ thống" : snap_.cpuName;
    draw::DrawTextEllipsis(
        ui, sub, fontSmall_,
        D2D1::RectF(m.headerRect.left + 124.0f, m.headerRect.top + 2.0f, m.liveToggleRect.left - 14.0f, m.headerRect.bottom),
        kTextMuted, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    // Live telemetry toggle pill
    const bool hov = (hover_.kind == HitKind::LiveTogglePill);
    draw::FillRoundRect(ui, m.liveToggleRect, 13.0f,
                        liveEnabled_ ? (hov ? kSoftIceHover : kSoftIceBg) : (hov ? Theme::HexColor(0xF1F5F9) : kCardGradTop));
    draw::DrawRoundRect(ui, m.liveToggleRect, 13.0f,
                        liveEnabled_ ? kSoftIceBorder : kCardBorder, 1.0f);
    const float cy = (m.liveToggleRect.top + m.liveToggleRect.bottom) * 0.5f;
    ui.brush->SetColor(liveEnabled_ ? kOkGreen : kTextMuted);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(m.liveToggleRect.left + 14.0f, cy), 3.6f, 3.6f), ui.brush);
    draw::DrawTextEllipsis(
        ui, liveEnabled_ ? L"Đo trực tiếp" : L"Đang tạm dừng", fontMicro_,
        D2D1::RectF(m.liveToggleRect.left + 24.0f, m.liveToggleRect.top, m.liveToggleRect.right - 8.0f, m.liveToggleRect.bottom),
        liveEnabled_ ? kAccentBlue : kTextMuted, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
}

void HomeView::RenderTier1Kpis(const UiResources& ui, const LayoutMetrics& m) const {
    const double freeRamGB = (ramTotalGB_ > ramUsedGB_) ? (ramTotalGB_ - ramUsedGB_) : 0.0;
    const float ramPct = (ramTotalGB_ > 0.1)
        ? (std::clamp)(static_cast<float>(ramUsedGB_ * 100.0 / ramTotalGB_), 0.0f, 100.0f)
        : 0.0f;

    struct KpiDef {
        std::wstring_view label;
        std::wstring      value;
        std::wstring      sub;
        D2D1_COLOR_F      color;
        float             maxVal;
    };

    const bool ramHighWarn = (ramTotalGB_ > 0.1 && ramPct >= 85.0f);
    const D2D1_COLOR_F ramAccent = ramHighWarn ? Theme::STATUS_WARN : kAccentRoyal;
    const bool hasCpuReading = latestSample_.cpuValid || (rings_[0].count > 0);
    const float displayCpuPct = latestSample_.cpuValid ? latestSample_.cpuPct : rings_[0].current;
    const std::array<KpiDef, 4> kpis = {{
        {
            L"CPU",
            hasCpuReading ? (std::to_wstring(static_cast<int>(std::lround((std::clamp)(displayCpuPct, 0.0f, 100.0f)))) + L"%") : L"--%",
            FormatGhz(latestSample_.cpuFreqGHz),
            kAccentBlue,
            100.0f
        },
        {
            L"GPU",
            std::to_wstring(static_cast<int>(std::lround(latestSample_.gpuPct))) + L"%",
            snap_.gpuName.empty() ? L"Đồ họa tích hợp / rời" : snap_.gpuName,
            kAccentCyan,
            100.0f
        },
        {
            L"RAM",
            (ramTotalGB_ > 0.1) ? (std::to_wstring(static_cast<int>(std::lround(ramPct))) + L"%") : L"--%",
            (ramTotalGB_ > 0.1) ? (L"Trống " + FormatGBVal(freeRamGB)) : L"-- GB",
            ramAccent,
            100.0f
        },
        {
            L"Mạng",
            (latestSample_.pingMs >= 0) ? (std::to_wstring(latestSample_.pingMs) + L" ms") : L"-- ms",
            (latestSample_.pingMs >= 0 && latestSample_.pingMs < 40) ? L"Ổn định" : L"Độ trễ ICMP",
            kAccentSky,
            120.0f
        }
    }};

    for (int i = 0; i < 4; ++i) {
        const auto& r = m.kpiCards[static_cast<size_t>(i)];
        const bool hov = (hover_.kind == HitKind::KpiCard && hover_.index == i);
        const bool sel = (static_cast<int>(selectedMetric_) == i);
        const bool isRamWarn = (i == 2 && ramHighWarn);
        DrawAeroCard(ui, r, kCardRadius);
        if (isRamWarn) {
            draw::DrawRoundRect(ui, r, kCardRadius, Theme::WithAlpha(Theme::STATUS_WARN, sel || hov ? 0.85f : 0.50f), sel ? 1.5f : 1.25f);
        } else if (sel || hov) {
            const D2D1_COLOR_F bc = sel
                ? Theme::WithAlpha(kpis[static_cast<size_t>(i)].color, hov ? 0.65f : 0.42f)
                : kSoftIceBorder;
            draw::DrawRoundRect(ui, r, kCardRadius, bc, sel ? 1.35f : 1.25f);
        }

        // Vector icon box + label
        const D2D1_COLOR_F ic = kpis[static_cast<size_t>(i)].color;
        const D2D1_RECT_F iconPill = D2D1::RectF(r.left + 14.0f, r.top + 11.0f, r.left + 34.0f, r.top + 31.0f);
        draw::FillRoundRect(ui, iconPill, 6.0f, isRamWarn ? Theme::STATUS_WARN_BG : Theme::WithAlpha(ic, 0.12f));
        DrawKpiVectorIcon(ui, i, (iconPill.left + iconPill.right) * 0.5f, (iconPill.top + iconPill.bottom) * 0.5f, ic, roundStroke_);

        draw::DrawTextEllipsis(
            ui, kpis[static_cast<size_t>(i)].label, fontKpiLabel_,
            D2D1::RectF(iconPill.right + 8.0f, r.top + 11.0f, r.right - 14.0f, r.top + 31.0f),
            isRamWarn ? Theme::STATUS_WARN : (sel ? kTextMain : kTextSub),
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        draw::DrawTextEllipsis(
            ui, kpis[static_cast<size_t>(i)].value, fontKpiVal_,
            D2D1::RectF(r.left + 15.0f, r.top + 33.0f, r.left + 116.0f, r.top + 63.0f),
            isRamWarn ? Theme::STATUS_WARN : kTextMain,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        // Soft sub-info chip on right of value
        const std::wstring& subStr = kpis[static_cast<size_t>(i)].sub;
        const float chipMaxW = (std::max)(66.0f, (r.right - 14.0f) - (r.left + 108.0f));
        const float chipW = (std::min)(chipMaxW, (std::max)(58.0f, draw::MeasureTextWidth(ui, subStr, fontMicro_, chipMaxW) + 14.0f));
        const D2D1_RECT_F chipR = D2D1::RectF(r.right - 14.0f - chipW, r.top + 38.0f, r.right - 14.0f, r.top + 58.0f);
        draw::DrawPastelBadge(ui, chipR, subStr,
                              isRamWarn ? Theme::STATUS_WARN_BG : Theme::BG_CARD_TINT,
                              isRamWarn ? Theme::WithAlpha(Theme::STATUS_WARN, 0.32f) : Theme::BORDER_DEFAULT,
                              isRamWarn ? Theme::STATUS_WARN : kTextSub, 9.5f);

        const D2D1_RECT_F plot = D2D1::RectF(r.left + 15.0f, r.top + 67.0f, r.right - 15.0f, r.bottom - 12.0f);
        DrawSparkline(ui, static_cast<int>(i), plot, rings_[static_cast<size_t>(i)], kpis[static_cast<size_t>(i)].maxVal,
                      ic, Theme::WithAlpha(ic, 0.14f));
    }
}

void HomeView::RenderTier2StatusCard(const UiResources& ui, const LayoutMetrics& m) const {
    DrawAeroCard(ui, m.statusCard, kCardRadius);
    draw::DrawTextEllipsis(
        ui, L"Tình trạng máy", fontCardTitle_,
        D2D1::RectF(m.statusCard.left + 16.0f, m.statusCard.top + 13.0f, m.statusCard.right - 16.0f, m.statusCard.top + 36.0f),
        kTextMain, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    ui.brush->SetColor(Theme::DIVIDER_SOFT);
    ui.rt->DrawLine(D2D1::Point2F(m.statusCard.left + 16.0f, m.statusCard.top + 41.5f),
                    D2D1::Point2F(m.statusCard.right - 16.0f, m.statusCard.top + 41.5f), ui.brush, 1.0f);

    struct StatusRow {
        std::wstring_view label;
        std::wstring      value;
        D2D1_COLOR_F      valCol;
    };

    const std::wstring osVal = osNameDisplay_.empty()
        ? (snap_.windowsVersionLabel.empty() ? L"Windows" : snap_.windowsVersionLabel)
        : osNameDisplay_;
    const std::wstring tweakVal = std::to_wstring(enabledTweaks_) + L" / " + std::to_wstring(totalTweaks_);
    const std::wstring restoreVal = std::to_wstring(restorePointCount_) + L" mốc";
    const std::array<StatusRow, 4> rows = {{
        {L"Hệ điều hành",     osVal,               kTextMain},
        {L"Số mục đã tối ưu", tweakVal,            kAccentBlue},
        {L"Điểm khôi phục",   restoreVal,          restorePointCount_ > 0 ? kOkGreen : kWarnAmber},
        {L"Lịch hẹn tắt",     shutdownShortLabel_, shutdownActive_ ? kAccentCyan : kTextMuted}
    }};

    for (int i = 0; i < 4; ++i) {
        const auto& rr = m.statusRows[static_cast<size_t>(i)];
        const bool clickable = (i == 2 || i == 3);
        const bool hov = clickable && ((i == 2 && hover_.kind == HitKind::StatusRestoreRow) || (i == 3 && hover_.kind == HitKind::StatusShutdownRow));
        if (hov) {
            draw::FillRoundRect(ui, D2D1::RectF(rr.left - 6.0f, rr.top, rr.right + 6.0f, rr.bottom), 8.0f, kSoftIceBg);
        }
        const float rcy = (rr.top + rr.bottom) * 0.5f;
        const float dotY = (i == 1) ? (rcy - 4.0f) : rcy;
        draw::FillCircle(ui, rr.left + 4.5f, dotY, 3.2f, rows[static_cast<size_t>(i)].valCol);

        draw::DrawTextEllipsis(
            ui, rows[static_cast<size_t>(i)].label, fontBody_,
            D2D1::RectF(rr.left + 14.0f, rr.top, rr.left + 142.0f, (i == 1) ? (rr.bottom - 9.0f) : rr.bottom),
            kTextSub, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        draw::DrawTextEllipsis(
            ui, rows[static_cast<size_t>(i)].value, fontBodySemi_,
            D2D1::RectF(rr.left + 134.0f, rr.top, rr.right, (i == 1) ? (rr.bottom - 9.0f) : rr.bottom),
            rows[static_cast<size_t>(i)].valCol, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        if (i == 1 && totalTweaks_ > 0) {
            const float ratio = (std::clamp)(static_cast<float>(enabledTweaks_) / static_cast<float>(totalTweaks_), 0.0f, 1.0f);
            const D2D1_RECT_F tr = D2D1::RectF(rr.left + 14.0f, rr.bottom - 9.0f, rr.right, rr.bottom - 4.0f);
            draw::FillRoundRect(ui, tr, 2.5f, kTrackBg);
            if (ratio > 0.01f) {
                const float fw = (std::max)(6.0f, (tr.right - tr.left) * ratio);
                draw::FillRoundRect(ui, D2D1::RectF(tr.left, tr.top, tr.left + fw, tr.bottom), 2.5f, kAccentBlue);
            }
        }
        if (i < 3) {
            ui.brush->SetColor(Theme::DIVIDER_SOFT);
            ui.rt->DrawLine(D2D1::Point2F(rr.left, rr.bottom), D2D1::Point2F(rr.right, rr.bottom), ui.brush, 1.0f);
        }
    }

    // Primary button: Mở Tối ưu hóa →
    const bool hov = (hover_.kind == HitKind::OpenTweaksBtn);
    const bool prs = (pressed_.kind == HitKind::OpenTweaksBtn);
    DrawPrimaryGradBtn(ui, m.openTweaksBtn, 10.0f, hov, prs);
    draw::DrawTextEllipsis(
        ui, L"Mở Tối ưu hóa  →", fontBodySemi_, m.openTweaksBtn,
        Theme::HexColor(0xFFFFFF), DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
}

void HomeView::RenderTier2DrivesCard(const UiResources& ui, const LayoutMetrics& m) const {
    DrawAeroCard(ui, m.drivesCard, kCardRadius);
    draw::DrawTextEllipsis(
        ui, L"Ổ đĩa", fontCardTitle_,
        D2D1::RectF(m.drivesCard.left + 16.0f, m.drivesCard.top + 13.0f, m.drivesCard.right - 108.0f, m.drivesCard.top + 36.0f),
        kTextMain, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    ui.brush->SetColor(Theme::DIVIDER_SOFT);
    ui.rt->DrawLine(D2D1::Point2F(m.drivesCard.left + 16.0f, m.drivesCard.top + 41.5f),
                    D2D1::Point2F(m.drivesCard.right - 16.0f, m.drivesCard.top + 41.5f), ui.brush, 1.0f);

    const bool pHov = (hover_.kind == HitKind::OpenPartitionsLink);
    if (pHov) {
        draw::FillRoundRect(ui, m.openPartitionsLink, 7.0f, kSoftIceBg);
    }
    draw::DrawTextEllipsis(
        ui, L"Phân vùng →", fontSmall_,
        D2D1::RectF(m.openPartitionsLink.left + 4.0f, m.openPartitionsLink.top, m.openPartitionsLink.right - 4.0f, m.openPartitionsLink.bottom),
        pHov ? kAccentBlue : kTextMuted, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    for (int i = 0; i < m.driveRowCount; ++i) {
        const auto& info = driveRows_[static_cast<size_t>(i)];
        const auto& rr   = m.driveRows[static_cast<size_t>(i)];
        const auto& btn  = m.driveCleanBtns[static_cast<size_t>(i)];
        const bool selected = (towupper(info.letter) == towupper(selectedDrive_));
        const bool rowHov   = (hover_.kind == HitKind::DriveRow && hover_.index == i);

        draw::FillRoundRect(ui, rr, 10.0f, selected ? kSoftIceBg : (rowHov ? Theme::HexColor(0xF8FBFF) : Theme::HexColor(0xF6FAFE)));
        draw::DrawRoundRect(ui, rr, 10.0f, selected ? kSoftIceBorder : Theme::WithAlpha(kCardBorder, 0.85f), 1.0f);

        DrawDriveMiniIcon(ui, rr.left + 20.0f, rr.top + 21.0f, selected ? kAccentBlue : kTextSub, roundStroke_);
        std::wstring title = std::wstring(1, info.letter) + L":";
        std::wstring freeTxt = FormatGB(info.freeBytes) + L" trống";
        draw::DrawTextEllipsis(
            ui, title, fontBodySemi_,
            D2D1::RectF(rr.left + 32.0f, rr.top + 10.0f, rr.left + 56.0f, rr.top + 32.0f),
            kTextMain, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        draw::DrawTextEllipsis(
            ui, freeTxt, fontSmall_,
            D2D1::RectF(rr.left + 54.0f, rr.top + 11.0f, btn.left - 10.0f, rr.top + 32.0f),
            kTextSub, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        // 6px thin progress bar
        const float barY = rr.bottom - 26.0f;
        const D2D1_RECT_F track = D2D1::RectF(rr.left + 12.0f, barY, btn.left - 12.0f, barY + 6.0f);
        draw::FillRoundRect(ui, track, 3.0f, kTrackBg);
        const float fillW = (track.right - track.left) * (static_cast<float>(info.usedPct) / 100.0f);
        if (fillW > 2.0f) {
            D2D1_COLOR_F bc = kAccentBlue;
            if (info.usedPct >= 90) bc = kCritRed;
            else if (info.usedPct >= 80) bc = kWarnAmber;
            draw::FillRoundRect(ui, D2D1::RectF(track.left, track.top, track.left + fillW, track.bottom), 3.0f, bc);
        }
        std::wstring meta = std::to_wstring(info.usedPct) + L"% đã dùng • Tổng " + FormatGB(info.totalBytes);
        draw::DrawTextEllipsis(
            ui, meta, fontMicro_,
            D2D1::RectF(rr.left + 12.0f, barY + 8.0f, btn.left - 12.0f, rr.bottom - 2.0f),
            kTextMuted, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        // Small "Dọn rác" button on right of each row
        const bool bHov = (hover_.kind == HitKind::DriveCleanBtn && hover_.index == i);
        draw::FillRoundRect(ui, btn, 7.0f, bHov ? kAccentBlue : kCardGradTop);
        draw::DrawRoundRect(ui, btn, 7.0f, bHov ? kAccentBlue : kSoftIceBorder, 1.0f);
        draw::DrawTextEllipsis(
            ui, L"Dọn rác", fontMicro_, btn,
            bHov ? Theme::HexColor(0xFFFFFF) : kAccentBlue, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }
}

void HomeView::RenderTier2PowerCard(const UiResources& ui, const LayoutMetrics& m) const {
    DrawAeroCard(ui, m.powerCard, kCardRadius);
    draw::DrawTextEllipsis(
        ui, L"Chế độ điện năng", fontCardTitle_,
        D2D1::RectF(m.powerCard.left + 16.0f, m.powerCard.top + 13.0f, m.powerCard.right - 16.0f, m.powerCard.top + 36.0f),
        kTextMain, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    ui.brush->SetColor(Theme::DIVIDER_SOFT);
    ui.rt->DrawLine(D2D1::Point2F(m.powerCard.left + 16.0f, m.powerCard.top + 41.5f),
                    D2D1::Point2F(m.powerCard.right - 16.0f, m.powerCard.top + 41.5f), ui.brush, 1.0f);

    const int activeIdx = static_cast<int>(powerState_.activePreset);
    for (int i = 0; i < 4; ++i) {
        const auto& rr = m.powerRows[static_cast<size_t>(i)];
        const bool isActive = (activeIdx == i);
        const bool hov = (hover_.kind == HitKind::PowerPlanRow && hover_.index == i);

        draw::FillRoundRect(ui, rr, 10.0f, isActive ? kSoftIceBg : (hov ? Theme::HexColor(0xF6FAFE) : kCardGradTop));
        draw::DrawRoundRect(ui, rr, 10.0f, isActive ? kAccentBlue : Theme::WithAlpha(kCardBorder, 0.90f), isActive ? 1.55f : 1.0f);

        if (isActive) {
            ui.brush->SetColor(kAccentBlue);
            ui.rt->FillRoundedRectangle(D2D1::RoundedRect(
                D2D1::RectF(rr.left + 3.5f, rr.top + 9.0f, rr.left + 7.0f, rr.bottom - 9.0f), 1.75f, 1.75f), ui.brush);
        }

        // Radio circle on left (crisp filled dot when active)
        const float rcx = rr.left + 21.0f;
        const float rcy = (rr.top + rr.bottom) * 0.5f;
        ui.brush->SetColor(isActive ? kAccentBlue : Theme::HexColor(0x94A3B8));
        ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(rcx, rcy), 7.5f, 7.5f), ui.brush, isActive ? 2.0f : 1.3f);
        if (isActive) {
            ui.brush->SetColor(kAccentBlue);
            ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(rcx, rcy), 4.0f, 4.0f), ui.brush);
        }

        draw::DrawTextEllipsis(
            ui, kPowerPlanLabels[static_cast<size_t>(i)], fontBodySemi_,
            D2D1::RectF(rr.left + 38.0f, rr.top + 5.0f, rr.right - 12.0f, rcy + 1.5f),
            isActive ? kAccentBlue : kTextMain, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        draw::DrawTextEllipsis(
            ui, kPowerPlanSubs[static_cast<size_t>(i)], fontMicro_,
            D2D1::RectF(rr.left + 38.0f, rcy - 1.0f, rr.right - 12.0f, rr.bottom - 5.0f),
            kTextMuted, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }
}

void HomeView::RenderTier3Strip(const UiResources& ui, const LayoutMetrics& m) const {
    // Left card: 4 Quick Actions on 1 single horizontal row
    DrawAeroCard(ui, m.tier3LeftCard, kCardRadius);
    for (int i = 0; i < 4; ++i) {
        const auto& btn = m.quickBtns[static_cast<size_t>(i)];
        const bool hov = (hover_.kind == HitKind::QuickActionBtn && hover_.index == i);
        const bool prs = (pressed_.kind == HitKind::QuickActionBtn && pressed_.index == i);
        draw::FillRoundRect(ui, btn, 9.0f, prs ? kSoftIceHover : (hov ? kSoftIceBg : Theme::HexColor(0xF6FAFE)));
        draw::DrawRoundRect(ui, btn, 9.0f, hov ? kSoftIceBorder : Theme::WithAlpha(kCardBorder, 0.90f), 1.0f);
        const float cy = (btn.top + btn.bottom) * 0.5f;
        DrawMiniVectorIcon(ui, i, btn.left + 20.0f, cy, 7.5f, hov ? kAccentBlue : kTextSub, roundStroke_);
        draw::DrawTextEllipsis(
            ui, kQuickActionLabels[static_cast<size_t>(i)], fontBodySemi_,
            D2D1::RectF(btn.left + 34.0f, btn.top, btn.right - 8.0f, btn.bottom),
            hov ? kAccentBlue : kTextMain, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }

    // Right compact strip: [Logo] Sora Utility v3.3 | [Icon] Kiểm tra mới | [Clyde] Discord | [Shield] Điều khoản
    DrawAeroCard(ui, m.tier3RightCard, kCardRadius);
    const float stripCy = (m.tier3RightCard.top + m.tier3RightCard.bottom) * 0.5f;
    const float logoLeft = m.tier3RightCard.left + 12.0f;
    BrandAssets::DrawLogo(ui, D2D1::RectF(logoLeft, stripCy - 10.0f, logoLeft + 20.0f, stripCy + 10.0f), 5.0f);
    draw::DrawTextEllipsis(
        ui, L"Sora Utility v3.3", fontBodySemi_,
        D2D1::RectF(logoLeft + 26.0f, m.tier3RightCard.top, m.linkUpdate.left - 4.0f, m.tier3RightCard.bottom),
        kTextMain, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    D2D1_MATRIX_3X2_F savedTransform = D2D1::Matrix3x2F::Identity();
    ui.rt->GetTransform(&savedTransform);

    auto drawUpdateIcon = [&](float cx, float cy, const D2D1_COLOR_F& col) {
        if (!ui.rt || !ui.brush) return;
        ui.brush->SetColor(col);
        if (geoFooterUpdate_) {
            ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * savedTransform);
            ui.rt->DrawGeometry(geoFooterUpdate_, ui.brush, 1.45f, roundStroke_);
            ui.rt->SetTransform(savedTransform);
        }
        // Arrowhead on top-right end of circular arc
        ui.rt->DrawLine(D2D1::Point2F(cx + 2.3f, cy - 6.6f), D2D1::Point2F(cx + 3.0f, cy - 4.0f), ui.brush, 1.45f, roundStroke_);
        ui.rt->DrawLine(D2D1::Point2F(cx + 5.2f, cy - 4.4f), D2D1::Point2F(cx + 3.0f, cy - 4.0f), ui.brush, 1.45f, roundStroke_);
    };

    auto drawDiscordClyde = [&](float cx, float cy, const D2D1_COLOR_F& col) {
        if (!ui.rt || !ui.brush) return;
        ui.brush->SetColor(col);
        if (geoFooterDiscord_) {
            ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * savedTransform);
            ui.rt->FillGeometry(geoFooterDiscord_, ui.brush);
            ui.rt->SetTransform(savedTransform);
        }
        // Cutout white eyes
        ui.brush->SetColor(Theme::HexColor(0xFFFFFF));
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 2.6f, cy + 0.3f), 1.45f, 1.75f), ui.brush);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 2.6f, cy + 0.3f), 1.45f, 1.75f), ui.brush);
    };

    auto drawLegalShield = [&](float cx, float cy, const D2D1_COLOR_F& col) {
        if (!ui.rt || !ui.brush) return;
        ui.brush->SetColor(col);
        if (geoFooterLegal_) {
            ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * savedTransform);
            ui.rt->DrawGeometry(geoFooterLegal_, ui.brush, 1.3f, roundStroke_);
            ui.rt->SetTransform(savedTransform);
        }
        // Subtle horizontal document lines inside shield
        ui.rt->DrawLine(D2D1::Point2F(cx - 2.3f, cy - 1.2f), D2D1::Point2F(cx + 2.3f, cy - 1.2f), ui.brush, 1.15f, roundStroke_);
        ui.rt->DrawLine(D2D1::Point2F(cx - 1.8f, cy + 1.4f), D2D1::Point2F(cx + 1.8f, cy + 1.4f), ui.brush, 1.15f, roundStroke_);
    };

    // Subtle vertical dividers between right-strip items
    ui.brush->SetColor(Theme::WithAlpha(kCardBorder, 0.90f));
    ui.rt->DrawLine(D2D1::Point2F(m.linkUpdate.left - 2.0f, stripCy - 8.0f), D2D1::Point2F(m.linkUpdate.left - 2.0f, stripCy + 8.0f), ui.brush, 1.0f);
    ui.rt->DrawLine(D2D1::Point2F(m.linkDiscord.left - 2.0f, stripCy - 8.0f), D2D1::Point2F(m.linkDiscord.left - 2.0f, stripCy + 8.0f), ui.brush, 1.0f);
    ui.rt->DrawLine(D2D1::Point2F(m.linkLegal.left - 2.0f, stripCy - 8.0f), D2D1::Point2F(m.linkLegal.left - 2.0f, stripCy + 8.0f), ui.brush, 1.0f);

    // 1. Kiểm tra mới
    {
        const bool hov = (hover_.kind == HitKind::LinkUpdate);
        if (hov) draw::FillRoundRect(ui, m.linkUpdate, 7.0f, kSoftIceBg);
        const D2D1_COLOR_F col = hov ? Theme::HexColor(0x1D4ED8) : kAccentBlue;
        drawUpdateIcon(m.linkUpdate.left + 13.0f, stripCy, col);
        draw::DrawTextEllipsis(
            ui, L"Kiểm tra mới", fontMicro_,
            D2D1::RectF(m.linkUpdate.left + 25.0f, m.linkUpdate.top, m.linkUpdate.right - 4.0f, m.linkUpdate.bottom),
            col, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }
    // 2. Discord
    {
        const bool hov = (hover_.kind == HitKind::LinkDiscord);
        if (hov) draw::FillRoundRect(ui, m.linkDiscord, 7.0f, Theme::HexColor(0xEEF2FF));
        const D2D1_COLOR_F iconCol = hov ? Theme::HexColor(0x4752C4) : Theme::HexColor(0x5865F2);
        drawDiscordClyde(m.linkDiscord.left + 14.0f, stripCy, iconCol);
        draw::DrawTextEllipsis(
            ui, L"Discord", fontMicro_,
            D2D1::RectF(m.linkDiscord.left + 28.0f, m.linkDiscord.top, m.linkDiscord.right - 4.0f, m.linkDiscord.bottom),
            hov ? Theme::HexColor(0x4752C4) : kTextSub, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }
    // 3. Điều khoản
    {
        const bool hov = (hover_.kind == HitKind::LinkLegal);
        if (hov) draw::FillRoundRect(ui, m.linkLegal, 7.0f, kSoftIceBg);
        const D2D1_COLOR_F col = hov ? kAccentBlue : kTextSub;
        drawLegalShield(m.linkLegal.left + 13.0f, stripCy, col);
        draw::DrawTextEllipsis(
            ui, L"Điều khoản", fontMicro_,
            D2D1::RectF(m.linkLegal.left + 25.0f, m.linkLegal.top, m.linkLegal.right - 4.0f, m.linkLegal.bottom),
            col, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }
}

bool HomeView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitResult next = HitTest(x, y, m);
    if (next != hover_) {
        hover_ = next;
        return true;
    }
    return false;
}

bool HomeView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitResult hit = HitTest(x, y, m);
    pressed_ = hit;
    hover_   = hit;
    return hit.kind != HitKind::None;
}

bool HomeView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitResult hit = HitTest(x, y, m);
    const HitResult prevPressed = pressed_;
    pressed_ = {};
    hover_   = hit;

    if (hit.kind == HitKind::None || hit != prevPressed) {
        return prevPressed.kind != HitKind::None;
    }

    switch (hit.kind) {
        case HitKind::LiveTogglePill:
            liveEnabled_ = !liveEnabled_;
            if (cbs_.onToggleLive) cbs_.onToggleLive(liveEnabled_);
            return true;
        case HitKind::KpiCard:
            selectedMetric_ = static_cast<HomeMetricKind>((std::clamp)(hit.index, 0, 3));
            if (cbs_.onSelectMetric) cbs_.onSelectMetric(selectedMetric_);
            return true;
        case HitKind::OpenTweaksBtn:
            if (cbs_.onOpenTweaks) cbs_.onOpenTweaks();
            return true;
        case HitKind::StatusRestoreRow:
            if (cbs_.onOpenSettings) cbs_.onOpenSettings();
            return true;
        case HitKind::StatusShutdownRow:
            if (cbs_.onOpenShutdown) cbs_.onOpenShutdown();
            return true;
        case HitKind::OpenPartitionsLink:
            if (cbs_.onOpenPartitions) cbs_.onOpenPartitions();
            return true;
        case HitKind::DriveRow:
            if (hit.index >= 0 && hit.index < static_cast<int>(driveRows_.size())) {
                selectedDrive_ = driveRows_[static_cast<size_t>(hit.index)].letter;
                if (cbs_.onSelectDrive) cbs_.onSelectDrive(selectedDrive_);
            }
            return true;
        case HitKind::DriveCleanBtn:
            if (hit.index >= 0 && hit.index < static_cast<int>(driveRows_.size())) {
                selectedDrive_ = driveRows_[static_cast<size_t>(hit.index)].letter;
                if (cbs_.onSelectDrive) cbs_.onSelectDrive(selectedDrive_);
            }
            if (cbs_.onCleanJunk) cbs_.onCleanJunk();
            return true;
        case HitKind::PowerPlanRow:
            if (hit.index >= 0 && hit.index < 4 && cbs_.onSelectPowerPlan) {
                cbs_.onSelectPowerPlan(static_cast<PowerPlanPreset>(hit.index));
            }
            return true;
        case HitKind::QuickActionBtn:
            if (hit.index == 0 && cbs_.onCleanJunk) cbs_.onCleanJunk();
            else if (hit.index == 1 && cbs_.onFlushDns) cbs_.onFlushDns();
            else if (hit.index == 2 && cbs_.onRestartExplorer) cbs_.onRestartExplorer();
            else if (hit.index == 3 && cbs_.onTrimRam) cbs_.onTrimRam();
            return true;
        case HitKind::LinkUpdate:
            if (cbs_.onCheckUpdates) cbs_.onCheckUpdates();
            return true;
        case HitKind::LinkDiscord:
            if (cbs_.onOpenDiscord) cbs_.onOpenDiscord();
            return true;
        case HitKind::LinkLegal:
            if (cbs_.onOpenLegal) cbs_.onOpenLegal();
            return true;
        default:
            break;
    }
    return false;
}

} // namespace volt
