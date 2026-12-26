#include "views/EmulatorView.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include "ui/IconRenderer.h"

namespace volt {
namespace {

constexpr float kHeaderHeight = 48.0f;
constexpr float kTopCardHeight = 176.0f;
constexpr float kCardPadX = 18.0f;
constexpr float kCardPadY = 16.0f;
constexpr float kTopRowDividerOffsetY = 50.0f;
constexpr float kTopBtnRadius = 9.0f;
constexpr float kMgmtTopBarH = 50.0f;
constexpr float kSubFilterBarH = 40.0f;
constexpr float kAppRowH = 62.0f;
constexpr float kSvcGroupRowH = 62.0f;
constexpr float kSvcChildRowH = 52.0f;
constexpr float kSvcAdvRowH = 62.0f;

constexpr float kViewportBottomMargin = 100.0f; // >= 100px clearance above 8-tab raised Floating Bottom Dock
constexpr float kListBottomScrollPad = 32.0f;   // Inner bottom scroll padding above 24px fade mask
constexpr float kBottomFadeHeight = 24.0f;
constexpr float kScrollbarLaneW = 12.0f;
constexpr float kScrollbarWidth = 5.0f;
constexpr float kScrollbarWidthHover = 7.0f;
constexpr float kDeepSectionHeaderH = 34.0f;
constexpr float kDeepCardH = 98.0f;
constexpr float kDeepCardColGap = 12.0f;
constexpr float kDeepCardRowGap = 10.0f;
constexpr float kDeepGridPadX = 16.0f;

constexpr size_t kMaxSearchLen = 64u;
constexpr size_t kMaxPortLen = 5u;

struct PillSpec {
    std::wstring_view label;
    float width;
};

constexpr std::array<PillSpec, 5> kAppFilterPills = {{
    {L"Tất cả",           64.0f},
    {L"Quảng cáo và rác", 128.0f},
    {L"Dịch vụ Google",   114.0f},
    {L"Hệ thống",         82.0f},
    {L"Đã tắt",           66.0f}
}};

constexpr std::array<PillSpec, 2> kSvcFilterPills = {{
    {L"Theo ứng dụng",  112.0f},
    {L"Tất cả dịch vụ", 112.0f}
}};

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

float EaseOutCubic(float t) noexcept {
    const float u = 1.0f - (std::clamp)(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = ::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return std::wstring(utf8.begin(), utf8.end());
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    ::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

std::wstring ToLowerVi(std::wstring s) {
    if (!s.empty()) {
        ::CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
    }
    return s;
}

int ParsePortText(const std::wstring& s) noexcept {
    if (s.empty()) {
        return 5555;
    }
    int val = 0;
    for (wchar_t ch : s) {
        if (ch < L'0' || ch > L'9') {
            return 5555;
        }
        val = val * 10 + static_cast<int>(ch - L'0');
        if (val > 65535) {
            return 65535;
        }
    }
    return (val >= 1024 && val <= 65535) ? val : 5555;
}

std::string ServiceKey(const std::string& pkg, const std::string& fullClass) {
    return pkg + "/" + fullClass;
}

std::string GroupKey(const std::string& pkg) {
    return "group:" + pkg;
}

void DrawCloseGlyph(const UiResources& ui, float cx, float cy, const D2D1_COLOR_F& color) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);
    ui.rt->DrawLine(D2D1::Point2F(cx - 3.2f, cy - 3.2f), D2D1::Point2F(cx + 3.2f, cy + 3.2f), ui.brush, 1.4f);
    ui.rt->DrawLine(D2D1::Point2F(cx + 3.2f, cy - 3.2f), D2D1::Point2F(cx - 3.2f, cy + 3.2f), ui.brush, 1.4f);
}

void DrawSoftDangerButton(const UiResources& ui,
                          const D2D1_RECT_F& rect,
                          std::wstring_view text,
                          bool hovered,
                          bool pressed,
                          bool disabled,
                          float radius = 8.0f) noexcept {
    if (disabled) {
        draw::FillRoundRect(ui, rect, radius, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextClipped(
            ui, text, ui.fontSmall, rect, Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        return;
    }
    const D2D1_COLOR_F bg = pressed
        ? Theme::DANGER_BTN_BG
        : (hovered ? Theme::DANGER_BTN_BG : Theme::BTN_DANGER_SOFT_BG);
    const D2D1_COLOR_F bd = (hovered || pressed)
        ? Theme::DANGER_BTN_BORDER
        : Theme::BTN_DANGER_SOFT_BORDER;
    draw::FillRoundRect(ui, rect, radius, bg);
    draw::DrawRoundRect(ui, rect, radius, bd, 1.0f);
    draw::DrawTextClipped(
        ui, text, ui.fontSmall, rect, Theme::DANGER_BTN_TEXT,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void DrawSoftOkButton(const UiResources& ui,
                      const D2D1_RECT_F& rect,
                      std::wstring_view text,
                      bool hovered,
                      bool pressed,
                      bool disabled,
                      float radius = 8.0f) noexcept {
    if (disabled) {
        draw::FillRoundRect(ui, rect, radius, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextClipped(
            ui, text, ui.fontSmall, rect, Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        return;
    }
    const D2D1_COLOR_F bg = (hovered || pressed)
        ? Theme::LerpColor(Theme::STATUS_OK_BG, Theme::BTN_OK_BORDER, pressed ? 0.45f : 0.25f)
        : Theme::STATUS_OK_BG;
    draw::FillRoundRect(ui, rect, radius, bg);
    draw::DrawRoundRect(ui, rect, radius, Theme::BTN_OK_BORDER, 1.0f);
    draw::DrawTextClipped(
        ui, text, ui.fontSmall, rect, Theme::STATUS_OK,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

bool IsPackageSensitiveWarning(const AndroidPackageEntry& entry) noexcept {
    return entry.tier == AndroidPkgTier::CoreLocked ||
           EmulatorSafetyGuard::IsEmulatorBootProtected(entry.pkg);
}

bool IsServiceGroupSensitiveWarning(const AndroidServiceGroup& grp) noexcept {
    return grp.forceStopBlocked ||
           grp.disableGroupBlocked ||
           EmulatorSafetyGuard::IsEmulatorBootProtected(grp.packageName);
}

bool IsServiceItemSensitiveWarning(const AndroidServiceEntry& svc) noexcept {
    return svc.coreProtected ||
           EmulatorSafetyGuard::IsEmulatorBootProtected(svc.packageName);
}

// Shared row button geometry helpers (ensuring HitTest and Render match 100%)
// ALL rows are actionable (ZERO dead hard-locked pills!).
struct AppRowButtons {
    D2D1_RECT_F btnDisable{};
    D2D1_RECT_F btnUninstall{};
    D2D1_RECT_F btnEnable{};
    float leftEdge = 0.0f;
};

AppRowButtons ComputeAppRowButtons(const D2D1_RECT_F& rowR, const AndroidPackageEntry& entry) noexcept {
    AppRowButtons b{};
    const float cy = (rowR.top + rowR.bottom) * 0.5f;
    const float btnH = 30.0f;
    const float top = cy - btnH * 0.5f;
    const float bot = cy + btnH * 0.5f;
    const float right = rowR.right - 16.0f;

    if (!entry.enabled || entry.uninstalledForUser) {
        const float w = 78.0f;
        b.btnEnable = D2D1::RectF(right - w, top, right, bot);
        b.leftEdge = b.btnEnable.left - 12.0f;
    } else {
        const float uninstallW = 54.0f;
        const float disableW = 58.0f;
        const float gap = 8.0f;
        b.btnUninstall = D2D1::RectF(right - uninstallW, top, right, bot);
        b.btnDisable = D2D1::RectF(b.btnUninstall.left - gap - disableW, top, b.btnUninstall.left - gap, bot);
        b.leftEdge = b.btnDisable.left - 12.0f;
    }
    return b;
}

struct SvcGroupButtons {
    D2D1_RECT_F btnStop{};
    D2D1_RECT_F btnDisable{};
    D2D1_RECT_F btnChevron{};
    float leftEdge = 0.0f;
};

SvcGroupButtons ComputeSvcGroupButtons(const D2D1_RECT_F& rowR) noexcept {
    SvcGroupButtons b{};
    const float cy = (rowR.top + rowR.bottom) * 0.5f;
    const float btnH = 30.0f;
    const float top = cy - btnH * 0.5f;
    const float bot = cy + btnH * 0.5f;
    const float right = rowR.right - 16.0f;
    const float gap = 6.0f;

    b.btnChevron = D2D1::RectF(right - 30.0f, top, right, bot);
    b.btnDisable = D2D1::RectF(b.btnChevron.left - gap - 56.0f, top, b.btnChevron.left - gap, bot);
    b.btnStop = D2D1::RectF(b.btnDisable.left - gap - 62.0f, top, b.btnDisable.left - gap, bot);
    b.leftEdge = b.btnStop.left - 12.0f;
    return b;
}

struct SvcItemButtons {
    D2D1_RECT_F btnStop{};
    D2D1_RECT_F btnDisable{};
    D2D1_RECT_F btnEnable{};
    float leftEdge = 0.0f;
};

SvcItemButtons ComputeSvcItemButtons(const D2D1_RECT_F& rowR,
                                     const AndroidServiceEntry& svc,
                                     bool compactChild) noexcept {
    SvcItemButtons b{};
    const float cy = (rowR.top + rowR.bottom) * 0.5f;
    const float btnH = compactChild ? 28.0f : 30.0f;
    const float top = cy - btnH * 0.5f;
    const float bot = cy + btnH * 0.5f;
    const float right = rowR.right - 16.0f;

    if (svc.disabled) {
        const float w = compactChild ? 74.0f : 78.0f;
        b.btnEnable = D2D1::RectF(right - w, top, right, bot);
        b.leftEdge = b.btnEnable.left - 12.0f;
    } else {
        const float disableW = compactChild ? 52.0f : 56.0f;
        const float stopW = compactChild ? 58.0f : 62.0f;
        const float gap = 6.0f;
        b.btnDisable = D2D1::RectF(right - disableW, top, right, bot);
        b.btnStop = D2D1::RectF(b.btnDisable.left - gap - stopW, top, b.btnDisable.left - gap, bot);
        b.leftEdge = b.btnStop.left - 12.0f;
    }
    return b;
}

float MeasureBadgeWidth(const UiResources& ui, std::wstring_view text, float padX = 14.0f) noexcept {
    const float w = draw::MeasureTextWidth(ui, text, ui.fontBadge, 260.0f);
    if (w <= 0.0f) {
        return static_cast<float>(text.size()) * 6.2f + padX;
    }
    return w + padX;
}

ID2D1LinearGradientBrush* CreateVerticalLinearBrush(ID2D1RenderTarget* rt,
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

void ReleaseLinearBrush(ID2D1LinearGradientBrush*& br) noexcept {
    if (br) {
        br->Release();
        br = nullptr;
    }
}

void FillRoundRectCached(const UiResources& ui,
                         ID2D1LinearGradientBrush* br,
                         const D2D1_RECT_F& rect,
                         float radius,
                         const D2D1_COLOR_F& fallbackCol,
                         float extraOpacity = 1.0f) noexcept {
    if (!ui.rt || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float op = (std::clamp)(ui.contentAlpha * extraOpacity, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }
    if (br) {
        br->SetStartPoint(D2D1::Point2F(rect.left, rect.top));
        br->SetEndPoint(D2D1::Point2F(rect.left, rect.bottom));
        br->SetOpacity(op);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), br);
    } else {
        draw::FillRoundRect(ui, rect, radius, Theme::WithAlpha(fallbackCol, fallbackCol.a * extraOpacity));
    }
}

void DrawViewportStatusMessage(const UiResources& ui,
                               const D2D1_RECT_F& viewport,
                               std::wstring_view message) noexcept {
    const float vpW = (std::max)(120.0f, viewport.right - viewport.left);
    const float vpH = (std::max)(80.0f, viewport.bottom - viewport.top);
    const float boxW = (std::min)(540.0f, (std::max)(240.0f, vpW - 48.0f));
    const float boxH = 72.0f;
    const float bx = viewport.left + (vpW - boxW) * 0.5f;
    const float by = viewport.top + (std::max)(24.0f, (vpH - boxH) * 0.35f);
    const D2D1_RECT_F textR = D2D1::RectF(bx + 20.0f, by + 10.0f, bx + boxW - 20.0f, by + boxH - 10.0f);
    draw::DrawTextClipped(
        ui,
        message,
        ui.fontBody,
        textR,
        Theme::TEXT_MUTED,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        true);
}

} // namespace

EmulatorView::EmulatorView() {
    discovery_.profiles[0].brand = EmulatorBrand::BlueStacks5;
    discovery_.profiles[0].displayName = EmulatorBrandDisplayName(EmulatorBrand::BlueStacks5);
    discovery_.profiles[0].defaultPort = 5555;
    discovery_.profiles[1].brand = EmulatorBrand::MsiAppPlayer;
    discovery_.profiles[1].displayName = EmulatorBrandDisplayName(EmulatorBrand::MsiAppPlayer);
    discovery_.profiles[1].defaultPort = 5555;
}

EmulatorView::~EmulatorView() {
    ReleaseCachedBrushes();
}

void EmulatorView::SetDiscovery(const EmulatorDiscovery& discovery) {
    discovery_ = discovery;
    selectedBrand_ = discovery.preferredBrand;
    SyncPortFromProfile();
}

void EmulatorView::UpdateProfile(const EmulatorProfile& profile) {
    const int idx = (profile.brand == EmulatorBrand::MsiAppPlayer) ? 1 : 0;
    discovery_.profiles[idx] = profile;
    if (profile.brand == selectedBrand_) {
        SyncPortFromProfile();
    }
}

void EmulatorView::SetPort(int port) {
    const int clamped = (port >= 1024 && port <= 65535) ? port : 5555;
    portText_ = std::to_wstring(clamped);
}

void EmulatorView::SetCheckingConnection() {
    connState_ = EmuConnectionState::Checking;
    adbConnected_ = false;
    statusNote_ = L"Đang kết nối...";
    searchFocused_ = false;
    brandDropdownOpen_ = false;
    mgmtFadeAnimating_ = false;
    mgmtFadeElapsed_ = 0.0f;
    mgmtFadeAlpha_ = 1.0f;
    scroll_.ResetToTop();
    draggingScrollbar_ = false;
    hoveredListRow_ = -1;
    hover_ = {};
    pressed_ = {};
    if (hasLastBounds_) {
        SyncMaxScroll(lastBounds_);
    }
}

void EmulatorView::SetDisconnected(const std::wstring& note) {
    connState_ = EmuConnectionState::Disconnected;
    adbConnected_ = false;
    hasRoot_ = false;
    statusNote_ = note;
    scan_ = {};
    scan_.packages.clear();
    scan_.packages.shrink_to_fit();
    scan_.services.clear();
    scan_.services.shrink_to_fit();
    scan_.serviceGroups.clear();
    scan_.serviceGroups.shrink_to_fit();
    pkgLowerNames_.clear();
    pkgLowerNames_.shrink_to_fit();
    pkgLowerIds_.clear();
    pkgLowerIds_.shrink_to_fit();
    filteredAppIndices_.clear();
    filteredAppIndices_.shrink_to_fit();
    svcLowerShort_.clear();
    svcLowerShort_.shrink_to_fit();
    svcLowerFull_.clear();
    svcLowerFull_.shrink_to_fit();
    svcLowerApp_.clear();
    svcLowerApp_.shrink_to_fit();
    svcLowerPkg_.clear();
    svcLowerPkg_.shrink_to_fit();
    filteredAdvSvcIndices_.clear();
    filteredAdvSvcIndices_.shrink_to_fit();
    expandedServiceGroups_.clear();
    basicSvcRows_.clear();
    basicSvcRows_.shrink_to_fit();
    basicSvcTotalHeight_ = 0.0f;
    searchQuery_.clear();
    searchFocused_ = false;
    activeMgmtTab_ = 0;
    appFilterIdx_ = 0;
    svcFilterIdx_ = 0;
    mgmtFadeAnimating_ = false;
    mgmtFadeElapsed_ = 0.0f;
    mgmtFadeAlpha_ = 1.0f;
    scroll_.ResetToTop();
    draggingScrollbar_ = false;
    hoveredListRow_ = -1;
    hover_ = {};
    pressed_ = {};
    if (hasLastBounds_) {
        SyncMaxScroll(lastBounds_);
    }
}

void EmulatorView::ApplyDeepScanResult(const EmulatorDeepScanResult& scan) {
    const bool wasConnected = (connState_ == EmuConnectionState::Connected);
    if (!scan.ok || !scan.connected) {
        if (!scan.deepTweaks.empty()) {
            deepTweaks_ = scan.deepTweaks;
        }
        SetDisconnected(scan.detail);
        return;
    }

    scan_ = scan;
    connState_ = EmuConnectionState::Connected;
    adbConnected_ = true;
    hasRoot_ = scan.deviceProfile.hasRoot;
    if (!scan.deepTweaks.empty()) {
        deepTweaks_ = scan.deepTweaks;
    }
    selectedBrand_ = scan.brand;
    if (!scan.instanceId.empty()) {
        selectedInstanceId_ = scan.instanceId;
    }
    if (scan.port >= 1024 && scan.port <= 65535) {
        portText_ = std::to_wstring(scan.port);
    }
    statusNote_.clear();

    if (!wasConnected) {
        activeMgmtTab_ = 0;
        mgmtFadeElapsed_ = 0.0f;
        mgmtFadeAlpha_ = 0.0f;
        mgmtFadeAnimating_ = true;
        scroll_.ResetToTop();
    } else {
        mgmtFadeAlpha_ = 1.0f;
        mgmtFadeAnimating_ = false;
    }

    RebuildCaches();
    RecountStats();
    RebuildActiveList();
    if (hasLastBounds_) {
        SyncMaxScroll(lastBounds_);
    }
}

void EmulatorView::SetDeepTweaks(std::vector<EmulatorDeepTweakItem> tweaks,
                                 bool adbConnected,
                                 bool hasRoot) {
    deepTweaks_ = std::move(tweaks);
    adbConnected_ = adbConnected;
    hasRoot_ = hasRoot;
    if (hasLastBounds_) {
        SyncMaxScroll(lastBounds_);
    }
}

void EmulatorView::ShowForceRestartConfirmModal(const std::wstring& hdPlayerPath,
                                                const std::wstring& detailMsg) {
    pendingRestartExePath_ = hdPlayerPath;
    pendingRestartDetail_ = detailMsg;
    brandDropdownOpen_ = false;
    portFocused_ = false;
    searchFocused_ = false;
    activeModal_ = ModalKind::ConfirmForceRestartHung;
}

void EmulatorView::SetActiveMgmtTab(int idx) {
    const int clamped = (std::clamp)(idx, 0, 2);
    if (activeMgmtTab_ != clamped) {
        activeMgmtTab_ = clamped;
        searchFocused_ = false;
        scroll_.ResetToTop();
        RebuildActiveList();
        if (hasLastBounds_) {
            SyncMaxScroll(lastBounds_);
        }
        if (activeMgmtTab_ == 2 && !confLoaded_ && !busy_ && onReadConf_) {
            onReadConf_(selectedBrand_, GetSelectedInstanceId());
        }
    }
}

bool EmulatorView::IsModalOpen() const noexcept {
    return activeModal_ != ModalKind::None || brandDropdownOpen_;
}

void EmulatorView::UpdatePackageState(const std::string& pkg, bool enabled, bool uninstalledForUser) {
    for (auto& entry : scan_.packages) {
        if (entry.pkg == pkg) {
            entry.enabled = enabled;
            entry.uninstalledForUser = uninstalledForUser;
            break;
        }
    }
    RecountStats();
    RebuildFilteredApps();
    if (hasLastBounds_) {
        SyncMaxScroll(lastBounds_);
    }
}

void EmulatorView::UpdatePackageEnabled(const std::string& pkg, bool enabled) {
    UpdatePackageState(pkg, enabled, false);
}

void EmulatorView::UpdateServiceState(const std::string& pkg,
                                      const std::string& fullClass,
                                      bool running,
                                      bool disabled) {
    for (auto& svc : scan_.services) {
        if (svc.packageName == pkg && svc.fullClassName == fullClass) {
            svc.running = running;
            svc.disabled = disabled;
        }
    }
    for (auto& grp : scan_.serviceGroups) {
        if (grp.packageName != pkg) {
            continue;
        }
        int runCnt = 0;
        for (auto& svc : grp.services) {
            if (svc.fullClassName == fullClass) {
                svc.running = running;
                svc.disabled = disabled;
            }
            if (svc.running) {
                ++runCnt;
            }
        }
        grp.runningCount = runCnt;
    }
    RebuildFilteredServices();
    if (hasLastBounds_) {
        SyncMaxScroll(lastBounds_);
    }
}

void EmulatorView::SetPendingItems(const std::unordered_set<std::string>& pendingKeys) {
    pendingItems_ = pendingKeys;
}

void EmulatorView::SetPendingPackages(const std::unordered_set<std::string>& pendingPkgs) {
    pendingItems_ = pendingPkgs;
}

void EmulatorView::SetBusy(bool busy, const std::wstring& statusText) {
    busy_ = busy;
    busyText_ = statusText;
    if (busy_) {
        pressed_ = {};
        brandDropdownOpen_ = false;
        activeModal_ = ModalKind::None;
    }
}

EmulatorBrand EmulatorView::GetSelectedBrand() const noexcept {
    return selectedBrand_;
}

std::wstring EmulatorView::GetSelectedInstanceId() const {
    if (!selectedInstanceId_.empty()) {
        return selectedInstanceId_;
    }
    if (const EmulatorInstanceInfo* inst = CurrentInstance()) {
        return inst->id;
    }
    return L"Pie64";
}

int EmulatorView::GetPort() const noexcept {
    return ParsePortText(portText_);
}

bool EmulatorView::IsConnected() const noexcept {
    return connState_ == EmuConnectionState::Connected;
}

const std::vector<AndroidPackageEntry>& EmulatorView::GetScannedPackages() const noexcept {
    return scan_.packages;
}

const std::vector<AndroidServiceEntry>& EmulatorView::GetScannedServices() const noexcept {
    return scan_.services;
}

void EmulatorView::SetOnScanPort(std::function<void(EmulatorBrand, const std::wstring&)> cb) {
    onScanPort_ = std::move(cb);
}

void EmulatorView::SetOnConnectAndScan(std::function<void(EmulatorBrand, const std::wstring&, int)> cb) {
    onConnectAndScan_ = std::move(cb);
}

void EmulatorView::SetOnDisconnect(std::function<void(EmulatorBrand, int)> cb) {
    onDisconnect_ = std::move(cb);
}

void EmulatorView::SetOnBrandChanged(std::function<void(EmulatorBrand)> cb) {
    onBrandChanged_ = std::move(cb);
}

void EmulatorView::SetOnAutoOptimize(
    std::function<void(EmulatorBrand,
                       const std::wstring&,
                       int,
                       std::vector<AndroidPackageEntry>,
                       std::vector<AndroidServiceEntry>)> cb) {
    onAutoOptimize_ = std::move(cb);
}

void EmulatorView::SetOnRestoreOriginals(std::function<void(EmulatorBrand, const std::wstring&, int)> cb) {
    onRestoreOriginals_ = std::move(cb);
}

void EmulatorView::SetOnFixStartup(std::function<void(EmulatorBrand, const std::wstring&, int)> cb) {
    onFixStartup_ = std::move(cb);
}

void EmulatorView::SetOnPurgeAndroidRam(std::function<void(EmulatorBrand, const std::wstring&, int)> cb) {
    onPurgeAndroidRam_ = std::move(cb);
}

void EmulatorView::SetOnTogglePackage(
    std::function<void(EmulatorBrand,
                       const std::wstring&,
                       int,
                       const std::string&,
                       const std::wstring&,
                       bool,
                       bool)> cb) {
    onTogglePackage_ = std::move(cb);
}

void EmulatorView::SetOnUninstallPackage(
    std::function<void(EmulatorBrand,
                       const std::wstring&,
                       int,
                       const std::string&,
                       const std::wstring&,
                       bool,
                       bool)> cb) {
    onUninstallPackage_ = std::move(cb);
}

void EmulatorView::SetOnStopService(
    std::function<void(EmulatorBrand,
                       const std::wstring&,
                       int,
                       const std::string&,
                       const std::string&,
                       const std::wstring&,
                       bool)> cb) {
    onStopService_ = std::move(cb);
}

void EmulatorView::SetOnToggleService(
    std::function<void(EmulatorBrand,
                       const std::wstring&,
                       int,
                       const std::string&,
                       const std::string&,
                       const std::wstring&,
                       bool,
                       bool)> cb) {
    onToggleService_ = std::move(cb);
}

void EmulatorView::SetOnStopServiceGroup(
    std::function<void(EmulatorBrand,
                       const std::wstring&,
                       int,
                       const std::string&,
                       const std::wstring&,
                       std::vector<AndroidServiceEntry>,
                       bool)> cb) {
    onStopServiceGroup_ = std::move(cb);
}

void EmulatorView::SetOnDisableServiceGroup(
    std::function<void(EmulatorBrand,
                       const std::wstring&,
                       int,
                       const std::string&,
                       const std::wstring&,
                       std::vector<AndroidServiceEntry>,
                       bool)> cb) {
    onDisableServiceGroup_ = std::move(cb);
}

void EmulatorView::SetOnToggleDeepTweak(
    std::function<void(EmulatorBrand,
                       const std::wstring&,
                       int,
                       const std::string&,
                       const std::wstring&,
                       bool)> cb) {
    onToggleDeepTweak_ = std::move(cb);
}

void EmulatorView::SetOnConfirmForceRestart(
    std::function<void(EmulatorBrand, const std::wstring&)> cb) {
    onConfirmForceRestart_ = std::move(cb);
}

void EmulatorView::SetOnRunRecommended(
    std::function<void(EmulatorBrand, const std::wstring&, int, std::vector<AndroidPackageEntry>)> cb) {
    onRunRecommended_ = std::move(cb);
}
void EmulatorView::SetOnRestoreRecommended(
    std::function<void(EmulatorBrand, const std::wstring&, int)> cb) {
    onRestoreRecommended_ = std::move(cb);
}
void EmulatorView::SetOnSetPointerSpeed(
    std::function<void(EmulatorBrand, const std::wstring&, int, int)> cb) {
    onSetPointerSpeed_ = std::move(cb);
}
void EmulatorView::SetOnSetResDpiPreset(
    std::function<void(EmulatorBrand, const std::wstring&, int, const std::wstring&, int)> cb) {
    onSetResDpiPreset_ = std::move(cb);
}
void EmulatorView::SetOnRunMaintenance(
    std::function<void(EmulatorBrand, const std::wstring&, int, bool)> cb) {
    onRunMaintenance_ = std::move(cb);
}
void EmulatorView::SetOnSetStrictBgCap(
    std::function<void(EmulatorBrand, const std::wstring&, int, int)> cb) {
    onSetStrictBgCap_ = std::move(cb);
}
void EmulatorView::SetOnReadConf(
    std::function<void(EmulatorBrand, const std::wstring&)> cb) {
    onReadConf_ = std::move(cb);
}
void EmulatorView::SetOnApplyConf(
    std::function<void(EmulatorBrand, const std::wstring&, bool, int, int, int, bool)> cb) {
    onApplyConf_ = std::move(cb);
}
void EmulatorView::SetOnRestoreConfOrig(
    std::function<void(EmulatorBrand, const std::wstring&)> cb) {
    onRestoreConfOrig_ = std::move(cb);
}
void EmulatorView::SetBlueStacksConfSettings(const BlueStacksConfSettings& s) {
    confState_ = s;
    confLoaded_ = true;
}

bool EmulatorView::IsDeepTweakToggleable(const EmulatorDeepTweakItem& item) const noexcept {
    if (busy_ || IsItemPending("deep:" + item.id) || IsItemPending(item.id)) {
        return false;
    }
    if (!item.supportedOnDevice) {
        return false;
    }
    if (item.layer != EmuTweakLayer::WindowsHost && !adbConnected_) {
        return false;
    }
    if (item.requiresRoot && !hasRoot_) {
        return false;
    }
    return true;
}

const EmulatorProfile& EmulatorView::CurrentProfile() const noexcept {
    const int idx = (selectedBrand_ == EmulatorBrand::MsiAppPlayer) ? 1 : 0;
    return discovery_.profiles[idx];
}

const EmulatorInstanceInfo* EmulatorView::CurrentInstance() const noexcept {
    const EmulatorProfile& prof = CurrentProfile();
    if (prof.instances.empty()) {
        return nullptr;
    }
    for (const auto& inst : prof.instances) {
        if (!selectedInstanceId_.empty() && inst.id == selectedInstanceId_) {
            return &inst;
        }
    }
    return &prof.instances.front();
}

void EmulatorView::SyncPortFromProfile() {
    const EmulatorProfile& prof = CurrentProfile();
    if (!prof.instances.empty()) {
        selectedInstanceId_ = prof.instances.front().id;
        const int p = prof.instances.front().adbPort;
        portText_ = std::to_wstring((p >= 1024 && p <= 65535) ? p : 5555);
    } else {
        selectedInstanceId_ = L"Pie64";
        const int p = prof.defaultPort;
        portText_ = std::to_wstring((p >= 1024 && p <= 65535) ? p : 5555);
    }
}

void EmulatorView::RebuildCaches() {
    pkgLowerNames_.clear();
    pkgLowerIds_.clear();
    pkgLowerNames_.reserve(scan_.packages.size());
    pkgLowerIds_.reserve(scan_.packages.size());
    for (const auto& entry : scan_.packages) {
        pkgLowerNames_.push_back(ToLowerVi(entry.friendlyName));
        pkgLowerIds_.push_back(ToLowerVi(Utf8ToWide(entry.pkg)));
    }

    svcLowerShort_.clear();
    svcLowerFull_.clear();
    svcLowerApp_.clear();
    svcLowerPkg_.clear();
    svcLowerShort_.reserve(scan_.services.size());
    svcLowerFull_.reserve(scan_.services.size());
    svcLowerApp_.reserve(scan_.services.size());
    svcLowerPkg_.reserve(scan_.services.size());
    for (const auto& svc : scan_.services) {
        svcLowerShort_.push_back(ToLowerVi(Utf8ToWide(svc.shortName)));
        svcLowerFull_.push_back(ToLowerVi(Utf8ToWide(svc.fullClassName)));
        svcLowerApp_.push_back(ToLowerVi(svc.appDisplayName));
        svcLowerPkg_.push_back(ToLowerVi(Utf8ToWide(svc.packageName)));
    }
}

void EmulatorView::RecountStats() noexcept {
    int totalApps = 0;
    int safeBloatActive = 0;
    int googleCount = 0;
    int sysCount = 0;
    int userCount = 0;
    int disabledCount = 0;

    for (const auto& entry : scan_.packages) {
        ++totalApps;
        if (!entry.enabled || entry.uninstalledForUser) {
            ++disabledCount;
        }
        if (entry.category == AndroidAppCategory::AdBloat && entry.enabled && !entry.uninstalledForUser) {
            ++safeBloatActive;
        }
        if (entry.category == AndroidAppCategory::GoogleService) {
            ++googleCount;
        } else if (entry.category == AndroidAppCategory::System) {
            ++sysCount;
        } else if (entry.category == AndroidAppCategory::UserApp) {
            ++userCount;
        }
    }

    scan_.totalApps = totalApps;
    scan_.safeBloatActiveCount = safeBloatActive;
    scan_.googleAppsCount = googleCount;
    scan_.systemCount = sysCount;
    scan_.userAppCount = userCount;
    scan_.disabledCount = disabledCount;
    scan_.totalServices = static_cast<int>(scan_.services.size());
}

void EmulatorView::RebuildFilteredApps() {
    filteredAppIndices_.clear();
    filteredAppIndices_.reserve(scan_.packages.size());

    const std::wstring qLower = ToLowerVi(searchQuery_);
    const bool hasQuery = !qLower.empty();

    for (size_t i = 0; i < scan_.packages.size(); ++i) {
        const AndroidPackageEntry& entry = scan_.packages[i];
        bool matchFilter = true;
        switch (appFilterIdx_) {
            case 1: // Quảng cáo và rác
                matchFilter = (entry.category == AndroidAppCategory::AdBloat);
                break;
            case 2: // Dịch vụ Google
                matchFilter = (entry.category == AndroidAppCategory::GoogleService);
                break;
            case 3: // Hệ thống
                matchFilter = (entry.category == AndroidAppCategory::System);
                break;
            case 4: // Đã tắt
                matchFilter = (!entry.enabled || entry.uninstalledForUser);
                break;
            case 0: // Tất cả
            default:
                matchFilter = true;
                break;
        }
        if (!matchFilter) {
            continue;
        }
        if (hasQuery) {
            const bool matchName = (i < pkgLowerNames_.size()) &&
                (pkgLowerNames_[i].find(qLower) != std::wstring::npos);
            const bool matchId = (i < pkgLowerIds_.size()) &&
                (pkgLowerIds_[i].find(qLower) != std::wstring::npos);
            if (!matchName && !matchId) {
                continue;
            }
        }
        filteredAppIndices_.push_back(i);
    }
}

void EmulatorView::RebuildFilteredServices() {
    const std::wstring qLower = ToLowerVi(searchQuery_);
    const bool hasQuery = !qLower.empty();

    // 1. Flat Advanced list (Chuyên sâu)
    filteredAdvSvcIndices_.clear();
    filteredAdvSvcIndices_.reserve(scan_.services.size());
    for (size_t i = 0; i < scan_.services.size(); ++i) {
        if (hasQuery) {
            const bool m1 = (i < svcLowerShort_.size()) && (svcLowerShort_[i].find(qLower) != std::wstring::npos);
            const bool m2 = (i < svcLowerFull_.size()) && (svcLowerFull_[i].find(qLower) != std::wstring::npos);
            const bool m3 = (i < svcLowerApp_.size()) && (svcLowerApp_[i].find(qLower) != std::wstring::npos);
            const bool m4 = (i < svcLowerPkg_.size()) && (svcLowerPkg_[i].find(qLower) != std::wstring::npos);
            if (!m1 && !m2 && !m3 && !m4) {
                continue;
            }
        }
        filteredAdvSvcIndices_.push_back(i);
    }

    // 2. Grouped Basic list (Cơ bản)
    basicSvcRows_.clear();
    float curY = 0.0f;
    for (size_t gi = 0; gi < scan_.serviceGroups.size(); ++gi) {
        const AndroidServiceGroup& grp = scan_.serviceGroups[gi];
        bool groupMatch = !hasQuery;
        std::vector<size_t> matchedChildren;

        if (hasQuery) {
            const std::wstring gName = ToLowerVi(grp.appDisplayName);
            const std::wstring gPkg = ToLowerVi(Utf8ToWide(grp.packageName));
            if (gName.find(qLower) != std::wstring::npos || gPkg.find(qLower) != std::wstring::npos) {
                groupMatch = true;
            } else {
                for (size_t ci = 0; ci < grp.services.size(); ++ci) {
                    const std::wstring sShort = ToLowerVi(Utf8ToWide(grp.services[ci].shortName));
                    const std::wstring sFull = ToLowerVi(Utf8ToWide(grp.services[ci].fullClassName));
                    if (sShort.find(qLower) != std::wstring::npos || sFull.find(qLower) != std::wstring::npos) {
                        matchedChildren.push_back(ci);
                    }
                }
                if (!matchedChildren.empty()) {
                    groupMatch = true;
                }
            }
        }

        if (!groupMatch) {
            continue;
        }

        basicSvcRows_.push_back(BasicSvcDisplayRow{false, gi, 0u, curY, kSvcGroupRowH});
        curY += kSvcGroupRowH;

        const bool isExpanded = expandedServiceGroups_.find(grp.packageName) != expandedServiceGroups_.end();
        if (isExpanded) {
            for (size_t ci = 0; ci < grp.services.size(); ++ci) {
                basicSvcRows_.push_back(BasicSvcDisplayRow{true, gi, ci, curY, kSvcChildRowH});
                curY += kSvcChildRowH;
            }
        } else if (hasQuery && !matchedChildren.empty()) {
            for (size_t ci : matchedChildren) {
                basicSvcRows_.push_back(BasicSvcDisplayRow{true, gi, ci, curY, kSvcChildRowH});
                curY += kSvcChildRowH;
            }
        }
    }
    basicSvcTotalHeight_ = curY;
}

void EmulatorView::RebuildActiveList() {
    RebuildFilteredApps();
    RebuildFilteredServices();
}

bool EmulatorView::IsItemPending(const std::string& key) const noexcept {
    return pendingItems_.find(key) != pendingItems_.end();
}

EmulatorView::LayoutMetrics EmulatorView::ComputeLayout(const D2D1_RECT_F& bounds) const {
    LayoutMetrics m{};
    const float extraInsetX = (bounds.left < 10.0f)
                                  ? 22.0f
                                  : (std::max)(0.0f, 22.0f - bounds.left);
    const float x0 = bounds.left + extraInsetX;
    const float x1 = (std::max)(x0 + 480.0f, bounds.right - extraInsetX);
    const float y0 = bounds.top;
    const float width = (std::max)(0.0f, x1 - x0);

    // 1. Page Header + 4-Step Horizontal Stepper
    m.headerRect = D2D1::RectF(x0, y0, x1, y0 + kHeaderHeight);
    const float stepperTop = m.headerRect.bottom + 8.0f;
    m.stepperRect = D2D1::RectF(x0, stepperTop, x1, stepperTop + 42.0f);

    m.showMgmtCard = (connState_ == EmuConnectionState::Connected);
    const float btnGap = 8.0f;

    if (!m.showMgmtCard) {
        // --- DISCONNECTED / CHECKING: Centered 2-Column Layout (zero bottom tables!) ---
        const float bodyTop = m.stepperRect.bottom + 18.0f;
        const float bodyBot = bounds.bottom - kViewportBottomMargin - 14.0f;
        const float centerW = (std::min)(920.0f, width - 32.0f);
        const float cx = (x0 + x1) * 0.5f;
        const float lx0 = std::floor(cx - centerW * 0.5f);
        const float rx1 = lx0 + centerW;
        const float colGap = 18.0f;
        const float cardW = std::floor((centerW - colGap) * 0.5f);
        const float cardH = (std::clamp)(bodyBot - bodyTop, 300.0f, 368.0f);
        const float cardTop = bodyTop + (std::max)(0.0f, (bodyBot - bodyTop - cardH) * 0.40f);

        m.preConnLeftCard  = D2D1::RectF(lx0, cardTop, lx0 + cardW, cardTop + cardH);
        m.preConnRightCard = D2D1::RectF(m.preConnLeftCard.right + colGap, cardTop, rx1, cardTop + cardH);
        m.topCard = D2D1::RectF(lx0, cardTop, rx1, cardTop + cardH);

        // Left Card: 2 vertical brand selection cards (reusing brandPopupItems[0..1])
        const float lInL = m.preConnLeftCard.left + 20.0f;
        const float lInR = m.preConnLeftCard.right - 20.0f;
        const float bCardTop = m.preConnLeftCard.top + 56.0f;
        const float bCardH = 58.0f;
        const float bCardGap = 10.0f;
        for (int i = 0; i < kEmulatorBrandCount; ++i) {
            const float by = bCardTop + static_cast<float>(i) * (bCardH + bCardGap);
            m.brandPopupItems[i] = D2D1::RectF(lInL, by, lInR, by + bCardH);
        }

        // ADB Port + Quét cổng row
        const float portRowY = m.brandPopupItems[kEmulatorBrandCount - 1].bottom + 34.0f;
        const float ctrlH = 38.0f;
        const float scanW = 122.0f;
        m.scanPortBtn = D2D1::RectF(lInR - scanW, portRowY, lInR, portRowY + ctrlH);
        m.portBoxRect = D2D1::RectF(lInL, portRowY, m.scanPortBtn.left - 10.0f, portRowY + ctrlH);

        // Primary Connect button full width at bottom of left card
        const float connH = 42.0f;
        const float connTop = m.preConnLeftCard.bottom - 20.0f - connH;
        m.connectBtn = D2D1::RectF(lInL, connTop, lInR, connTop + connH);

        // Right Card: Hỗ trợ khởi động (3 short lines + Sửa lỗi khởi động (99%) + Khôi phục)
        const float rInL = m.preConnRightCard.left + 20.0f;
        const float rInR = m.preConnRightCard.right - 20.0f;
        const float rBtnH = 40.0f;
        m.restoreBtn    = D2D1::RectF(rInL, m.preConnRightCard.bottom - 20.0f - rBtnH, rInR, m.preConnRightCard.bottom - 20.0f);
        m.fixStartupBtn = D2D1::RectF(rInL, m.restoreBtn.top - 10.0f - rBtnH, rInR, m.restoreBtn.top - 10.0f);
    } else {
        // --- CONNECTED: Slim 1-Row Status Bar + Full 3-Tab Management Card ---
        const float cardTop = m.stepperRect.bottom + 10.0f;
        m.topCard = D2D1::RectF(x0, cardTop, x1, cardTop + 58.0f);

        const float ir = m.topCard.right - 14.0f;
        const float btnH = 34.0f;
        const float btnY = m.topCard.top + (58.0f - btnH) * 0.5f;
        const float discW = 104.0f;
        const float rescanW = 76.0f;
        const float autoW = 122.0f;
        const float fixW = 132.0f;
        const float restW = 84.0f;
        const float purgeW = 110.0f;

        m.disconnectBtn = D2D1::RectF(ir - discW, btnY, ir, btnY + btnH);
        m.connectBtn    = D2D1::RectF(m.disconnectBtn.left - btnGap - rescanW, btnY, m.disconnectBtn.left - btnGap, btnY + btnH);
        m.autoOptBtn    = D2D1::RectF(m.connectBtn.left - btnGap - autoW, btnY, m.connectBtn.left - btnGap, btnY + btnH);
        m.fixStartupBtn = D2D1::RectF(m.autoOptBtn.left - btnGap - fixW, btnY, m.autoOptBtn.left - btnGap, btnY + btnH);
        m.restoreBtn    = D2D1::RectF(m.fixStartupBtn.left - btnGap - restW, btnY, m.fixStartupBtn.left - btnGap, btnY + btnH);
        m.purgeRamBtn   = D2D1::RectF(m.restoreBtn.left - btnGap - purgeW, btnY, m.restoreBtn.left - btnGap, btnY + btnH);
    }

    // 3. 3-Segment Management Card (HIDDEN 100% until ADB Connected!)
    if (m.showMgmtCard) {
        const float mgmtTop = m.topCard.bottom + 12.0f;
        const float mgmtBottom = (std::max)(mgmtTop + 160.0f, bounds.bottom - kViewportBottomMargin);
        m.mgmtCard = D2D1::RectF(x0, mgmtTop, x1, mgmtBottom);

        // Card Top Bar (50px)
        m.mgmtTopBar = D2D1::RectF(m.mgmtCard.left, m.mgmtCard.top, m.mgmtCard.right, m.mgmtCard.top + kMgmtTopBarH);

        // 3-Segment Control on left (#EEF5FC, 11px radius, 3px pad)
        const float segH = 34.0f;
        const float segTop = m.mgmtTopBar.top + (kMgmtTopBarH - segH) * 0.5f;
        const float segPad = 3.0f;
        const float segAppsW = 132.0f;
        const float segSvcsW = 148.0f;
        const float segDeepW = 136.0f;
        const float segLeft = m.mgmtTopBar.left + 14.0f;

        m.segWrapRect = D2D1::RectF(
            segLeft,
            segTop,
            segLeft + segPad * 2.0f + segAppsW + segSvcsW + segDeepW + 4.0f,
            segTop + segH);
        m.segAppsRect = D2D1::RectF(
            m.segWrapRect.left + segPad,
            m.segWrapRect.top + segPad,
            m.segWrapRect.left + segPad + segAppsW,
            m.segWrapRect.bottom - segPad);
        m.segServicesRect = D2D1::RectF(
            m.segAppsRect.right + 2.0f,
            m.segWrapRect.top + segPad,
            m.segAppsRect.right + 2.0f + segSvcsW,
            m.segWrapRect.bottom - segPad);
        m.segDeepRect = D2D1::RectF(
            m.segServicesRect.right + 2.0f,
            m.segWrapRect.top + segPad,
            m.segWrapRect.right - segPad,
            m.segWrapRect.bottom - segPad);

        m.showSearchBox = (activeMgmtTab_ == 0 || activeMgmtTab_ == 1);
        m.showSubFilterBar = (activeMgmtTab_ == 0 || activeMgmtTab_ == 1);

        if (m.showSearchBox) {
            const float searchW = (std::min)(240.0f, (std::max)(140.0f, m.mgmtTopBar.right - m.segWrapRect.right - 28.0f));
            const float searchR = m.mgmtTopBar.right - 14.0f;
            m.searchRect = D2D1::RectF(searchR - searchW, segTop, searchR, segTop + segH);
            m.searchClearRect = D2D1::RectF(
                m.searchRect.right - 26.0f,
                m.searchRect.top + 5.0f,
                m.searchRect.right - 4.0f,
                m.searchRect.bottom - 5.0f);
        }

        float listTop = m.mgmtTopBar.bottom;
        if (m.showSubFilterBar) {
            m.subFilterBar = D2D1::RectF(
                m.mgmtCard.left,
                m.mgmtTopBar.bottom,
                m.mgmtCard.right,
                m.mgmtTopBar.bottom + kSubFilterBarH);

            const float pillH = 26.0f;
            const float pillTop = m.subFilterBar.top + (kSubFilterBarH - pillH) * 0.5f;
            float px = m.subFilterBar.left + 14.0f;
            if (activeMgmtTab_ == 0) {
                m.activeSubFilterCount = kAppFilterCount;
                for (int i = 0; i < kAppFilterCount; ++i) {
                    m.subFilterRects[i] = D2D1::RectF(px, pillTop, px + kAppFilterPills[i].width, pillTop + pillH);
                    px += kAppFilterPills[i].width + 6.0f;
                }
            } else {
                m.activeSubFilterCount = kSvcFilterCount;
                for (int i = 0; i < kSvcFilterCount; ++i) {
                    m.subFilterRects[i] = D2D1::RectF(px, pillTop, px + kSvcFilterPills[i].width, pillTop + pillH);
                    px += kSvcFilterPills[i].width + 6.0f;
                }
            }
            listTop = m.subFilterBar.bottom;
        }

        // Clipped List Viewport inside Management Card (stops cleanly above 8-tab BottomDock!)
        m.listViewport = D2D1::RectF(
            m.mgmtCard.left + 1.0f,
            listTop,
            (std::max)(m.mgmtCard.left + 40.0f, m.mgmtCard.right - kScrollbarLaneW),
            (std::max)(listTop + 60.0f, m.mgmtCard.bottom - 2.0f));

        float rawListH = 0.0f;
        if (activeMgmtTab_ == 2) {
            // 2-Column Deep Tweaks Grid Layout (Host Layer + Android Layer)
            const float vpW = (std::max)(260.0f, m.listViewport.right - m.listViewport.left);
            const float colW = (std::max)(120.0f, (vpW - kDeepGridPadX * 2.0f - kDeepCardColGap) * 0.5f);
            float curY = 12.0f;

            auto layoutSection = [&](EmuTweakLayer layer,
                                     const std::wstring& title,
                                     const std::wstring& badge,
                                     bool badgeOk) {
                std::vector<size_t> indices;
                for (size_t i = 0; i < deepTweaks_.size(); ++i) {
                    if (deepTweaks_[i].layer == layer) {
                        indices.push_back(i);
                    }
                }
                if (indices.empty()) {
                    return;
                }

                m.deepHeaders.push_back(DeepSectionHeader{title, badge, badgeOk, curY});
                curY += kDeepSectionHeaderH + 6.0f;

                for (size_t k = 0; k < indices.size(); ++k) {
                    const int col = static_cast<int>(k % 2u);
                    const size_t row = k / 2u;
                    const float cardL = m.listViewport.left + kDeepGridPadX +
                                        static_cast<float>(col) * (colW + kDeepCardColGap);
                    const float cardT = curY + static_cast<float>(row) * (kDeepCardH + kDeepCardRowGap);
                    const D2D1_RECT_F cardR = D2D1::RectF(cardL, cardT, cardL + colW, cardT + kDeepCardH);
                    const D2D1_RECT_F toggleR = D2D1::RectF(
                        cardR.right - 14.0f - 42.0f,
                        cardR.top + 13.0f,
                        cardR.right - 14.0f,
                        cardR.top + 13.0f + 22.0f);
                    m.deepCards.push_back(DeepCardPlacement{indices[k], cardR, toggleR});
                }

                const size_t numRows = (indices.size() + 1u) / 2u;
                curY += static_cast<float>(numRows) * kDeepCardH +
                        static_cast<float>((numRows > 0u) ? (numRows - 1u) : 0u) * kDeepCardRowGap + 16.0f;
            };

            layoutSection(
                EmuTweakLayer::WindowsHost,
                L"Tầng Windows Host (HD-Player.exe)",
                L"Áp dụng trực tiếp trên Windows",
                true);

            layoutSection(
                EmuTweakLayer::AndroidAdb,
                L"Tầng Android (ADB) — Khuyến nghị & Tùy chỉnh",
                adbConnected_ ? L"ADB Đã kết nối • Sao lưu gốc" : L"Cần kết nối ADB",
                adbConnected_);

            layoutSection(
                EmuTweakLayer::ManualDeep,
                L"Tự tắt / Tùy chỉnh sâu hơn (Sâu / Rủi ro — mặc định TẮT)",
                L"Người dùng tự bật",
                false);

            layoutSection(
                EmuTweakLayer::RootDeep,
                L"Siêu sâu Root (tự mở khóa khi có Root)",
                hasRoot_ ? L"Root sẵn sàng" : L"Cần Root",
                hasRoot_);

            m.deepPanelsTopY = curY;
            rawListH = curY + 332.0f;
        } else if (activeMgmtTab_ == 0) {
            rawListH = static_cast<float>(filteredAppIndices_.size()) * kAppRowH;
        } else if (svcFilterIdx_ == 0) {
            rawListH = basicSvcTotalHeight_;
        } else {
            rawListH = static_cast<float>(filteredAdvSvcIndices_.size()) * kSvcAdvRowH;
        }

        m.contentHeight = (rawListH > 0.0f) ? (rawListH + kListBottomScrollPad) : 90.0f;
        const float viewportH = m.listViewport.bottom - m.listViewport.top;
        m.maxScroll = (std::max)(0.0f, m.contentHeight - viewportH);

        // Slim 5px -> 7px Scrollbar inside Management Card right edge
        const float trackTop = m.listViewport.top + 6.0f;
        const float trackBottom = (std::max)(trackTop + 36.0f, m.listViewport.bottom - 8.0f);
        const float trackRight = m.mgmtCard.right - 4.0f;
        const float trackLeft = trackRight - kScrollbarWidth;
        m.scrollTrackRect = D2D1::RectF(trackLeft, trackTop, trackRight, trackBottom);

        if (m.maxScroll > 0.5f) {
            const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
            const float visibleRatio = (std::clamp)(viewportH / (std::max)(1.0f, m.contentHeight), 0.14f, 1.0f);
            const float thumbH = (std::max)(34.0f, trackH * visibleRatio);
            const float scrollRatio = (std::clamp)(scroll_.CurrentY() / m.maxScroll, 0.0f, 1.0f);
            const float thumbTop = m.scrollTrackRect.top + (trackH - thumbH) * scrollRatio;
            m.scrollThumbRect = D2D1::RectF(trackLeft, thumbTop, trackRight, thumbTop + thumbH);
        }
    }

    // 4. Centered 16px Confirmation Modal (dynamically centered in bounds)
    {
        const bool isRescue = (activeModal_ == ModalKind::ConfirmForceRestartHung);
        const float modalW = (std::min)(isRescue ? 476.0f : 452.0f, (std::max)(320.0f, width - 40.0f));
        const float modalH = isRescue ? 216.0f : 198.0f;
        const float mx = x0 + (width - modalW) * 0.5f;
        const float availH = (std::max)(modalH, (bounds.bottom - bounds.top) - 64.0f);
        const float my = bounds.top + (availH - modalH) * 0.5f;
        m.modalRect = D2D1::RectF(mx, my, mx + modalW, my + modalH);

        const float btnH = 36.0f;
        const float btnY = m.modalRect.bottom - 18.0f - btnH;
        const float confirmW = isRescue
                                   ? 156.0f
                                   : ((activeModal_ == ModalKind::ConfirmRestore ||
                                       activeModal_ == ModalKind::ConfirmSensitiveAction) ? 148.0f : 128.0f);
        const float cancelW = 92.0f;
        m.modalConfirmRect = D2D1::RectF(
            m.modalRect.right - 20.0f - confirmW,
            btnY,
            m.modalRect.right - 20.0f,
            btnY + btnH);
        m.modalCancelRect = D2D1::RectF(
            m.modalConfirmRect.left - 10.0f - cancelW,
            btnY,
            m.modalConfirmRect.left - 10.0f,
            btnY + btnH);
    }

    return m;
}

void EmulatorView::SyncMaxScroll(const D2D1_RECT_F& bounds) noexcept {
    const LayoutMetrics m = ComputeLayout(bounds);
    if (m.showMgmtCard) {
        scroll_.SetMaxScroll(m.maxScroll);
    } else {
        scroll_.SetMaxScroll(0.0f);
    }
}

void EmulatorView::EnsureCachedBrushes(ID2D1RenderTarget* rt) const noexcept {
    if (!rt || cachedBrushesReady_) {
        return;
    }
    brCardSurface_ = CreateVerticalLinearBrush(rt, Theme::BG_CARD_TOP, Theme::BG_CARD_BOTTOM);
    brPrimaryBtn_ = CreateVerticalLinearBrush(rt, Theme::BTN_PRIMARY_TOP, Theme::BTN_PRIMARY_BOTTOM);
    brPrimaryBtnHover_ = CreateVerticalLinearBrush(rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
    brPrimaryBtnPressed_ = CreateVerticalLinearBrush(rt, Theme::BTN_PRIMARY_PRESSED_TOP, Theme::BTN_PRIMARY_PRESSED_BOTTOM);
    brBottomFade_ = CreateVerticalLinearBrush(
        rt,
        Theme::WithAlpha(Theme::VIEWPORT_FADE_COLOR, 0.0f),
        Theme::WithAlpha(Theme::VIEWPORT_FADE_COLOR, 0.92f));
    cachedBrushesReady_ = true;
}

void EmulatorView::ReleaseCachedBrushes() noexcept {
    ReleaseLinearBrush(brCardSurface_);
    ReleaseLinearBrush(brPrimaryBtn_);
    ReleaseLinearBrush(brPrimaryBtnHover_);
    ReleaseLinearBrush(brPrimaryBtnPressed_);
    ReleaseLinearBrush(brBottomFade_);
    cachedBrushesReady_ = false;
}

int EmulatorView::HitTestListRow(float x, float y, const LayoutMetrics& m) const noexcept {
    if (!m.showMgmtCard || brandDropdownOpen_ || activeModal_ != ModalKind::None ||
        !draw::PointInRect(x, y, m.listViewport)) {
        return -1;
    }
    const float relY = (y - m.listViewport.top) + scroll_.CurrentY();
    if (relY < 0.0f) {
        return -1;
    }
    if (activeMgmtTab_ == 2) {
        for (size_t i = 0; i < m.deepCards.size(); ++i) {
            const D2D1_RECT_F& cr = m.deepCards[i].cardRect;
            if (x >= cr.left && x <= cr.right && relY >= cr.top && relY <= cr.bottom) {
                return static_cast<int>(m.deepCards[i].tweakIndex);
            }
        }
        return -1;
    }
    if (connState_ != EmuConnectionState::Connected) {
        return -1;
    }
    if (activeMgmtTab_ == 0) {
        const size_t pos = static_cast<size_t>(relY / kAppRowH);
        return (pos < filteredAppIndices_.size()) ? static_cast<int>(pos) : -1;
    }
    if (svcFilterIdx_ == 0) {
        for (size_t i = 0; i < basicSvcRows_.size(); ++i) {
            if (relY >= basicSvcRows_[i].yTop && relY < basicSvcRows_[i].yTop + basicSvcRows_[i].height) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }
    const size_t pos = static_cast<size_t>(relY / kSvcAdvRowH);
    return (pos < filteredAdvSvcIndices_.size()) ? static_cast<int>(pos) : -1;
}

EmulatorView::HitResult EmulatorView::HitTest(float x, float y, const LayoutMetrics& m) const {
    if (activeModal_ != ModalKind::None) {
        if (draw::PointInRect(x, y, m.modalConfirmRect)) {
            return {HitKind::ModalConfirm, 0};
        }
        if (draw::PointInRect(x, y, m.modalCancelRect)) {
            return {HitKind::ModalCancel, 0};
        }
        if (!draw::PointInRect(x, y, m.modalRect)) {
            return {HitKind::ModalBackdrop, 0};
        }
        return {};
    }

    if (brandDropdownOpen_) {
        for (int i = 0; i < kEmulatorBrandCount; ++i) {
            if (draw::PointInRect(x, y, m.brandPopupItems[i])) {
                return {HitKind::BrandPopupItem, i};
            }
        }
        if (draw::PointInRect(x, y, m.brandDropRect)) {
            return {HitKind::DropBrand, 0};
        }
        return {};
    }

    // Top Card controls
    if (!busy_) {
        if (!m.showMgmtCard) {
            for (int i = 0; i < kEmulatorBrandCount; ++i) {
                if (draw::PointInRect(x, y, m.brandPopupItems[i])) {
                    return {HitKind::BrandPopupItem, i};
                }
            }
            if (draw::PointInRect(x, y, m.portBoxRect)) {
                return {HitKind::PortInput, 0};
            }
            if (draw::PointInRect(x, y, m.scanPortBtn)) {
                return {HitKind::BtnScanPort, 0};
            }
        }
        if (connState_ == EmuConnectionState::Connected && draw::PointInRect(x, y, m.autoOptBtn)) {
            return {HitKind::BtnAutoOptimize, 0};
        }
        if (draw::PointInRect(x, y, m.restoreBtn)) {
            return {HitKind::BtnRestore, 0};
        }
        if (draw::PointInRect(x, y, m.purgeRamBtn)) {
            return {HitKind::BtnPurgeAndroidRam, 0};
        }
        if (draw::PointInRect(x, y, m.fixStartupBtn)) {
            return {HitKind::BtnFixStartup, 0};
        }
        if (connState_ != EmuConnectionState::Checking && draw::PointInRect(x, y, m.connectBtn)) {
            return {HitKind::BtnConnectOrRescan, 0};
        }
        if (connState_ == EmuConnectionState::Connected && draw::PointInRect(x, y, m.disconnectBtn)) {
            return {HitKind::BtnDisconnect, 0};
        }
    }

    if (!m.showMgmtCard) {
        return {};
    }

    // Management Card Top Bar (3 Segments: Ứng dụng | Dịch vụ nền | Tối ưu sâu)
    if (draw::PointInRect(x, y, m.segAppsRect)) {
        return {HitKind::SegApps, 0};
    }
    if (draw::PointInRect(x, y, m.segServicesRect)) {
        return {HitKind::SegServices, 1};
    }
    if (draw::PointInRect(x, y, m.segDeepRect)) {
        return {HitKind::SegDeepTweaks, 2};
    }
    if (m.showSearchBox) {
        if (!searchQuery_.empty() && draw::PointInRect(x, y, m.searchClearRect)) {
            return {HitKind::SearchClear, 0};
        }
        if (draw::PointInRect(x, y, m.searchRect)) {
            return {HitKind::SearchBox, 0};
        }
    }

    // Sub-Filter Bar
    if (m.showSubFilterBar) {
        for (int i = 0; i < m.activeSubFilterCount; ++i) {
            if (draw::PointInRect(x, y, m.subFilterRects[i])) {
                return {HitKind::SubFilterPill, i};
            }
        }
    }

    // Slim Scrollbar
    if (m.maxScroll > 0.5f) {
        const D2D1_RECT_F hitThumb = D2D1::RectF(
            m.scrollThumbRect.left - 4.0f,
            m.scrollThumbRect.top,
            m.scrollThumbRect.right + 4.0f,
            m.scrollThumbRect.bottom);
        if (draw::PointInRect(x, y, hitThumb)) {
            return {HitKind::ScrollbarThumb, 0};
        }
        const D2D1_RECT_F hitTrack = D2D1::RectF(
            m.scrollTrackRect.left - 4.0f,
            m.scrollTrackRect.top,
            m.scrollTrackRect.right + 4.0f,
            m.scrollTrackRect.bottom);
        if (draw::PointInRect(x, y, hitTrack)) {
            return {HitKind::ScrollbarTrack, 0};
        }
    }

    // Clipped List Viewport hit-testing
    if (!draw::PointInRect(x, y, m.listViewport)) {
        return {};
    }

    const float relY = (y - m.listViewport.top) + scroll_.CurrentY();
    if (relY < 0.0f) {
        return {};
    }

    // Tab 2: Chuyên sâu (2-Column VOLT Deep-Tweak Grid)
    if (activeMgmtTab_ == 2) {
        for (const auto& placement : m.deepCards) {
            const D2D1_RECT_F& cr = placement.cardRect;
            if (x >= cr.left && x <= cr.right && relY >= cr.top && relY <= cr.bottom) {
                if (placement.tweakIndex < deepTweaks_.size() &&
                    IsDeepTweakToggleable(deepTweaks_[placement.tweakIndex])) {
                    return {HitKind::DeepTweakCard, static_cast<int>(placement.tweakIndex)};
                }
                return {}; // Non-clickable when Cần Root / Cần kết nối ADB / busy
            }
        }
        if (!busy_) {
            for (auto it = deepPanelHits_.rbegin(); it != deepPanelHits_.rend(); ++it) {
                if (x >= it->rect.left && x <= it->rect.right && relY >= it->rect.top && relY <= it->rect.bottom) {
                    return {it->kind, it->index};
                }
            }
        }
        return {};
    }

    if (connState_ != EmuConnectionState::Connected) {
        return {};
    }

    if (activeMgmtTab_ == 0) {
        // Ứng dụng list (ALL rows actionable; sensitive items open confirmation modal!)
        const size_t pos = static_cast<size_t>(relY / kAppRowH);
        if (pos >= filteredAppIndices_.size()) {
            return {};
        }
        const float top = m.listViewport.top + static_cast<float>(pos) * kAppRowH - scroll_.CurrentY();
        const D2D1_RECT_F rowR = D2D1::RectF(m.listViewport.left, top, m.listViewport.right, top + kAppRowH);
        const AndroidPackageEntry& entry = scan_.packages[filteredAppIndices_[pos]];
        const AppRowButtons b = ComputeAppRowButtons(rowR, entry);
        if (busy_ || IsItemPending(entry.pkg)) {
            return {};
        }
        if (!entry.enabled || entry.uninstalledForUser) {
            if (draw::PointInRect(x, y, b.btnEnable)) {
                return {HitKind::AppBtnEnable, static_cast<int>(pos)};
            }
        } else {
            if (draw::PointInRect(x, y, b.btnDisable)) {
                return {HitKind::AppBtnDisable, static_cast<int>(pos)};
            }
            if (draw::PointInRect(x, y, b.btnUninstall)) {
                return {HitKind::AppBtnUninstall, static_cast<int>(pos)};
            }
        }
        return {};
    }

    if (svcFilterIdx_ == 0) {
        // Dịch vụ nền -> Theo ứng dụng (expandable groups — ALL actionable!)
        for (size_t i = 0; i < basicSvcRows_.size(); ++i) {
            const BasicSvcDisplayRow& row = basicSvcRows_[i];
            if (relY < row.yTop || relY >= row.yTop + row.height) {
                continue;
            }
            const float top = m.listViewport.top + row.yTop - scroll_.CurrentY();
            const D2D1_RECT_F rowR = D2D1::RectF(m.listViewport.left, top, m.listViewport.right, top + row.height);

            if (!row.isChild) {
                const AndroidServiceGroup& grp = scan_.serviceGroups[row.groupIdx];
                const SvcGroupButtons b = ComputeSvcGroupButtons(rowR);
                const bool grpPending = busy_ || IsItemPending(GroupKey(grp.packageName)) || IsItemPending(grp.packageName);

                if (draw::PointInRect(x, y, b.btnChevron)) {
                    return {HitKind::SvcGroupToggleExpand, static_cast<int>(i)};
                }
                if (!grpPending && draw::PointInRect(x, y, b.btnDisable)) {
                    return {HitKind::SvcGroupDisable, static_cast<int>(i)};
                }
                if (!grpPending && draw::PointInRect(x, y, b.btnStop)) {
                    return {HitKind::SvcGroupStop, static_cast<int>(i)};
                }
                if (x < b.leftEdge) {
                    return {HitKind::SvcGroupToggleExpand, static_cast<int>(i)};
                }
                return {};
            } else {
                const AndroidServiceEntry& svc = scan_.serviceGroups[row.groupIdx].services[row.childIdx];
                const SvcItemButtons b = ComputeSvcItemButtons(rowR, svc, true);
                const bool svcPending = busy_ || IsItemPending(ServiceKey(svc.packageName, svc.fullClassName)) ||
                    IsItemPending(GroupKey(svc.packageName));
                if (svcPending) {
                    return {};
                }
                if (svc.disabled) {
                    if (draw::PointInRect(x, y, b.btnEnable)) {
                        return {HitKind::SvcChildEnable, static_cast<int>(i)};
                    }
                } else {
                    if (draw::PointInRect(x, y, b.btnStop)) {
                        return {HitKind::SvcChildStop, static_cast<int>(i)};
                    }
                    if (draw::PointInRect(x, y, b.btnDisable)) {
                        return {HitKind::SvcChildDisable, static_cast<int>(i)};
                    }
                }
                return {};
            }
        }
        return {};
    }

    // Dịch vụ nền -> Tất cả dịch vụ (flat list — ALL actionable!)
    const size_t pos = static_cast<size_t>(relY / kSvcAdvRowH);
    if (pos >= filteredAdvSvcIndices_.size()) {
        return {};
    }
    const float top = m.listViewport.top + static_cast<float>(pos) * kSvcAdvRowH - scroll_.CurrentY();
    const D2D1_RECT_F rowR = D2D1::RectF(m.listViewport.left, top, m.listViewport.right, top + kSvcAdvRowH);
    const AndroidServiceEntry& svc = scan_.services[filteredAdvSvcIndices_[pos]];
    const SvcItemButtons b = ComputeSvcItemButtons(rowR, svc, false);
    const bool svcPending = busy_ || IsItemPending(ServiceKey(svc.packageName, svc.fullClassName)) ||
        IsItemPending(GroupKey(svc.packageName));
    if (svcPending) {
        return {};
    }
    if (svc.disabled) {
        if (draw::PointInRect(x, y, b.btnEnable)) {
            return {HitKind::SvcAdvEnable, static_cast<int>(pos)};
        }
    } else {
        if (draw::PointInRect(x, y, b.btnStop)) {
            return {HitKind::SvcAdvStop, static_cast<int>(pos)};
        }
        if (draw::PointInRect(x, y, b.btnDisable)) {
            return {HitKind::SvcAdvDisable, static_cast<int>(pos)};
        }
    }
    return {};
}

void EmulatorView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    EnsureCachedBrushes(ui.rt);
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    SyncMaxScroll(bounds);
    const LayoutMetrics m = ComputeLayout(bounds);

    ui.rt->PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_ALIASED);

    RenderHeader(ui, m);
    RenderTopCard(ui, m);

    if (m.showMgmtCard) {
        UiResources mgmtUi = ui;
        const float fade = mgmtFadeAnimating_ ? mgmtFadeAlpha_ : 1.0f;
        mgmtUi.contentAlpha = (std::clamp)(ui.contentAlpha * fade, 0.0f, 1.0f);
        if (mgmtUi.contentAlpha > 0.004f) {
            RenderManagementCard(mgmtUi, m);
        }
    }

    if (brandDropdownOpen_) {
        RenderBrandPopup(ui, m);
    }

    if (activeModal_ != ModalKind::None) {
        RenderConfirmModal(ui, bounds, m);
    }

    ui.rt->PopAxisAlignedClip();
}

void EmulatorView::RenderHeader(const UiResources& ui, const LayoutMetrics& m) const {
    draw::DrawTextClipped(
        ui,
        L"Tối ưu hóa giả lập",
        ui.fontTitle,
        D2D1::RectF(m.headerRect.left, m.headerRect.top, m.headerRect.right, m.headerRect.top + 28.0f),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    draw::DrawTextEllipsis(
        ui,
        L"Hỗ trợ BlueStacks 5 và MSI App Player — bảo vệ chống treo khởi động 99%.",
        ui.fontSmall,
        D2D1::RectF(m.headerRect.left, m.headerRect.top + 28.0f, m.headerRect.right, m.headerRect.bottom),
        Theme::HEADER_SUBTITLE,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // 4-Step Horizontal Stepper Bar
    FillRoundRectCached(ui, brCardSurface_, m.stepperRect, 11.0f, Theme::BG_CARD_TOP);
    draw::DrawRoundRect(ui, m.stepperRect, 11.0f, Theme::BORDER_DEFAULT, 1.0f);

    const std::array<std::wstring_view, 4> steps = {
        L"1. Chọn giả lập",
        L"2. Quét cổng",
        L"3. Kết nối",
        L"4. Tối ưu"
    };
    const int activeStep = (connState_ == EmuConnectionState::Connected)
        ? 3
        : ((connState_ == EmuConnectionState::Checking) ? 2 : 0);

    const float sw = (m.stepperRect.right - m.stepperRect.left - 24.0f) / 4.0f;
    const float cy = (m.stepperRect.top + m.stepperRect.bottom) * 0.5f;
    for (int i = 0; i < 4; ++i) {
        const float sx = m.stepperRect.left + 12.0f + static_cast<float>(i) * sw;
        const bool done = (i < activeStep);
        const bool curr = (i == activeStep);
        const D2D1_COLOR_F dotCol = done ? Theme::STATUS_OK : (curr ? Theme::TURBO_ARC_BLUE_START : Theme::BORDER_ACTIVE);
        const D2D1_COLOR_F txtCol = (done || curr) ? Theme::TEXT_PRIMARY : Theme::TEXT_MUTED;
        const D2D1_RECT_F pillR = D2D1::RectF(sx + 6.0f, cy - 13.0f, sx + sw - 22.0f, cy + 13.0f);
        if (curr) {
            draw::FillRoundRect(ui, pillR, 8.0f, Theme::ACCENT_SOFT_BG);
        }
        draw::FillCircle(ui, pillR.left + 14.0f, cy, 4.5f, dotCol);
        draw::DrawTextClipped(
            ui, steps[static_cast<size_t>(i)], ui.fontSmall,
            D2D1::RectF(pillR.left + 25.0f, pillR.top, pillR.right - 4.0f, pillR.bottom),
            txtCol, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (i < 3) {
            draw::DrawTextClipped(
                ui, L"→", ui.fontSmall,
                D2D1::RectF(pillR.right, cy - 12.0f, pillR.right + 20.0f, cy + 12.0f),
                Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }
}

void EmulatorView::RenderTopCard(const UiResources& ui, const LayoutMetrics& m) const {
    if (!m.showMgmtCard) {
        // --- DISCONNECTED / CHECKING: Centered 2-Column Layout ---
        FillRoundRectCached(ui, brCardSurface_, m.preConnLeftCard, Theme::RADIUS_CARD, Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, m.preConnLeftCard, Theme::RADIUS_CARD, Theme::BORDER_DEFAULT, 1.0f);

        const float lInL = m.preConnLeftCard.left + 20.0f;
        const float lInR = m.preConnLeftCard.right - 20.0f;
        draw::DrawTextClipped(
            ui, L"Kết nối ADB giả lập", ui.fontHeading,
            D2D1::RectF(lInL, m.preConnLeftCard.top + 18.0f, lInR, m.preConnLeftCard.top + 44.0f),
            Theme::HEADER_TITLE_DEEP, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // 2 Vertical Brand Selection Cards: BlueStacks 5 & MSI App Player
        for (int i = 0; i < kEmulatorBrandCount; ++i) {
            const EmulatorBrand brand = (i == 1) ? EmulatorBrand::MsiAppPlayer : EmulatorBrand::BlueStacks5;
            const bool isSel = (selectedBrand_ == brand);
            const bool hov = (hover_.kind == HitKind::BrandPopupItem && hover_.index == i);
            const D2D1_RECT_F& cr = m.brandPopupItems[i];
            draw::FillRoundRect(ui, cr, 10.0f, isSel ? Theme::ACCENT_SOFT_BG : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD_TINT));
            draw::DrawRoundRect(ui, cr, 10.0f, isSel ? Theme::TURBO_ARC_BLUE_START : Theme::BORDER_DEFAULT, isSel ? 1.5f : 1.0f);

            const float rcy = (cr.top + cr.bottom) * 0.5f;
            if (ui.rt && ui.brush) {
                ui.brush->SetColor(isSel ? Theme::TURBO_ARC_BLUE_START : Theme::TEXT_MUTED);
                ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cr.left + 20.0f, rcy), 6.5f, 6.5f), ui.brush, isSel ? 1.7f : 1.2f);
                if (isSel) {
                    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cr.left + 20.0f, rcy), 3.2f, 3.2f), ui.brush);
                }
            }

            const bool installed = (i < static_cast<int>(discovery_.profiles.size())) ? discovery_.profiles[static_cast<size_t>(i)].installed : false;
            draw::DrawTextClipped(
                ui, EmulatorBrandDisplayName(brand), ui.fontBody,
                D2D1::RectF(cr.left + 36.0f, cr.top + 8.0f, cr.right - 96.0f, rcy + 2.0f),
                isSel ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            draw::DrawTextClipped(
                ui, installed ? L"Đã phát hiện trên máy" : L"Chưa tìm thấy đường dẫn mặc định", ui.fontBadge,
                D2D1::RectF(cr.left + 36.0f, rcy + 1.0f, cr.right - 14.0f, cr.bottom - 8.0f),
                installed ? Theme::STATUS_OK : Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        // ADB Port label + box + Quét cổng
        draw::DrawTextClipped(
            ui, L"Cổng ADB", ui.fontBadge,
            D2D1::RectF(lInL, m.portBoxRect.top - 20.0f, m.portBoxRect.right, m.portBoxRect.top - 4.0f),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        {
            const bool portHover = !busy_ && (hover_.kind == HitKind::PortInput);
            draw::FillRoundRect(ui, m.portBoxRect, Theme::RADIUS_CONTROL, Theme::BG_CARD);
            draw::DrawRoundRect(ui, m.portBoxRect, Theme::RADIUS_CONTROL,
                                portFocused_ ? Theme::ACCENT_PRIMARY : (portHover ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT),
                                portFocused_ ? 1.5f : 1.0f);
            const D2D1_RECT_F textR = D2D1::RectF(m.portBoxRect.left + 12.0f, m.portBoxRect.top, m.portBoxRect.right - 12.0f, m.portBoxRect.bottom);
            draw::DrawTextClipped(
                ui, portText_.empty() ? std::wstring_view(L"5555") : std::wstring_view(portText_),
                ui.fontBody, textR, portText_.empty() ? Theme::TEXT_MUTED : Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            if (portFocused_) {
                const float tw = portText_.empty() ? 0.0f : draw::MeasureTextWidth(ui, portText_, ui.fontBody, textR.right - textR.left);
                const float cx = (std::min)(textR.right - 1.0f, textR.left + tw + 1.0f);
                draw::DrawLine(ui, cx, m.portBoxRect.top + 8.0f, cx, m.portBoxRect.bottom - 8.0f, Theme::ACCENT_PRIMARY, 1.4f);
            }
        }
        draw::DrawSecondaryButton(ui, m.scanPortBtn, L"Quét cổng",
                                  hover_.kind == HitKind::BtnScanPort, pressed_.kind == HitKind::BtnScanPort,
                                  Theme::RADIUS_PRIMARY_BTN);

        // Primary Kết nối button
        const bool disabled = busy_ || (connState_ == EmuConnectionState::Checking);
        const std::wstring_view lbl = (connState_ == EmuConnectionState::Checking) ? L"Đang kết nối..." : L"Kết nối";
        if (disabled) {
            draw::FillRoundRect(ui, m.connectBtn, 10.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, m.connectBtn, 10.0f, Theme::BORDER_DEFAULT, 1.0f);
            draw::DrawTextClipped(ui, lbl, ui.fontBody, m.connectBtn, Theme::TEXT_MUTED,
                                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            ID2D1LinearGradientBrush* btnBr = (pressed_.kind == HitKind::BtnConnectOrRescan)
                ? brPrimaryBtnPressed_
                : ((hover_.kind == HitKind::BtnConnectOrRescan) ? brPrimaryBtnHover_ : brPrimaryBtn_);
            FillRoundRectCached(ui, btnBr, m.connectBtn, 10.0f, Theme::BTN_PRIMARY_TOP);
            draw::DrawTextClipped(ui, lbl, ui.fontBody, m.connectBtn, Theme::TEXT_ON_ACCENT,
                                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        // Right Card: Hỗ trợ khởi động
        FillRoundRectCached(ui, brCardSurface_, m.preConnRightCard, Theme::RADIUS_CARD, Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, m.preConnRightCard, Theme::RADIUS_CARD, Theme::BORDER_DEFAULT, 1.0f);
        const float rInL = m.preConnRightCard.left + 20.0f;
        const float rInR = m.preConnRightCard.right - 20.0f;
        draw::DrawTextClipped(
            ui, L"Hỗ trợ khởi động", ui.fontHeading,
            D2D1::RectF(rInL, m.preConnRightCard.top + 18.0f, rInR, m.preConnRightCard.top + 44.0f),
            Theme::HEADER_TITLE_DEEP, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const std::array<std::wstring_view, 3> guideLines = {
            L"1. Mở BlueStacks 5 hoặc MSI App Player trên máy.",
            L"2. Vào Cài đặt → Nâng cao → Bật Android Debug Bridge (ADB).",
            L"3. Bấm Quét cổng để tự tìm số cổng, sau đó bấm Kết nối."
        };
        float gy = m.preConnRightCard.top + 62.0f;
        for (int i = 0; i < 3; ++i) {
            draw::DrawTextClipped(
                ui, guideLines[static_cast<size_t>(i)], ui.fontSmall,
                D2D1::RectF(rInL, gy, rInR, gy + 36.0f),
                Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            gy += 38.0f;
        }

        draw::DrawSecondaryButton(ui, m.fixStartupBtn, L"Sửa lỗi khởi động (99%)",
                                  hover_.kind == HitKind::BtnFixStartup, pressed_.kind == HitKind::BtnFixStartup,
                                  10.0f);
        draw::DrawSecondaryButton(ui, m.restoreBtn, L"Khôi phục",
                                  hover_.kind == HitKind::BtnRestore, pressed_.kind == HitKind::BtnRestore,
                                  10.0f);
        return;
    }

    // --- CONNECTED: Slim 1-Row Status Bar ---
    const D2D1_RECT_F& card = m.topCard;
    FillRoundRectCached(ui, brCardSurface_, card, 12.0f, Theme::BG_CARD_TOP);
    draw::DrawRoundRect(ui, card, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

    const float cy = (card.top + card.bottom) * 0.5f;
    draw::FillCircle(ui, card.left + 18.0f, cy, 4.2f, Theme::STATUS_OK);
    const std::wstring connText = L"Đã kết nối " + std::wstring(EmulatorBrandDisplayName(selectedBrand_)) +
                                  L"  •  Cổng " + std::to_wstring(scan_.port);
    draw::DrawTextEllipsis(
        ui, connText, ui.fontBody,
        D2D1::RectF(card.left + 30.0f, card.top, m.purgeRamBtn.left - 10.0f, card.bottom),
        Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    draw::DrawSecondaryButton(ui, m.purgeRamBtn, L"Xả RAM Android",
                              hover_.kind == HitKind::BtnPurgeAndroidRam, pressed_.kind == HitKind::BtnPurgeAndroidRam, 8.0f);
    draw::DrawSecondaryButton(ui, m.restoreBtn, L"Khôi phục",
                              hover_.kind == HitKind::BtnRestore, pressed_.kind == HitKind::BtnRestore, 8.0f);
    draw::DrawSecondaryButton(ui, m.fixStartupBtn, L"Sửa lỗi khởi động",
                              hover_.kind == HitKind::BtnFixStartup, pressed_.kind == HitKind::BtnFixStartup, 8.0f);
    {
        ID2D1LinearGradientBrush* btnBr = (pressed_.kind == HitKind::BtnAutoOptimize)
            ? brPrimaryBtnPressed_
            : ((hover_.kind == HitKind::BtnAutoOptimize) ? brPrimaryBtnHover_ : brPrimaryBtn_);
        FillRoundRectCached(ui, btnBr, m.autoOptBtn, 8.0f, Theme::BTN_PRIMARY_TOP);
        draw::DrawTextClipped(ui, L"Tự động tối ưu", ui.fontSmall, m.autoOptBtn, Theme::TEXT_ON_ACCENT,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    draw::DrawSecondaryButton(ui, m.connectBtn, L"Quét lại",
                              hover_.kind == HitKind::BtnConnectOrRescan, pressed_.kind == HitKind::BtnConnectOrRescan, 8.0f);
    DrawSoftDangerButton(ui, m.disconnectBtn, L"Ngắt kết nối",
                         hover_.kind == HitKind::BtnDisconnect, pressed_.kind == HitKind::BtnDisconnect,
                         busy_, 8.0f);
}

void EmulatorView::RenderManagementCard(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& card = m.mgmtCard;
    FillRoundRectCached(ui, brCardSurface_, card, Theme::RADIUS_CARD, Theme::BG_CARD_TOP);
    draw::DrawRoundRect(ui, card, Theme::RADIUS_CARD, Theme::BORDER_DEFAULT, 1.0f);

    // 1. Card Top Bar (50px + 1px bottom hairline)
    draw::DrawLine(
        ui, card.left + 1.0f, m.mgmtTopBar.bottom, card.right - 1.0f, m.mgmtTopBar.bottom,
        Theme::DIVIDER_SOFT, 1.0f);

    // 3-Segment control wrapper
    draw::FillRoundRect(ui, m.segWrapRect, 11.0f, Theme::SEG_WRAP_BG);

    const bool connected = (connState_ == EmuConnectionState::Connected);
    const std::wstring appsLabel = connected
        ? (L"Ứng dụng  " + std::to_wstring((std::max)(0, scan_.totalApps)))
        : L"Ứng dụng";
    const std::wstring svcsLabel = connected
        ? (L"Dịch vụ nền  " + std::to_wstring((std::max)(0, scan_.totalServices)))
        : L"Dịch vụ nền";
    const std::wstring deepLabel = !deepTweaks_.empty()
        ? (L"Tối ưu sâu  " + std::to_wstring(deepTweaks_.size()))
        : L"Tối ưu sâu";

    auto drawSeg = [&](const D2D1_RECT_F& r, const std::wstring& lbl, int tabIdx, HitKind hk) {
        const bool active = (activeMgmtTab_ == tabIdx);
        const bool hovered = !active && (hover_.kind == hk);
        if (active) {
            draw::FillRoundRect(ui, r, 8.0f, Theme::BG_CARD);
            draw::DrawRoundRect(ui, r, 8.0f, Theme::SEG_ACTIVE_BORDER, 1.0f);
        } else if (hovered) {
            draw::FillRoundRect(ui, r, 8.0f, Theme::WithAlpha(Theme::BG_CARD, 0.55f));
        }
        draw::DrawTextClipped(
            ui, lbl, active ? ui.fontCardTitle : ui.fontBody, r,
            active ? Theme::SIDEBAR_ACTIVE_TEXT : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    };

    drawSeg(m.segAppsRect, appsLabel, 0, HitKind::SegApps);
    drawSeg(m.segServicesRect, svcsLabel, 1, HitKind::SegServices);
    drawSeg(m.segDeepRect, deepLabel, 2, HitKind::SegDeepTweaks);

    // Right side of Management Top Bar: Search box (Tabs 0/1 when connected) OR Summary pills (Tab 2)
    if (m.showSearchBox) {
        const bool hovered = (hover_.kind == HitKind::SearchBox);
        draw::FillRoundRect(ui, m.searchRect, Theme::RADIUS_CONTROL, Theme::BG_CARD);
        draw::DrawRoundRect(
            ui, m.searchRect, Theme::RADIUS_CONTROL,
            searchFocused_ ? Theme::ACCENT_PRIMARY : (hovered ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT),
            searchFocused_ ? 1.5f : 1.0f);

        const float scy = (m.searchRect.top + m.searchRect.bottom) * 0.5f;
        const D2D1_RECT_F glassR = D2D1::RectF(
            m.searchRect.left + 10.0f, scy - 6.5f, m.searchRect.left + 23.0f, scy + 6.5f);
        icons::DrawSearchGlass(ui, glassR, searchFocused_ ? Theme::ACCENT_PRIMARY : Theme::TEXT_MUTED);

        const float textLeft = glassR.right + 7.0f;
        const float textRight = searchQuery_.empty() ? (m.searchRect.right - 10.0f) : (m.searchClearRect.left - 2.0f);
        const D2D1_RECT_F textR = D2D1::RectF(textLeft, m.searchRect.top, (std::max)(textLeft + 10.0f, textRight), m.searchRect.bottom);
        if (searchQuery_.empty()) {
            draw::DrawTextClipped(
                ui, L"Tìm kiếm", ui.fontSmall, textR, Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            draw::DrawTextEllipsis(
                ui, searchQuery_, ui.fontSmall, textR, Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            const bool clearHov = (hover_.kind == HitKind::SearchClear);
            if (clearHov) {
                draw::FillCircle(
                    ui,
                    (m.searchClearRect.left + m.searchClearRect.right) * 0.5f,
                    (m.searchClearRect.top + m.searchClearRect.bottom) * 0.5f,
                    8.5f,
                    Theme::BG_SURFACE_HOVER);
            }
            DrawCloseGlyph(
                ui,
                (m.searchClearRect.left + m.searchClearRect.right) * 0.5f,
                (m.searchClearRect.top + m.searchClearRect.bottom) * 0.5f,
                clearHov ? Theme::TEXT_PRIMARY : Theme::TEXT_MUTED);
        }

        if (searchFocused_) {
            const float tw = searchQuery_.empty()
                ? 0.0f
                : draw::MeasureTextWidth(ui, searchQuery_, ui.fontSmall, textR.right - textR.left);
            const float cx = (std::min)(textR.right - 1.0f, textR.left + tw + 1.0f);
            draw::DrawLine(ui, cx, m.searchRect.top + 8.0f, cx, m.searchRect.bottom - 8.0f, Theme::ACCENT_PRIMARY, 1.35f);
        }
    } else if (activeMgmtTab_ == 2) {
        size_t enabledCnt = 0;
        for (const auto& t : deepTweaks_) {
            if (t.enabled) {
                ++enabledCnt;
            }
        }
        const float pillH = 26.0f;
        const float pillTop = m.mgmtTopBar.top + (kMgmtTopBarH - pillH) * 0.5f;
        float rightX = m.mgmtTopBar.right - 14.0f;

        if (!deepTweaks_.empty()) {
            const std::wstring cntLbl =
                L"Đang bật: " + std::to_wstring(enabledCnt) + L" / " + std::to_wstring(deepTweaks_.size());
            const float w = MeasureBadgeWidth(ui, cntLbl, 18.0f);
            const D2D1_RECT_F pr = D2D1::RectF(rightX - w, pillTop, rightX, pillTop + pillH);
            draw::DrawPastelBadge(
                ui, pr, cntLbl,
                enabledCnt > 0 ? Theme::HEADER_PILL_BG : Theme::BG_SURFACE_SUBTLE,
                enabledCnt > 0 ? Theme::HEADER_PILL_BORDER : Theme::BORDER_DEFAULT,
                enabledCnt > 0 ? Theme::HEADER_PILL_TEXT : Theme::TEXT_SECONDARY,
                13.0f);
            rightX = pr.left - 8.0f;
        }

        if (adbConnected_) {
            const std::wstring rootLbl = hasRoot_ ? L"ADB • Có Root" : L"ADB • Không Root";
            const float rw = MeasureBadgeWidth(ui, rootLbl, 18.0f);
            if (rightX - rw > m.segWrapRect.right + 12.0f) {
                const D2D1_RECT_F rr = D2D1::RectF(rightX - rw, pillTop, rightX, pillTop + pillH);
                draw::DrawPastelBadge(
                    ui, rr, rootLbl,
                    hasRoot_ ? Theme::EMU_BOOT_LOCK_BG : Theme::EMU_ROOT_BADGE_BG,
                    hasRoot_ ? Theme::EMU_BOOT_LOCK_BORDER : Theme::VSS_BADGE_BORDER,
                    hasRoot_ ? Theme::EMU_BOOT_LOCK_TEXT : Theme::EMU_ROOT_BADGE_TEXT,
                    13.0f);
            }
        }
    }

    // 2. Sub-Filter Bar (40px + 1px bottom hairline, only for Apps/Services when connected)
    if (m.showSubFilterBar) {
        draw::DrawLine(
            ui, card.left + 1.0f, m.subFilterBar.bottom, card.right - 1.0f, m.subFilterBar.bottom,
            Theme::ROW_DIVIDER, 1.0f);

        const int activeSub = (activeMgmtTab_ == 0) ? appFilterIdx_ : svcFilterIdx_;
        for (int i = 0; i < m.activeSubFilterCount; ++i) {
            const D2D1_RECT_F& r = m.subFilterRects[i];
            const bool isActive = (i == activeSub);
            const bool isHover = !isActive && (hover_.kind == HitKind::SubFilterPill && hover_.index == i);
            const std::wstring_view lbl = (activeMgmtTab_ == 0) ? kAppFilterPills[i].label : kSvcFilterPills[i].label;

            if (isActive) {
                draw::FillRoundRect(ui, r, Theme::RADIUS_CONTROL, Theme::ACCENT_SOFT_BG);
                draw::DrawRoundRect(ui, r, Theme::RADIUS_CONTROL, Theme::HEADER_PILL_BORDER, 1.0f);
            } else if (isHover) {
                draw::FillRoundRect(ui, r, Theme::RADIUS_CONTROL, Theme::ROW_HOVER);
            }

            draw::DrawTextClipped(
                ui, lbl, isActive ? ui.fontBadge : ui.fontSmall, r,
                isActive ? Theme::ACCENT_TEXT : Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }

    // 3. Clipped List Viewport (ZERO Dock overlap, fast ALIASED clip!)
    ui.rt->PushAxisAlignedClip(m.listViewport, D2D1_ANTIALIAS_MODE_ALIASED);
    if (activeMgmtTab_ == 2) {
        RenderDeepTweaksGrid(ui, m);
    } else if (activeMgmtTab_ == 0) {
        RenderAppsList(ui, m);
    } else if (svcFilterIdx_ == 0) {
        RenderServicesBasicList(ui, m);
    } else {
        RenderServicesAdvancedList(ui, m);
    }
    ui.rt->PopAxisAlignedClip();

    // 4. 24px Bottom Fade Mask & Slim Scrollbar
    RenderBottomFade(ui, m);
    RenderScrollbar(ui, m);
}

void EmulatorView::RenderDeepTweaksGrid(const UiResources& ui, const LayoutMetrics& m) const {
    if (deepTweaks_.empty()) {
        DrawViewportStatusMessage(ui, m.listViewport, L"Đang tải danh sách tối ưu chuyên sâu 2 tầng...");
        return;
    }

    const float scrollY = scroll_.CurrentY();
    const float vpTop = m.listViewport.top;
    const float vpBot = m.listViewport.bottom;

    // 1. Section Headers
    for (const auto& hdr : m.deepHeaders) {
        const float top = vpTop + hdr.yTop - scrollY;
        const float bot = top + kDeepSectionHeaderH;
        if (bot < vpTop || top > vpBot) {
            continue;
        }

        const float lx = m.listViewport.left + kDeepGridPadX;
        const float rx = m.listViewport.right - kDeepGridPadX;

        const float badgeW = MeasureBadgeWidth(ui, hdr.badgeText, 18.0f);
        const D2D1_RECT_F badgeR = D2D1::RectF(rx - badgeW, top + 4.0f, rx, top + 26.0f);

        draw::DrawTextEllipsis(
            ui,
            hdr.title,
            ui.fontHeading,
            D2D1::RectF(lx, top, (std::max)(lx + 80.0f, badgeR.left - 12.0f), top + 28.0f),
            Theme::HEADER_TITLE_DEEP,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        draw::DrawPastelBadge(
            ui,
            badgeR,
            hdr.badgeText,
            hdr.badgeOk ? Theme::EMU_BOOT_LOCK_BG : Theme::BADGE_DISABLED_BG,
            hdr.badgeOk ? Theme::EMU_BOOT_LOCK_BORDER : Theme::BORDER_DEFAULT,
            hdr.badgeOk ? Theme::EMU_BOOT_LOCK_TEXT : Theme::BADGE_DISABLED_TEXT,
            11.0f);

        draw::DrawLine(ui, lx, bot - 1.0f, rx, bot - 1.0f, Theme::DIVIDER_SOFT, 1.0f);
    }

    // 2. 2-Column VOLT Aero-Tech Switch Cards
    for (const auto& placement : m.deepCards) {
        if (placement.tweakIndex >= deepTweaks_.size()) {
            continue;
        }
        const float cardTop = vpTop + placement.cardRect.top - scrollY;
        const float cardBot = vpTop + placement.cardRect.bottom - scrollY;
        if (cardBot < vpTop || cardTop > vpBot) {
            continue;
        }

        const EmulatorDeepTweakItem& t = deepTweaks_[placement.tweakIndex];
        const D2D1_RECT_F cardR = D2D1::RectF(
            placement.cardRect.left, cardTop, placement.cardRect.right, cardBot);
        const D2D1_RECT_F toggleR = D2D1::RectF(
            placement.toggleRect.left,
            vpTop + placement.toggleRect.top - scrollY,
            placement.toggleRect.right,
            vpTop + placement.toggleRect.bottom - scrollY);

        const bool toggleable = IsDeepTweakToggleable(t);
        const bool isPending = IsItemPending("deep:" + t.id) || IsItemPending(t.id);
        const bool isHover = toggleable && (hover_.kind == HitKind::DeepTweakCard &&
                                            hover_.index == static_cast<int>(placement.tweakIndex));
        const bool isOn = t.enabled;

        // Card surface
        const D2D1_COLOR_F cardBg = isOn
            ? Theme::CARD_BENTO_ON_TOP
            : (isHover ? Theme::CARD_BENTO_OFF_HOVER : Theme::BG_CARD_TOP);
        const D2D1_COLOR_F cardBd = isOn
            ? Theme::CARD_BENTO_ON_BORDER
            : (isHover ? Theme::CARD_BENTO_OFF_HOVER_BORDER : Theme::BORDER_DEFAULT);

        draw::FillRoundRect(ui, cardR, 12.0f, cardBg);
        draw::DrawRoundRect(ui, cardR, 12.0f, cardBd, isOn ? 1.2f : 1.0f);

        // 3px vertical blue bar on left when enabled
        if (isOn) {
            draw::FillRoundRect(
                ui,
                D2D1::RectF(cardR.left + 1.5f, cardR.top + 10.0f, cardR.left + 4.5f, cardR.bottom - 10.0f),
                1.5f,
                Theme::VERTICAL_BAR_ACTIVE);
        }

        const float textX = cardR.left + 14.0f;
        const float titleRight = (std::max)(textX + 60.0f, toggleR.left - 10.0f);

        // Title
        draw::DrawTextEllipsis(
            ui,
            t.title,
            ui.fontCardTitle,
            D2D1::RectF(textX, cardR.top + 10.0f, titleRight, cardR.top + 32.0f),
            toggleable || isOn ? Theme::CARD_BENTO_TITLE : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Tactile Toggle Switch
        draw::DrawFlatToggle(ui, toggleR, isOn, isHover, toggleable);

        // 2-Line Description
        draw::DrawTextEllipsis(
            ui,
            t.description,
            ui.fontSmall,
            D2D1::RectF(textX, cardR.top + 34.0f, cardR.right - 14.0f, cardR.top + 68.0f),
            Theme::CARD_BENTO_DESC,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
            true);

        // Bottom Status Pill (Đang bật | Sẵn sàng | Cần Root | Cần kết nối ADB | Đang áp dụng...)
        const std::wstring lvlLbl = (t.badgeLevel == EmuTweakBadgeLevel::Recommended)
            ? L"Khuyến nghị"
            : ((t.badgeLevel == EmuTweakBadgeLevel::Custom) ? L"Tùy chỉnh" : L"Sâu / Rủi ro");
        const D2D1_COLOR_F lvlBg = (t.badgeLevel == EmuTweakBadgeLevel::Recommended)
            ? Theme::STATUS_OK_BG
            : ((t.badgeLevel == EmuTweakBadgeLevel::Custom) ? Theme::ACCENT_SOFT_BG : Theme::STATUS_WARN_BG);
        const D2D1_COLOR_F lvlFg = (t.badgeLevel == EmuTweakBadgeLevel::Recommended)
            ? Theme::STATUS_OK
            : ((t.badgeLevel == EmuTweakBadgeLevel::Custom) ? Theme::ACCENT_TEXT : Theme::STATUS_WARN);
        std::wstring statusText;
        D2D1_COLOR_F stBg = Theme::BG_SURFACE_SUBTLE;
        D2D1_COLOR_F stBd = Theme::BORDER_DEFAULT;
        D2D1_COLOR_F stFg = Theme::TEXT_SECONDARY;

        if (isPending) {
            statusText = L"Đang áp dụng...";
            stBg = Theme::ACCENT_SOFT_BG;
            stBd = Theme::HEADER_PILL_BORDER;
            stFg = Theme::ACCENT_TEXT;
        } else if (t.requiresRoot && !hasRoot_) {
            statusText = L"Cần Root";
            stBg = Theme::EMU_ROOT_BADGE_BG;
            stBd = Theme::VSS_BADGE_BORDER;
            stFg = Theme::EMU_ROOT_BADGE_TEXT;
        } else if (t.layer != EmuTweakLayer::WindowsHost && !adbConnected_) {
            statusText = L"Cần kết nối ADB";
            stBg = Theme::BADGE_DISABLED_BG;
            stBd = Theme::BORDER_DEFAULT;
            stFg = Theme::BADGE_DISABLED_TEXT;
        } else if (!t.supportedOnDevice) {
            statusText = L"Không hỗ trợ";
            stBg = Theme::BADGE_DISABLED_BG;
            stBd = Theme::BORDER_DEFAULT;
            stFg = Theme::BADGE_DISABLED_TEXT;
        } else if (isOn) {
            statusText = L"Đang bật";
            stBg = Theme::EMU_BOOT_LOCK_BG;
            stBd = Theme::EMU_BOOT_LOCK_BORDER;
            stFg = Theme::EMU_BOOT_LOCK_TEXT;
        } else {
            statusText = L"Sẵn sàng";
            stBg = Theme::BG_SURFACE_SUBTLE;
            stBd = Theme::BORDER_DEFAULT;
            stFg = Theme::TEXT_SECONDARY;
        }

        const float pillW = MeasureBadgeWidth(ui, statusText, 16.0f);
        const D2D1_RECT_F pillR = D2D1::RectF(
            textX, cardR.bottom - 26.0f, (std::min)(cardR.right - 14.0f, textX + pillW), cardR.bottom - 7.0f);
        draw::DrawPastelBadge(ui, pillR, statusText, stBg, stBd, stFg, 6.0f);

        // Level badge pill (Khuyến nghị | Tùy chỉnh | Sâu / Rủi ro)
        const float lvlW = MeasureBadgeWidth(ui, lvlLbl, 14.0f);
        const D2D1_RECT_F lvlR = D2D1::RectF(
            pillR.right + 6.0f, pillR.top, (std::min)(cardR.right - 14.0f, pillR.right + 6.0f + lvlW), pillR.bottom);
        if (lvlR.right - lvlR.left > 34.0f) {
            draw::DrawPastelBadge(ui, lvlR, lvlLbl, lvlBg, Theme::WithAlpha(lvlFg, 0.35f), lvlFg, 6.0f);
        }

        // Optional secondary engine badge (e.g. live freed MB or game count) if room remains
        if (!t.statusBadge.empty() && t.statusBadge != statusText && t.statusBadge != lvlLbl) {
            const float exLeft = lvlR.right + 8.0f;
            if (exLeft + 44.0f < cardR.right - 14.0f) {
                draw::DrawTextEllipsis(
                    ui,
                    t.statusBadge,
                    ui.fontBadge,
                    D2D1::RectF(exLeft, pillR.top, cardR.right - 14.0f, pillR.bottom),
                    Theme::TEXT_MUTED,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
        }
    }

    // 3. Interactive Preset Panels (Recommended 1-Click + ADB Controls + bluestacks.conf Core Editor)
    deepPanelHits_.clear();
    const float lx = m.listViewport.left + kDeepGridPadX;
    const float rx = m.listViewport.right - kDeepGridPadX;
    const float pw = (std::max)(260.0f, rx - lx);
    auto addHit = [&](const D2D1_RECT_F& screenR, HitKind hk, int idx) {
        deepPanelHits_.push_back({D2D1::RectF(screenR.left, screenR.top - vpTop + scrollY,
                                              screenR.right, screenR.bottom - vpTop + scrollY), hk, idx});
    };
    auto drawMiniPill = [&](const D2D1_RECT_F& r, const std::wstring& txt, bool active, HitKind hk, int idx, bool enabled = true) {
        const bool hov = enabled && (hover_.kind == hk && hover_.index == idx);
        const bool prs = enabled && (pressed_.kind == hk && pressed_.index == idx);
        if (active) {
            draw::FillRoundRect(ui, r, 7.0f, Theme::ACCENT_SOFT_BG);
            draw::DrawRoundRect(ui, r, 7.0f, Theme::ACCENT_PRIMARY, 1.1f);
            draw::DrawTextClipped(ui, txt, ui.fontBadge, r, Theme::ACCENT_TEXT,
                                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            draw::DrawSecondaryButton(ui, r, txt, hov, prs, 7.0f);
        }
        if (enabled) addHit(r, hk, idx);
    };

    float py = vpTop + m.deepPanelsTopY - scrollY;
    // Card A: Recommended Smart Profile + ADB Custom Presets
    const D2D1_RECT_F cardA = D2D1::RectF(lx, py, rx, py + 178.0f);
    if (cardA.bottom >= vpTop && cardA.top <= vpBot) {
        draw::FillRoundRect(ui, cardA, 12.0f, Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, cardA, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

        // Row 1: 1-Click Recommended Profile
        float ry = cardA.top + 12.0f;
        draw::DrawTextClipped(ui, L"Hồ sơ Khuyến nghị (1-Click tự dò CPU / RAM / SDK / Root):", ui.fontCardTitle,
                              D2D1::RectF(lx + 14.0f, ry, rx - 310.0f, ry + 28.0f),
                              Theme::HEADER_TITLE_DEEP, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        const D2D1_RECT_F rRecRev = D2D1::RectF(rx - 14.0f - 146.0f, ry, rx - 14.0f, ry + 28.0f);
        const D2D1_RECT_F rRecRun = D2D1::RectF(rRecRev.left - 8.0f - 140.0f, ry, rRecRev.left - 8.0f, ry + 28.0f);
        ID2D1LinearGradientBrush* recBr = (pressed_.kind == HitKind::BtnRunRecommended)
            ? brPrimaryBtnPressed_
            : ((hover_.kind == HitKind::BtnRunRecommended) ? brPrimaryBtnHover_ : brPrimaryBtn_);
        FillRoundRectCached(ui, recBr, rRecRun, 8.0f, Theme::BTN_PRIMARY_TOP);
        draw::DrawTextClipped(ui, L"Tối ưu khuyến nghị", ui.fontBadge, rRecRun, Theme::TEXT_ON_ACCENT,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        addHit(rRecRun, HitKind::BtnRunRecommended, 0);
        draw::DrawSecondaryButton(ui, rRecRev, L"Khôi phục khuyến nghị",
                                  hover_.kind == HitKind::BtnRestoreRecommended, pressed_.kind == HitKind::BtnRestoreRecommended, 8.0f);
        addHit(rRecRev, HitKind::BtnRestoreRecommended, 0);

        // Row 2: Resolution & DPI presets
        ry += 38.0f;
        const std::wstring resInfo = L"Độ phân giải / DPI" +
            (!scan_.resolution.empty() ? (L" (" + scan_.resolution + L" / " + scan_.dpi + L"):") : L":");
        draw::DrawTextClipped(ui, resInfo, ui.fontSmall,
                              D2D1::RectF(lx + 14.0f, ry, lx + 250.0f, ry + 26.0f),
                              Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        static constexpr const wchar_t* kResLabels[4] = {L"Gốc (Reset)", L"960×540 (160)", L"1280×720 (240)", L"1600×900 (240)"};
        float rxp = lx + 254.0f;
        for (int i = 0; i < 4; ++i) {
            const float bw = (i == 0) ? 88.0f : 108.0f;
            drawMiniPill(D2D1::RectF(rxp, ry, rxp + bw, ry + 26.0f), kResLabels[i], false, HitKind::ResDpiPreset, i, adbConnected_);
            rxp += bw + 6.0f;
        }

        // Row 3: Pointer speed (0..7)
        ry += 36.0f;
        draw::DrawTextClipped(ui, L"Nhạy trỏ chuột (pointer_speed):", ui.fontSmall,
                              D2D1::RectF(lx + 14.0f, ry, lx + 250.0f, ry + 26.0f),
                              Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        static constexpr int kPtrVals[5] = {0, 2, 4, 6, 7};
        float pxp = lx + 254.0f;
        for (int i = 0; i < 5; ++i) {
            drawMiniPill(D2D1::RectF(pxp, ry, pxp + 46.0f, ry + 26.0f), std::to_wstring(kPtrVals[i]), false, HitKind::PointerSpeedPill, kPtrVals[i], adbConnected_);
            pxp += 52.0f;
        }

        // Row 4: Strict background process cap
        ry += 36.0f;
        draw::DrawTextClipped(ui, L"Giới hạn tiến trình nền gắt (Rủi ro):", ui.fontSmall,
                              D2D1::RectF(lx + 14.0f, ry, lx + 250.0f, ry + 26.0f),
                              Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        static constexpr int kCapVals[4] = {0, 4, 6, 8};
        static constexpr const wchar_t* kCapLabels[4] = {L"Mặc định", L"4", L"6", L"8"};
        float cxp = lx + 254.0f;
        for (int i = 0; i < 4; ++i) {
            const float bw = (i == 0) ? 74.0f : 44.0f;
            drawMiniPill(D2D1::RectF(cxp, ry, cxp + bw, ry + 26.0f), kCapLabels[i], false, HitKind::StrictBgCapPill, kCapVals[i], adbConnected_);
            cxp += bw + 6.0f;
        }
        // Maintenance buttons on right of Row 4
        const D2D1_RECT_F rDex = D2D1::RectF(rx - 14.0f - 144.0f, ry, rx - 14.0f, ry + 26.0f);
        const D2D1_RECT_F rTrim = D2D1::RectF(rDex.left - 8.0f - 118.0f, ry, rDex.left - 8.0f, ry + 26.0f);
        drawMiniPill(rTrim, L"Xóa log & fstrim", false, HitKind::BtnMaintLogTrim, 0, adbConnected_);
        drawMiniPill(rDex, L"bg-dexopt (30–60s)", false, HitKind::BtnMaintDexopt, 1, adbConnected_);
    }

    // Card B: bluestacks.conf Core Editor (locked when emulator is running!)
    py += 190.0f;
    const D2D1_RECT_F cardB = D2D1::RectF(lx, py, rx, py + 130.0f);
    if (cardB.bottom >= vpTop && cardB.top <= vpBot) {
        draw::FillRoundRect(ui, cardB, 12.0f, Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, cardB, 12.0f, confState_.emulatorRunning ? Theme::STATUS_WARN : Theme::BORDER_DEFAULT, 1.0f);
        const bool canEditConf = confLoaded_ && confState_.exists && !confState_.emulatorRunning;

        float ry = cardB.top + 12.0f;
        const std::wstring cTitle = confState_.emulatorRunning
            ? L"Cấu hình lõi bluestacks.conf (ĐANG KHÓA — hãy đóng hẳn giả lập để sửa)"
            : (confLoaded_ && confState_.exists
                ? L"Cấu hình lõi bluestacks.conf — " + confState_.instanceId
                : L"Cấu hình lõi bluestacks.conf (chỉ sửa khi giả lập đã tắt)");
        draw::DrawTextClipped(ui, cTitle, ui.fontCardTitle,
                              D2D1::RectF(lx + 14.0f, ry, rx - 290.0f, ry + 26.0f),
                              confState_.emulatorRunning ? Theme::STATUS_WARN : Theme::HEADER_TITLE_DEEP,
                              DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const D2D1_RECT_F rConfRes = D2D1::RectF(rx - 14.0f - 96.0f, ry, rx - 14.0f, ry + 26.0f);
        const D2D1_RECT_F rConfApp = D2D1::RectF(rConfRes.left - 6.0f - 96.0f, ry, rConfRes.left - 6.0f, ry + 26.0f);
        const D2D1_RECT_F rConfRead = D2D1::RectF(rConfApp.left - 6.0f - 70.0f, ry, rConfApp.left - 6.0f, ry + 26.0f);
        drawMiniPill(rConfRead, L"Đọc lại", false, HitKind::ConfBtnRead, 0, true);
        drawMiniPill(rConfApp, L"Áp dụng conf", canEditConf, HitKind::ConfBtnApply, 0, canEditConf);
        drawMiniPill(rConfRes, L"Khôi phục gốc", false, HitKind::ConfBtnRestore, 0, confState_.hasBackup && !confState_.emulatorRunning);

        ry += 38.0f;
        draw::DrawTextClipped(ui, L"Trần FPS:", ui.fontSmall,
                              D2D1::RectF(lx + 14.0f, ry, lx + 82.0f, ry + 26.0f),
                              Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        static constexpr int kFpsVals[5] = {60, 90, 120, 144, 240};
        float fxp = lx + 86.0f;
        for (int i = 0; i < 5; ++i) {
            drawMiniPill(D2D1::RectF(fxp, ry, fxp + 48.0f, ry + 26.0f),
                         std::to_wstring(kFpsVals[i]), confState_.maxFps == kFpsVals[i], HitKind::ConfFpsPill, kFpsVals[i], canEditConf);
            fxp += 54.0f;
        }
        if (confState_.promoKeysFound > 0) {
            const D2D1_RECT_F pBtn = D2D1::RectF(rx - 14.0f - 178.0f, ry, rx - 14.0f, ry + 26.0f);
            drawMiniPill(pBtn, confState_.disablePromo ? L"Tắt quảng cáo: BẬT" : L"Tắt quảng cáo: TẮT",
                         confState_.disablePromo, HitKind::ConfPromoToggle, 0, canEditConf);
        }

        ry += 36.0f;
        const std::wstring cpuLbl = L"CPU VM: " + std::to_wstring(confState_.cpus) + L" / " + std::to_wstring(confState_.maxSafeCpus);
        draw::DrawTextClipped(ui, cpuLbl, ui.fontSmall,
                              D2D1::RectF(lx + 14.0f, ry, lx + 142.0f, ry + 26.0f),
                              Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        drawMiniPill(D2D1::RectF(lx + 146.0f, ry, lx + 178.0f, ry + 26.0f), L"-", false, HitKind::ConfCpuMinus, 0, canEditConf);
        drawMiniPill(D2D1::RectF(lx + 184.0f, ry, lx + 216.0f, ry + 26.0f), L"+", false, HitKind::ConfCpuPlus, 0, canEditConf);

        const std::wstring ramLbl = L"RAM VM: " + std::to_wstring(confState_.ramMb) + L" / " + std::to_wstring(confState_.maxSafeRamMb) + L" MB";
        draw::DrawTextClipped(ui, ramLbl, ui.fontSmall,
                              D2D1::RectF(lx + 244.0f, ry, lx + 432.0f, ry + 26.0f),
                              Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        drawMiniPill(D2D1::RectF(lx + 436.0f, ry, lx + 468.0f, ry + 26.0f), L"-", false, HitKind::ConfRamMinus, 0, canEditConf);
        drawMiniPill(D2D1::RectF(lx + 474.0f, ry, lx + 506.0f, ry + 26.0f), L"+", false, HitKind::ConfRamPlus, 0, canEditConf);
        (void)pw;
    }
}

void EmulatorView::RenderAppsList(const UiResources& ui, const LayoutMetrics& m) const {
    if (filteredAppIndices_.empty()) {
        DrawViewportStatusMessage(ui, m.listViewport, L"Không có ứng dụng nào khớp với bộ lọc hiện tại.");
        return;
    }

    const float scrollY = scroll_.CurrentY();
    const float viewportH = m.listViewport.bottom - m.listViewport.top;
    const size_t total = filteredAppIndices_.size();
    const size_t firstPos = static_cast<size_t>((std::max)(0.0f, std::floor(scrollY / kAppRowH)));
    const size_t lastPos = (std::min)(
        total,
        static_cast<size_t>(std::ceil((scrollY + viewportH) / kAppRowH)) + 1u);

    for (size_t pos = firstPos; pos < lastPos; ++pos) {
        const AndroidPackageEntry& entry = scan_.packages[filteredAppIndices_[pos]];
        const float top = m.listViewport.top + static_cast<float>(pos) * kAppRowH - scrollY;
        const D2D1_RECT_F rowR = D2D1::RectF(m.listViewport.left, top, m.listViewport.right, top + kAppRowH);

        const bool rowHovered = hasLastBounds_ && !brandDropdownOpen_ && (activeModal_ == ModalKind::None) &&
            draw::PointInRect(lastMouseX_, lastMouseY_, m.listViewport) &&
            draw::PointInRect(lastMouseX_, lastMouseY_, rowR);
        if (rowHovered) {
            ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::ROW_HOVER));
            ui.rt->FillRectangle(rowR, ui.brush);
        }
        draw::DrawLine(ui, rowR.left + 14.0f, rowR.bottom - 0.5f, rowR.right - 10.0f, rowR.bottom - 0.5f, Theme::ROW_DIVIDER, 1.0f);

        const AppRowButtons btns = ComputeAppRowButtons(rowR, entry);
        const float ix = rowR.left + 16.0f;
        const float maxTextRight = (std::max)(ix + 80.0f, btns.leftEdge);

        // Line 1: Friendly Name + Compact Pastel Badge(s)
        const std::wstring fallbackTitle = entry.friendlyName.empty() ? Utf8ToWide(entry.pkg) : std::wstring{};
        const std::wstring_view title = entry.friendlyName.empty()
            ? std::wstring_view(fallbackTitle)
            : std::wstring_view(entry.friendlyName);
        const float line1Top = rowR.top + 10.0f;
        const float line1Bot = line1Top + 21.0f;
        const float availW = (std::max)(40.0f, maxTextRight - ix);
        const float nameW = (std::min)(availW, draw::MeasureTextWidth(ui, title, ui.fontCardTitle, availW) + 4.0f);

        const bool isOff = (!entry.enabled || entry.uninstalledForUser);
        draw::DrawTextEllipsis(
            ui,
            title,
            ui.fontCardTitle,
            D2D1::RectF(ix, line1Top, ix + nameW, line1Bot),
            isOff ? Theme::TEXT_SECONDARY : Theme::HEADER_TITLE_DEEP,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        float badgeX = ix + nameW + 8.0f;
        const float badgeTop = line1Top + 1.0f;
        const float badgeBot = line1Bot - 1.0f;

        const bool isSensitive = IsPackageSensitiveWarning(entry);
        if (isSensitive) {
            constexpr std::wstring_view kLbl = L"Cảnh báo";
            const float bw = MeasureBadgeWidth(ui, kLbl, 14.0f);
            if (badgeX + bw <= maxTextRight) {
                const D2D1_RECT_F br = D2D1::RectF(badgeX, badgeTop, badgeX + bw, badgeBot);
                draw::DrawPastelBadge(ui, br, kLbl, Theme::STATUS_WARN_BG, Theme::STATUS_WARN, Theme::RADIUS_BADGE);
                badgeX = br.right + 6.0f;
            }
        } else {
            std::wstring_view catLbl;
            D2D1_COLOR_F catBg = Theme::BADGE_SYS_BG;
            D2D1_COLOR_F catFg = Theme::BADGE_SYS_TEXT;
            if (entry.category == AndroidAppCategory::AdBloat) {
                catLbl = L"Quảng cáo & Rác";
                catBg = Theme::STATUS_WARN_BG;
                catFg = Theme::STATUS_WARN;
            } else if (entry.category == AndroidAppCategory::GoogleService) {
                catLbl = L"Dịch vụ Google";
                catBg = Theme::BADGE_GOOGLE_BG;
                catFg = Theme::ACCENT_TEXT;
            } else if (entry.category == AndroidAppCategory::System) {
                catLbl = L"Hệ thống";
                catBg = Theme::BADGE_SYS_BG;
                catFg = Theme::BADGE_SYS_TEXT;
            }

            if (!catLbl.empty()) {
                const float bw = MeasureBadgeWidth(ui, catLbl, 14.0f);
                if (badgeX + bw <= maxTextRight) {
                    const D2D1_RECT_F br = D2D1::RectF(badgeX, badgeTop, badgeX + bw, badgeBot);
                    draw::DrawPastelBadge(ui, br, catLbl, catBg, catFg, Theme::RADIUS_BADGE);
                    badgeX = br.right + 6.0f;
                }
            }
        }

        if (isOff) {
            constexpr std::wstring_view kOffLbl = L"Đã tắt";
            const float bw = MeasureBadgeWidth(ui, kOffLbl, 14.0f);
            if (badgeX + bw <= maxTextRight) {
                const D2D1_RECT_F br = D2D1::RectF(badgeX, badgeTop, badgeX + bw, badgeBot);
                draw::DrawPastelBadge(ui, br, kOffLbl, Theme::BADGE_DISABLED_BG, Theme::BADGE_DISABLED_TEXT, Theme::RADIUS_BADGE);
            }
        }

        // Line 2: Package ID
        const std::wstring pkgW = Utf8ToWide(entry.pkg);
        draw::DrawTextEllipsis(
            ui,
            pkgW,
            ui.fontSmall,
            D2D1::RectF(ix, line1Bot + 2.0f, maxTextRight, rowR.bottom - 10.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Right Action Buttons (ALL rows actionable — sensitive items confirm once before applying!)
        const bool pending = busy_ || IsItemPending(entry.pkg);
        if (isOff) {
            DrawSoftOkButton(
                ui, btns.btnEnable, L"Bật lại",
                hover_.kind == HitKind::AppBtnEnable && hover_.index == static_cast<int>(pos),
                pressed_.kind == HitKind::AppBtnEnable && pressed_.index == static_cast<int>(pos),
                pending,
                Theme::RADIUS_CONTROL);
        } else {
            if (pending) {
                draw::FillRoundRect(ui, btns.btnDisable, Theme::RADIUS_CONTROL, Theme::BG_SURFACE_SUBTLE);
                draw::DrawRoundRect(ui, btns.btnDisable, Theme::RADIUS_CONTROL, Theme::BORDER_DEFAULT, 1.0f);
                draw::DrawTextClipped(
                    ui, L"Tắt", ui.fontSmall, btns.btnDisable, Theme::TEXT_MUTED,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            } else {
                draw::DrawSecondaryButton(
                    ui, btns.btnDisable, L"Tắt",
                    hover_.kind == HitKind::AppBtnDisable && hover_.index == static_cast<int>(pos),
                    pressed_.kind == HitKind::AppBtnDisable && pressed_.index == static_cast<int>(pos),
                    Theme::RADIUS_CONTROL);
            }

            DrawSoftDangerButton(
                ui, btns.btnUninstall, L"Gỡ",
                hover_.kind == HitKind::AppBtnUninstall && hover_.index == static_cast<int>(pos),
                pressed_.kind == HitKind::AppBtnUninstall && pressed_.index == static_cast<int>(pos),
                pending,
                Theme::RADIUS_CONTROL);
        }
    }
}

void EmulatorView::RenderServicesBasicList(const UiResources& ui, const LayoutMetrics& m) const {
    if (basicSvcRows_.empty()) {
        DrawViewportStatusMessage(ui, m.listViewport, L"Không tìm thấy dịch vụ nền nào đang hoạt động.");
        return;
    }

    const float scrollY = scroll_.CurrentY();
    const float viewportH = m.listViewport.bottom - m.listViewport.top;
    const float viewTop = scrollY;
    const float viewBot = scrollY + viewportH;

    for (size_t i = 0; i < basicSvcRows_.size(); ++i) {
        const BasicSvcDisplayRow& row = basicSvcRows_[i];
        if (row.yTop + row.height < viewTop) {
            continue;
        }
        if (row.yTop > viewBot) {
            break;
        }

        const float top = m.listViewport.top + row.yTop - scrollY;
        const D2D1_RECT_F rowR = D2D1::RectF(m.listViewport.left, top, m.listViewport.right, top + row.height);

        const bool rowHovered = hasLastBounds_ && !brandDropdownOpen_ && (activeModal_ == ModalKind::None) &&
            draw::PointInRect(lastMouseX_, lastMouseY_, m.listViewport) &&
            draw::PointInRect(lastMouseX_, lastMouseY_, rowR);

        if (!row.isChild) {
            // Parent group row (62px)
            const AndroidServiceGroup& grp = scan_.serviceGroups[row.groupIdx];
            if (rowHovered) {
                ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::ROW_HOVER));
                ui.rt->FillRectangle(rowR, ui.brush);
            }
            draw::DrawLine(ui, rowR.left + 14.0f, rowR.bottom - 0.5f, rowR.right - 10.0f, rowR.bottom - 0.5f, Theme::ROW_DIVIDER, 1.0f);

            const bool grpSensitive = IsServiceGroupSensitiveWarning(grp);
            const SvcGroupButtons btns = ComputeSvcGroupButtons(rowR);
            const float ix = rowR.left + 16.0f;
            const float maxTextRight = (std::max)(ix + 80.0f, btns.leftEdge);

            const float line1Top = rowR.top + 10.0f;
            const float line1Bot = line1Top + 21.0f;
            const std::wstring fallbackAppTitle = grp.appDisplayName.empty() ? Utf8ToWide(grp.packageName) : std::wstring{};
            const std::wstring_view appTitle = grp.appDisplayName.empty()
                ? std::wstring_view(fallbackAppTitle)
                : std::wstring_view(grp.appDisplayName);
            const float availW = (std::max)(40.0f, maxTextRight - ix);
            const float nameW = (std::min)(availW, draw::MeasureTextWidth(ui, appTitle, ui.fontCardTitle, availW) + 4.0f);

            draw::DrawTextEllipsis(
                ui, appTitle, ui.fontCardTitle,
                D2D1::RectF(ix, line1Top, ix + nameW, line1Bot),
                Theme::HEADER_TITLE_DEEP,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            float badgeX = ix + nameW + 8.0f;
            const std::wstring cntText = std::to_wstring((std::max)(0, grp.totalCount)) + L" dịch vụ";
            const float cntW = MeasureBadgeWidth(ui, cntText, 14.0f);
            if (badgeX + cntW <= maxTextRight) {
                const D2D1_RECT_F cntR = D2D1::RectF(badgeX, line1Top + 1.0f, badgeX + cntW, line1Bot - 1.0f);
                draw::DrawPastelBadge(ui, cntR, cntText, Theme::BADGE_SYS_BG, Theme::BADGE_SYS_TEXT, Theme::RADIUS_BADGE);
                badgeX = cntR.right + 6.0f;
            }
            if (grpSensitive) {
                constexpr std::wstring_view kWarn = L"Cảnh báo";
                const float ww = MeasureBadgeWidth(ui, kWarn, 14.0f);
                if (badgeX + ww <= maxTextRight) {
                    const D2D1_RECT_F wr = D2D1::RectF(badgeX, line1Top + 1.0f, badgeX + ww, line1Bot - 1.0f);
                    draw::DrawPastelBadge(ui, wr, kWarn, Theme::STATUS_WARN_BG, Theme::STATUS_WARN, Theme::RADIUS_BADGE);
                }
            }

            draw::DrawTextEllipsis(
                ui,
                Utf8ToWide(grp.packageName),
                ui.fontSmall,
                D2D1::RectF(ix, line1Bot + 2.0f, maxTextRight, rowR.bottom - 10.0f),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            const bool grpPending = busy_ || IsItemPending(GroupKey(grp.packageName)) || IsItemPending(grp.packageName);

            // Button 1: Dừng
            if (grpPending) {
                draw::FillRoundRect(ui, btns.btnStop, Theme::RADIUS_CONTROL, Theme::BG_SURFACE_SUBTLE);
                draw::DrawRoundRect(ui, btns.btnStop, Theme::RADIUS_CONTROL, Theme::BORDER_DEFAULT, 1.0f);
                draw::DrawTextClipped(
                    ui, L"Dừng", ui.fontSmall, btns.btnStop, Theme::TEXT_MUTED,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            } else {
                draw::DrawSecondaryButton(
                    ui, btns.btnStop, L"Dừng",
                    hover_.kind == HitKind::SvcGroupStop && hover_.index == static_cast<int>(i),
                    pressed_.kind == HitKind::SvcGroupStop && pressed_.index == static_cast<int>(i),
                    Theme::RADIUS_CONTROL);
            }

            // Button 2: Tắt
            DrawSoftDangerButton(
                ui, btns.btnDisable, L"Tắt",
                hover_.kind == HitKind::SvcGroupDisable && hover_.index == static_cast<int>(i),
                pressed_.kind == HitKind::SvcGroupDisable && pressed_.index == static_cast<int>(i),
                grpPending,
                Theme::RADIUS_CONTROL);

            // Button 3: 30x30 Chevron Toggle
            const bool expanded = expandedServiceGroups_.find(grp.packageName) != expandedServiceGroups_.end();
            const bool chevHov = (hover_.kind == HitKind::SvcGroupToggleExpand && hover_.index == static_cast<int>(i));
            draw::FillRoundRect(
                ui, btns.btnChevron, Theme::RADIUS_CONTROL,
                chevHov ? Theme::BTN_SEC_HOVER_BG : Theme::BTN_SEC_BG);
            draw::DrawRoundRect(ui, btns.btnChevron, Theme::RADIUS_CONTROL, Theme::BTN_SEC_BORDER, 1.0f);
            const D2D1_RECT_F chevInner = D2D1::RectF(
                btns.btnChevron.left + 8.0f, btns.btnChevron.top + 8.0f,
                btns.btnChevron.right - 8.0f, btns.btnChevron.bottom - 8.0f);
            icons::DrawChevronMini(ui, chevInner, expanded, Theme::BTN_SEC_TEXT);
        } else {
            // Expanded child service row (52px, 20px left indent, #F6FAFF bg)
            const AndroidServiceEntry& svc = scan_.serviceGroups[row.groupIdx].services[row.childIdx];
            ui.brush->SetColor(draw::ApplyContentAlpha(ui, rowHovered ? Theme::ROW_HOVER : Theme::ROW_CHILD_BG));
            ui.rt->FillRectangle(rowR, ui.brush);

            // Subtle 2px sky-blue hierarchy rail
            draw::FillRoundRect(
                ui,
                D2D1::RectF(rowR.left + 20.0f, rowR.top + 8.0f, rowR.left + 22.0f, rowR.bottom - 8.0f),
                1.0f,
                Theme::BORDER_ACTIVE);
            draw::DrawLine(ui, rowR.left + 20.0f, rowR.bottom - 0.5f, rowR.right - 10.0f, rowR.bottom - 0.5f, Theme::ROW_DIVIDER, 1.0f);

            const SvcItemButtons btns = ComputeSvcItemButtons(rowR, svc, true);
            const float ix = rowR.left + 32.0f;
            const float maxTextRight = (std::max)(ix + 80.0f, btns.leftEdge);

            const float line1Top = rowR.top + 7.0f;
            const float line1Bot = line1Top + 19.0f;
            const std::wstring shortW = Utf8ToWide(svc.shortName.empty() ? svc.fullClassName : svc.shortName);
            const float availW = (std::max)(40.0f, maxTextRight - ix);
            const float nameW = (std::min)(availW, draw::MeasureTextWidth(ui, shortW, ui.fontBody, availW) + 4.0f);

            draw::DrawTextEllipsis(
                ui, shortW, ui.fontBody,
                D2D1::RectF(ix, line1Top, ix + nameW, line1Bot),
                svc.disabled ? Theme::TEXT_SECONDARY : Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            const bool childSensitive = IsServiceItemSensitiveWarning(svc);
            if (childSensitive) {
                constexpr std::wstring_view kLbl = L"Cảnh báo";
                const float bw = MeasureBadgeWidth(ui, kLbl, 14.0f);
                if (ix + nameW + 8.0f + bw <= maxTextRight) {
                    const D2D1_RECT_F br = D2D1::RectF(ix + nameW + 8.0f, line1Top + 1.0f, ix + nameW + 8.0f + bw, line1Bot - 1.0f);
                    draw::DrawPastelBadge(ui, br, kLbl, Theme::STATUS_WARN_BG, Theme::STATUS_WARN, Theme::RADIUS_BADGE);
                }
            } else if (svc.disabled) {
                constexpr std::wstring_view kLbl = L"Đã tắt";
                const float bw = MeasureBadgeWidth(ui, kLbl, 14.0f);
                if (ix + nameW + 8.0f + bw <= maxTextRight) {
                    const D2D1_RECT_F br = D2D1::RectF(ix + nameW + 8.0f, line1Top + 1.0f, ix + nameW + 8.0f + bw, line1Bot - 1.0f);
                    draw::DrawPastelBadge(ui, br, kLbl, Theme::BADGE_DISABLED_BG, Theme::BADGE_DISABLED_TEXT, Theme::RADIUS_BADGE);
                }
            }

            draw::DrawTextEllipsis(
                ui,
                Utf8ToWide(svc.fullClassName),
                ui.fontBadge,
                D2D1::RectF(ix, line1Bot + 1.0f, maxTextRight, rowR.bottom - 7.0f),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            const bool pending = busy_ || IsItemPending(ServiceKey(svc.packageName, svc.fullClassName)) ||
                IsItemPending(GroupKey(svc.packageName));
            if (svc.disabled) {
                DrawSoftOkButton(
                    ui, btns.btnEnable, L"Bật lại",
                    hover_.kind == HitKind::SvcChildEnable && hover_.index == static_cast<int>(i),
                    pressed_.kind == HitKind::SvcChildEnable && pressed_.index == static_cast<int>(i),
                    pending,
                    Theme::RADIUS_CONTROL);
            } else {
                if (pending) {
                    draw::FillRoundRect(ui, btns.btnStop, Theme::RADIUS_CONTROL, Theme::BG_SURFACE_SUBTLE);
                    draw::DrawRoundRect(ui, btns.btnStop, Theme::RADIUS_CONTROL, Theme::BORDER_DEFAULT, 1.0f);
                    draw::DrawTextClipped(
                        ui, L"Dừng", ui.fontSmall, btns.btnStop, Theme::TEXT_MUTED,
                        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                } else {
                    draw::DrawSecondaryButton(
                        ui, btns.btnStop, L"Dừng",
                        hover_.kind == HitKind::SvcChildStop && hover_.index == static_cast<int>(i),
                        pressed_.kind == HitKind::SvcChildStop && pressed_.index == static_cast<int>(i),
                        Theme::RADIUS_CONTROL);
                }
                DrawSoftDangerButton(
                    ui, btns.btnDisable, L"Tắt",
                    hover_.kind == HitKind::SvcChildDisable && hover_.index == static_cast<int>(i),
                    pressed_.kind == HitKind::SvcChildDisable && pressed_.index == static_cast<int>(i),
                    pending,
                    Theme::RADIUS_CONTROL);
            }
        }
    }
}

void EmulatorView::RenderServicesAdvancedList(const UiResources& ui, const LayoutMetrics& m) const {
    if (filteredAdvSvcIndices_.empty()) {
        DrawViewportStatusMessage(ui, m.listViewport, L"Không có dịch vụ nền nào khớp với từ khóa tìm kiếm.");
        return;
    }

    const float scrollY = scroll_.CurrentY();
    const float viewportH = m.listViewport.bottom - m.listViewport.top;
    const size_t total = filteredAdvSvcIndices_.size();
    const size_t firstPos = static_cast<size_t>((std::max)(0.0f, std::floor(scrollY / kSvcAdvRowH)));
    const size_t lastPos = (std::min)(
        total,
        static_cast<size_t>(std::ceil((scrollY + viewportH) / kSvcAdvRowH)) + 1u);

    for (size_t pos = firstPos; pos < lastPos; ++pos) {
        const AndroidServiceEntry& svc = scan_.services[filteredAdvSvcIndices_[pos]];
        const float top = m.listViewport.top + static_cast<float>(pos) * kSvcAdvRowH - scrollY;
        const D2D1_RECT_F rowR = D2D1::RectF(m.listViewport.left, top, m.listViewport.right, top + kSvcAdvRowH);

        const bool rowHovered = hasLastBounds_ && !brandDropdownOpen_ && (activeModal_ == ModalKind::None) &&
            draw::PointInRect(lastMouseX_, lastMouseY_, m.listViewport) &&
            draw::PointInRect(lastMouseX_, lastMouseY_, rowR);
        if (rowHovered) {
            ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::ROW_HOVER));
            ui.rt->FillRectangle(rowR, ui.brush);
        }
        draw::DrawLine(ui, rowR.left + 14.0f, rowR.bottom - 0.5f, rowR.right - 10.0f, rowR.bottom - 0.5f, Theme::ROW_DIVIDER, 1.0f);

        const SvcItemButtons btns = ComputeSvcItemButtons(rowR, svc, false);
        const float ix = rowR.left + 16.0f;
        const float maxTextRight = (std::max)(ix + 80.0f, btns.leftEdge);

        const float line1Top = rowR.top + 10.0f;
        const float line1Bot = line1Top + 21.0f;
        const std::wstring shortW = Utf8ToWide(svc.shortName.empty() ? svc.fullClassName : svc.shortName);
        const float availW = (std::max)(40.0f, maxTextRight - ix);
        const float nameW = (std::min)(availW, draw::MeasureTextWidth(ui, shortW, ui.fontCardTitle, availW) + 4.0f);

        draw::DrawTextEllipsis(
            ui, shortW, ui.fontCardTitle,
            D2D1::RectF(ix, line1Top, ix + nameW, line1Bot),
            svc.disabled ? Theme::TEXT_SECONDARY : Theme::HEADER_TITLE_DEEP,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const bool advSensitive = IsServiceItemSensitiveWarning(svc);
        if (advSensitive) {
            constexpr std::wstring_view kLbl = L"Cảnh báo";
            const float bw = MeasureBadgeWidth(ui, kLbl, 14.0f);
            if (ix + nameW + 8.0f + bw <= maxTextRight) {
                const D2D1_RECT_F br = D2D1::RectF(ix + nameW + 8.0f, line1Top + 1.0f, ix + nameW + 8.0f + bw, line1Bot - 1.0f);
                draw::DrawPastelBadge(ui, br, kLbl, Theme::STATUS_WARN_BG, Theme::STATUS_WARN, Theme::RADIUS_BADGE);
            }
        } else if (svc.disabled) {
            constexpr std::wstring_view kLbl = L"Đã tắt";
            const float bw = MeasureBadgeWidth(ui, kLbl, 14.0f);
            if (ix + nameW + 8.0f + bw <= maxTextRight) {
                const D2D1_RECT_F br = D2D1::RectF(ix + nameW + 8.0f, line1Top + 1.0f, ix + nameW + 8.0f + bw, line1Bot - 1.0f);
                draw::DrawPastelBadge(ui, br, kLbl, Theme::BADGE_DISABLED_BG, Theme::BADGE_DISABLED_TEXT, Theme::RADIUS_BADGE);
            }
        }

        const std::wstring pkgW = Utf8ToWide(svc.packageName);
        const std::wstring line2 = svc.appDisplayName.empty()
            ? pkgW
            : (svc.appDisplayName + L" - " + pkgW);
        draw::DrawTextEllipsis(
            ui,
            line2,
            ui.fontSmall,
            D2D1::RectF(ix, line1Bot + 2.0f, maxTextRight, rowR.bottom - 10.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const bool pending = busy_ || IsItemPending(ServiceKey(svc.packageName, svc.fullClassName)) ||
            IsItemPending(GroupKey(svc.packageName));
        if (svc.disabled) {
            DrawSoftOkButton(
                ui, btns.btnEnable, L"Bật lại",
                hover_.kind == HitKind::SvcAdvEnable && hover_.index == static_cast<int>(pos),
                pressed_.kind == HitKind::SvcAdvEnable && pressed_.index == static_cast<int>(pos),
                pending,
                Theme::RADIUS_CONTROL);
        } else {
            if (pending) {
                draw::FillRoundRect(ui, btns.btnStop, Theme::RADIUS_CONTROL, Theme::BG_SURFACE_SUBTLE);
                draw::DrawRoundRect(ui, btns.btnStop, Theme::RADIUS_CONTROL, Theme::BORDER_DEFAULT, 1.0f);
                draw::DrawTextClipped(
                    ui, L"Dừng", ui.fontSmall, btns.btnStop, Theme::TEXT_MUTED,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            } else {
                draw::DrawSecondaryButton(
                    ui, btns.btnStop, L"Dừng",
                    hover_.kind == HitKind::SvcAdvStop && hover_.index == static_cast<int>(pos),
                    pressed_.kind == HitKind::SvcAdvStop && pressed_.index == static_cast<int>(pos),
                    Theme::RADIUS_CONTROL);
            }
            DrawSoftDangerButton(
                ui, btns.btnDisable, L"Tắt",
                hover_.kind == HitKind::SvcAdvDisable && hover_.index == static_cast<int>(pos),
                pressed_.kind == HitKind::SvcAdvDisable && pressed_.index == static_cast<int>(pos),
                pending,
                Theme::RADIUS_CONTROL);
        }
    }
}

void EmulatorView::RenderBottomFade(const UiResources& ui, const LayoutMetrics& m) const {
    if (!ui.rt || !brBottomFade_ || m.maxScroll <= 0.5f) {
        return;
    }
    const float remaining = m.maxScroll - scroll_.CurrentY();
    if (remaining <= 1.0f) {
        return;
    }
    const float fadeStrength = (std::clamp)(remaining / 24.0f, 0.0f, 1.0f);
    const float alphaScale = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f) * fadeStrength;
    if (alphaScale <= 0.005f) {
        return;
    }

    const D2D1_RECT_F fadeRect = D2D1::RectF(
        m.listViewport.left,
        (std::max)(m.listViewport.top, m.listViewport.bottom - kBottomFadeHeight),
        m.listViewport.right,
        m.listViewport.bottom);

    brBottomFade_->SetStartPoint(D2D1::Point2F(fadeRect.left, fadeRect.top));
    brBottomFade_->SetEndPoint(D2D1::Point2F(fadeRect.left, fadeRect.bottom));
    brBottomFade_->SetOpacity(alphaScale);
    ui.rt->FillRectangle(fadeRect, brBottomFade_);
}

void EmulatorView::RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const {
    if (m.maxScroll <= 0.5f) {
        return;
    }
    const bool expanded = draggingScrollbar_ || (hover_.kind == HitKind::ScrollbarThumb);
    const float barW = expanded ? kScrollbarWidthHover : kScrollbarWidth;
    const D2D1_RECT_F thumbR = D2D1::RectF(
        m.scrollThumbRect.right - barW,
        m.scrollThumbRect.top,
        m.scrollThumbRect.right,
        m.scrollThumbRect.bottom);
    const D2D1_COLOR_F thumbCol = draggingScrollbar_
        ? Theme::SCROLL_THUMB_DRAG
        : (hover_.kind == HitKind::ScrollbarThumb ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
    draw::FillRoundRect(ui, thumbR, barW * 0.5f, thumbCol);
}

void EmulatorView::RenderBrandPopup(const UiResources& ui, const LayoutMetrics& m) const {
    draw::FillRoundRect(ui, m.brandPopupRect, 10.0f, Theme::BG_CARD);
    draw::DrawRoundRect(ui, m.brandPopupRect, 10.0f, Theme::BORDER_ACTIVE, 1.0f);

    for (int i = 0; i < kEmulatorBrandCount; ++i) {
        const EmulatorBrand b = (i == 0) ? EmulatorBrand::BlueStacks5 : EmulatorBrand::MsiAppPlayer;
        const EmulatorProfile& prof = discovery_.profiles[i];
        const D2D1_RECT_F& itemR = m.brandPopupItems[i];
        const bool selected = (b == selectedBrand_);
        const bool hovered = (hover_.kind == HitKind::BrandPopupItem && hover_.index == i);

        if (selected) {
            draw::FillRoundRect(ui, itemR, 7.0f, Theme::ACCENT_SOFT_BG);
        } else if (hovered) {
            draw::FillRoundRect(ui, itemR, 7.0f, Theme::ROW_HOVER);
        }

        const float cy = (itemR.top + itemR.bottom) * 0.5f;
        draw::FillCircle(
            ui, itemR.left + 12.0f, cy, 3.6f,
            prof.installed ? Theme::STATUS_OK : Theme::EMU_DISCONNECTED_DOT);

        draw::DrawTextClipped(
            ui,
            EmulatorBrandDisplayName(b),
            selected ? ui.fontCardTitle : ui.fontBody,
            D2D1::RectF(itemR.left + 22.0f, itemR.top, itemR.right - 8.0f, itemR.bottom),
            selected ? Theme::SIDEBAR_ACTIVE_TEXT : Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

void EmulatorView::RenderConfirmModal(const UiResources& ui,
                                      const D2D1_RECT_F& bounds,
                                      const LayoutMetrics& m) const {
    // Solid translucent scrim (Theme::MODAL_SCRIM_LIGHT, ZERO PushLayer!)
    const D2D1_COLOR_F dimCol = draw::ApplyContentAlpha(ui, Theme::MODAL_SCRIM_LIGHT);
    if (dimCol.a > 0.001f) {
        ui.brush->SetColor(dimCol);
        ui.rt->FillRectangle(bounds, ui.brush);
    }

    const D2D1_RECT_F& mr = m.modalRect;
    draw::FillRoundRect(ui, mr, 16.0f, Theme::BG_CARD);
    draw::DrawRoundRect(ui, mr, 16.0f, Theme::TOAST_BORDER, 1.0f);

    const float ix = mr.left + 20.0f;
    const float ir = mr.right - 20.0f;

    std::wstring title;
    std::wstring message;
    std::wstring cancelLbl = L"Hủy bỏ";
    std::wstring confirmLbl;
    const bool isDanger = (activeModal_ == ModalKind::ConfirmUninstallUserApp ||
                           activeModal_ == ModalKind::ConfirmSensitiveAction);

    if (activeModal_ == ModalKind::ConfirmRestore) {
        title = L"Khôi phục cài đặt gốc giả lập?";
        message = L"Sẽ bật lại toàn bộ ứng dụng/dịch vụ đã tắt, khôi phục hoạt ảnh Android và gỡ ưu tiên GPU — không can thiệp tệp cấu hình giả lập.";
        confirmLbl = L"Xác nhận khôi phục";
    } else if (activeModal_ == ModalKind::ConfirmForceRestartHung) {
        title = L"Giải cứu giả lập đang treo";
        message = !pendingRestartDetail_.empty()
            ? pendingRestartDetail_
            : L"Phát hiện giả lập đang treo không phản hồi ADB. Đóng sạch tiến trình treo, xả RAM đệm và khởi động lại BlueStacks?";
        cancelLbl = L"Hủy";
        confirmLbl = L"Khởi động lại sạch";
    } else if (activeModal_ == ModalKind::ConfirmSensitiveAction) {
        const std::wstring target = pendingSensLabel_.empty() ? Utf8ToWide(pendingSensPkg_) : pendingSensLabel_;
        title = L"Xác nhận thao tác mục nhạy cảm?";
        message = L"Mục \"" + target + L"\" thuộc nhóm hệ thống/GMS/khởi động. Dừng, tắt hoặc gỡ nhầm có thể gây mất mạng Google Play hoặc lỗi giao diện Android.\nSora đã tự sao lưu — nếu gặp lỗi, bấm Sửa lỗi khởi động hoặc Khôi phục để hoàn tác 100%.";
        confirmLbl = L"Tôi hiểu & Thực hiện";
    } else {
        title = L"Gỡ cài đặt " + (modalUninstallName_.empty() ? Utf8ToWide(modalUninstallPkg_) : modalUninstallName_) + L"?";
        message = L"Ứng dụng người dùng này cùng dữ liệu cục bộ của nó trên giả lập sẽ bị gỡ bỏ. Bạn có chắc chắn muốn tiếp tục?";
        confirmLbl = L"Xác nhận gỡ";
    }

    draw::DrawTextClipped(
        ui, title, ui.fontHeading,
        D2D1::RectF(ix, mr.top + 20.0f, ir, mr.top + 44.0f),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    const float divY = mr.top + 54.0f;
    draw::DrawLine(ui, mr.left + 1.0f, divY, mr.right - 1.0f, divY, Theme::DIVIDER_SOFT, 1.0f);

    draw::DrawTextClipped(
        ui, message, ui.fontBody,
        D2D1::RectF(ix, divY + 14.0f, ir, m.modalCancelRect.top - 14.0f),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);

    draw::DrawSecondaryButton(
        ui, m.modalCancelRect, cancelLbl,
        hover_.kind == HitKind::ModalCancel,
        pressed_.kind == HitKind::ModalCancel,
        Theme::RADIUS_PRIMARY_BTN);

    if (isDanger) {
        DrawSoftDangerButton(
            ui, m.modalConfirmRect, confirmLbl,
            hover_.kind == HitKind::ModalConfirm,
            pressed_.kind == HitKind::ModalConfirm,
            false,
            Theme::RADIUS_PRIMARY_BTN);
    } else {
        ID2D1LinearGradientBrush* btnBr = (pressed_.kind == HitKind::ModalConfirm)
            ? brPrimaryBtnPressed_
            : ((hover_.kind == HitKind::ModalConfirm) ? brPrimaryBtnHover_ : brPrimaryBtn_);
        FillRoundRectCached(ui, btnBr, m.modalConfirmRect, Theme::RADIUS_PRIMARY_BTN, Theme::BTN_PRIMARY_TOP);
        draw::DrawTextClipped(
            ui, confirmLbl, ui.fontSmall, m.modalConfirmRect, Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

bool EmulatorView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    const bool inBounds = draw::PointInRect(x, y, bounds);
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(bounds);
    if (m.showMgmtCard) {
        scroll_.SetMaxScroll(m.maxScroll);
    }

    if (draggingScrollbar_) {
        if (m.showMgmtCard && m.maxScroll > 0.5f) {
            const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
            const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
            const float travel = (std::max)(1.0f, trackH - thumbH);
            const float desiredTop = (std::clamp)(y - dragGrabOffsetY_, m.scrollTrackRect.top, m.scrollTrackRect.top + travel);
            const float desiredY = ((desiredTop - m.scrollTrackRect.top) / travel) * m.maxScroll;
            const float prevY = scroll_.CurrentY();
            scroll_.SetDragTarget(desiredY);
            return std::fabs(scroll_.CurrentY() - prevY) >= 0.1f;
        }
        draggingScrollbar_ = false;
        return false;
    }

    const HitResult prev = hover_;
    const int prevListRow = hoveredListRow_;
    if (inBounds) {
        hover_ = HitTest(x, y, m);
        hoveredListRow_ = HitTestListRow(x, y, m);
    } else {
        hover_ = {};
        hoveredListRow_ = -1;
    }

    return (hover_.kind != prev.kind) || (hover_.index != prev.index) ||
           (hoveredListRow_ != prevListRow);
}

bool EmulatorView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;
    pressed_ = {};

    if (!draw::PointInRect(x, y, bounds)) {
        bool dirty = false;
        if (portFocused_ || searchFocused_ || brandDropdownOpen_) {
            portFocused_ = false;
            searchFocused_ = false;
            brandDropdownOpen_ = false;
            dirty = true;
        }
        return dirty;
    }

    const LayoutMetrics m = ComputeLayout(bounds);
    const HitResult h = HitTest(x, y, m);

    if (activeModal_ != ModalKind::None) {
        pressed_ = h;
        hover_ = h;
        return true;
    }

    if (brandDropdownOpen_) {
        if (h.kind == HitKind::BrandPopupItem || h.kind == HitKind::DropBrand) {
            pressed_ = h;
            hover_ = h;
            return true;
        }
        brandDropdownOpen_ = false;
        hover_ = HitTest(x, y, m);
        return true;
    }

    const bool wantsPort = (h.kind == HitKind::PortInput);
    const bool wantsSearch = m.showMgmtCard && (h.kind == HitKind::SearchBox);
    const bool focusChanged = (wantsPort != portFocused_) || (wantsSearch != searchFocused_);
    portFocused_ = wantsPort;
    searchFocused_ = wantsSearch;

    if (h.kind == HitKind::ScrollbarThumb && m.showMgmtCard && m.maxScroll > 0.5f) {
        draggingScrollbar_ = true;
        dragGrabOffsetY_ = y - m.scrollThumbRect.top;
        pressed_ = h;
        hover_ = h;
        return true;
    }
    if (h.kind == HitKind::ScrollbarTrack && m.showMgmtCard && m.maxScroll > 0.5f) {
        scroll_.SetMaxScroll(m.maxScroll);
        const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float travel = (std::max)(1.0f, trackH - thumbH);
        const float desiredTop = (std::clamp)(y - thumbH * 0.5f, m.scrollTrackRect.top, m.scrollTrackRect.top + travel);
        const float desiredY = ((desiredTop - m.scrollTrackRect.top) / travel) * m.maxScroll;
        scroll_.SetDragTarget(desiredY);
        draggingScrollbar_ = true;
        dragGrabOffsetY_ = thumbH * 0.5f;
        return true;
    }

    if (h.kind != HitKind::None) {
        pressed_ = h;
        hover_ = h;
        return true;
    }
    return focusChanged;
}

bool EmulatorView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    if (draggingScrollbar_) {
        draggingScrollbar_ = false;
        pressed_ = {};
        return true;
    }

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

    const std::wstring instId = GetSelectedInstanceId();
    const int port = GetPort();

    switch (wasPressed.kind) {
        case HitKind::ModalCancel:
        case HitKind::ModalBackdrop:
            activeModal_ = ModalKind::None;
            break;

        case HitKind::ModalConfirm: {
            const ModalKind kind = activeModal_;
            activeModal_ = ModalKind::None;
            if (busy_) {
                break;
            }
            if (kind == ModalKind::ConfirmRestore) {
                if (onRestoreOriginals_) {
                    onRestoreOriginals_(selectedBrand_, instId, port);
                }
            } else if (kind == ModalKind::ConfirmUninstallUserApp) {
                if (onUninstallPackage_ && !modalUninstallPkg_.empty()) {
                    onUninstallPackage_(selectedBrand_, instId, port, modalUninstallPkg_, modalUninstallName_, modalUninstallIsSystem_, false);
                }
            } else if (kind == ModalKind::ConfirmForceRestartHung) {
                if (onConfirmForceRestart_) {
                    onConfirmForceRestart_(selectedBrand_, pendingRestartExePath_);
                }
            } else if (kind == ModalKind::ConfirmSensitiveAction) {
                DispatchPendingSensitiveAction(instId, port);
            }
            break;
        }

        case HitKind::DropBrand:
            brandDropdownOpen_ = !brandDropdownOpen_;
            break;

        case HitKind::BrandPopupItem: {
            brandDropdownOpen_ = false;
            const EmulatorBrand nextBrand = (wasPressed.index == 1)
                ? EmulatorBrand::MsiAppPlayer
                : EmulatorBrand::BlueStacks5;
            if (nextBrand != selectedBrand_) {
                selectedBrand_ = nextBrand;
                SyncPortFromProfile();
                if (onBrandChanged_) {
                    onBrandChanged_(selectedBrand_);
                }
            }
            break;
        }

        case HitKind::BtnScanPort:
            if (!busy_ && onScanPort_) {
                onScanPort_(selectedBrand_, instId);
            }
            break;

        case HitKind::BtnConnectOrRescan:
            if (!busy_ && connState_ != EmuConnectionState::Checking && onConnectAndScan_) {
                onConnectAndScan_(selectedBrand_, instId, port);
            }
            break;

        case HitKind::BtnDisconnect:
            if (!busy_ && connState_ == EmuConnectionState::Connected && onDisconnect_) {
                onDisconnect_(selectedBrand_, port);
            }
            break;

        case HitKind::BtnAutoOptimize:
            if (!busy_ && connState_ == EmuConnectionState::Connected && onAutoOptimize_) {
                onAutoOptimize_(selectedBrand_, instId, port, scan_.packages, scan_.services);
            }
            break;

        case HitKind::BtnRestore:
            if (!busy_) {
                activeModal_ = ModalKind::ConfirmRestore;
            }
            break;

        case HitKind::BtnFixStartup:
            if (!busy_ && onFixStartup_) {
                onFixStartup_(selectedBrand_, instId, port);
            }
            break;

        case HitKind::BtnPurgeAndroidRam:
            if (!busy_ && onPurgeAndroidRam_) {
                onPurgeAndroidRam_(selectedBrand_, instId, port);
            }
            break;

        case HitKind::SegApps:
            SetActiveMgmtTab(0);
            break;

        case HitKind::SegServices:
            SetActiveMgmtTab(1);
            break;

        case HitKind::SegDeepTweaks:
            SetActiveMgmtTab(2);
            break;

        case HitKind::DeepTweakCard: {
            if (wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < deepTweaks_.size()) {
                const EmulatorDeepTweakItem& item = deepTweaks_[static_cast<size_t>(wasPressed.index)];
                if (IsDeepTweakToggleable(item) && onToggleDeepTweak_) {
                    onToggleDeepTweak_(selectedBrand_, instId, port, item.id, item.title, !item.enabled);
                }
            }
            break;
        }
        case HitKind::BtnRunRecommended:
            if (!busy_ && onRunRecommended_) onRunRecommended_(selectedBrand_, instId, port, scan_.packages);
            break;
        case HitKind::BtnRestoreRecommended:
            if (!busy_ && onRestoreRecommended_) onRestoreRecommended_(selectedBrand_, instId, port);
            break;
        case HitKind::ResDpiPreset:
            if (!busy_ && onSetResDpiPreset_) {
                if (wasPressed.index == 0) onSetResDpiPreset_(selectedBrand_, instId, port, L"", 0);
                else if (wasPressed.index == 1) onSetResDpiPreset_(selectedBrand_, instId, port, L"960x540", 160);
                else if (wasPressed.index == 2) onSetResDpiPreset_(selectedBrand_, instId, port, L"1280x720", 240);
                else if (wasPressed.index == 3) onSetResDpiPreset_(selectedBrand_, instId, port, L"1600x900", 240);
            }
            break;
        case HitKind::PointerSpeedPill:
            if (!busy_ && onSetPointerSpeed_) onSetPointerSpeed_(selectedBrand_, instId, port, wasPressed.index);
            break;
        case HitKind::StrictBgCapPill:
            if (!busy_ && onSetStrictBgCap_) onSetStrictBgCap_(selectedBrand_, instId, port, wasPressed.index);
            break;
        case HitKind::BtnMaintLogTrim:
            if (!busy_ && onRunMaintenance_) onRunMaintenance_(selectedBrand_, instId, port, false);
            break;
        case HitKind::BtnMaintDexopt:
            if (!busy_ && onRunMaintenance_) onRunMaintenance_(selectedBrand_, instId, port, true);
            break;
        case HitKind::ConfFpsPill:
            if (confLoaded_ && !confState_.emulatorRunning) { confState_.maxFps = wasPressed.index; confState_.highFps = (wasPressed.index > 60); }
            break;
        case HitKind::ConfCpuMinus:
            if (confLoaded_ && !confState_.emulatorRunning) confState_.cpus = (std::max)(2, confState_.cpus - 1);
            break;
        case HitKind::ConfCpuPlus:
            if (confLoaded_ && !confState_.emulatorRunning) confState_.cpus = (std::min)(confState_.maxSafeCpus, confState_.cpus + 1);
            break;
        case HitKind::ConfRamMinus:
            if (confLoaded_ && !confState_.emulatorRunning) confState_.ramMb = (std::max)(2048, confState_.ramMb - 512);
            break;
        case HitKind::ConfRamPlus:
            if (confLoaded_ && !confState_.emulatorRunning) confState_.ramMb = (std::min)(confState_.maxSafeRamMb, confState_.ramMb + 512);
            break;
        case HitKind::ConfPromoToggle:
            if (confLoaded_ && !confState_.emulatorRunning) confState_.disablePromo = !confState_.disablePromo;
            break;
        case HitKind::ConfBtnRead:
            if (!busy_ && onReadConf_) onReadConf_(selectedBrand_, instId);
            break;
        case HitKind::ConfBtnApply:
            if (!busy_ && confLoaded_ && !confState_.emulatorRunning && onApplyConf_) {
                onApplyConf_(selectedBrand_, instId, confState_.highFps, confState_.maxFps,
                             confState_.cpus, confState_.ramMb, confState_.disablePromo);
            }
            break;
        case HitKind::ConfBtnRestore:
            if (!busy_ && confState_.hasBackup && !confState_.emulatorRunning && onRestoreConfOrig_) {
                onRestoreConfOrig_(selectedBrand_, instId);
            }
            break;

        case HitKind::SubFilterPill:
            if (activeMgmtTab_ == 0) {
                if (wasPressed.index >= 0 && wasPressed.index < kAppFilterCount && wasPressed.index != appFilterIdx_) {
                    appFilterIdx_ = wasPressed.index;
                    scroll_.ResetToTop();
                    RebuildFilteredApps();
                }
            } else {
                if (wasPressed.index >= 0 && wasPressed.index < kSvcFilterCount && wasPressed.index != svcFilterIdx_) {
                    svcFilterIdx_ = wasPressed.index;
                    scroll_.ResetToTop();
                    RebuildFilteredServices();
                }
            }
            break;

        case HitKind::SearchClear:
            if (!searchQuery_.empty()) {
                searchQuery_.clear();
                scroll_.ResetToTop();
                RebuildActiveList();
            }
            searchFocused_ = true;
            break;

        case HitKind::AppBtnDisable:
        case HitKind::AppBtnEnable: {
            if (wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < filteredAppIndices_.size()) {
                const AndroidPackageEntry& entry = scan_.packages[filteredAppIndices_[static_cast<size_t>(wasPressed.index)]];
                if (!busy_ && !IsItemPending(entry.pkg) && onTogglePackage_) {
                    const bool targetEnable = (wasPressed.kind == HitKind::AppBtnEnable);
                    if (!targetEnable && IsPackageSensitiveWarning(entry)) {
                        pendingSensKind_ = PendingSensitiveKind::AppDisable;
                        pendingSensPkg_ = entry.pkg;
                        pendingSensClass_.clear();
                        pendingSensLabel_ = entry.friendlyName;
                        pendingSensIsSystem_ = entry.isSystem;
                        pendingSensServices_.clear();
                        activeModal_ = ModalKind::ConfirmSensitiveAction;
                    } else {
                        onTogglePackage_(selectedBrand_, instId, port, entry.pkg, entry.friendlyName, targetEnable, false);
                    }
                }
            }
            break;
        }

        case HitKind::AppBtnUninstall: {
            if (wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < filteredAppIndices_.size()) {
                const AndroidPackageEntry& entry = scan_.packages[filteredAppIndices_[static_cast<size_t>(wasPressed.index)]];
                if (!busy_ && !IsItemPending(entry.pkg)) {
                    if (IsPackageSensitiveWarning(entry)) {
                        pendingSensKind_ = PendingSensitiveKind::AppUninstall;
                        pendingSensPkg_ = entry.pkg;
                        pendingSensClass_.clear();
                        pendingSensLabel_ = entry.friendlyName;
                        pendingSensIsSystem_ = entry.isSystem;
                        pendingSensServices_.clear();
                        activeModal_ = ModalKind::ConfirmSensitiveAction;
                    } else if (!entry.isSystem) {
                        modalUninstallPkg_ = entry.pkg;
                        modalUninstallName_ = entry.friendlyName;
                        modalUninstallIsSystem_ = false;
                        activeModal_ = ModalKind::ConfirmUninstallUserApp;
                    } else if (onUninstallPackage_) {
                        onUninstallPackage_(selectedBrand_, instId, port, entry.pkg, entry.friendlyName, true, false);
                    }
                }
            }
            break;
        }

        case HitKind::SvcGroupToggleExpand: {
            if (wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < basicSvcRows_.size()) {
                const BasicSvcDisplayRow& row = basicSvcRows_[static_cast<size_t>(wasPressed.index)];
                if (!row.isChild && row.groupIdx < scan_.serviceGroups.size()) {
                    const std::string& pkg = scan_.serviceGroups[row.groupIdx].packageName;
                    if (expandedServiceGroups_.find(pkg) != expandedServiceGroups_.end()) {
                        expandedServiceGroups_.erase(pkg);
                    } else {
                        expandedServiceGroups_.insert(pkg);
                    }
                    RebuildFilteredServices();
                    SyncMaxScroll(bounds);
                }
            }
            break;
        }

        case HitKind::SvcGroupStop: {
            if (wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < basicSvcRows_.size()) {
                const BasicSvcDisplayRow& row = basicSvcRows_[static_cast<size_t>(wasPressed.index)];
                if (!row.isChild && row.groupIdx < scan_.serviceGroups.size() && !busy_ && onStopServiceGroup_) {
                    const AndroidServiceGroup& grp = scan_.serviceGroups[row.groupIdx];
                    if (IsServiceGroupSensitiveWarning(grp)) {
                        pendingSensKind_ = PendingSensitiveKind::SvcGroupStop;
                        pendingSensPkg_ = grp.packageName;
                        pendingSensClass_.clear();
                        pendingSensLabel_ = grp.appDisplayName;
                        pendingSensIsSystem_ = true;
                        pendingSensServices_ = grp.services;
                        activeModal_ = ModalKind::ConfirmSensitiveAction;
                    } else {
                        onStopServiceGroup_(selectedBrand_, instId, port, grp.packageName, grp.appDisplayName, grp.services, false);
                    }
                }
            }
            break;
        }

        case HitKind::SvcGroupDisable: {
            if (wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < basicSvcRows_.size()) {
                const BasicSvcDisplayRow& row = basicSvcRows_[static_cast<size_t>(wasPressed.index)];
                if (!row.isChild && row.groupIdx < scan_.serviceGroups.size() && !busy_ && onDisableServiceGroup_) {
                    const AndroidServiceGroup& grp = scan_.serviceGroups[row.groupIdx];
                    if (IsServiceGroupSensitiveWarning(grp)) {
                        pendingSensKind_ = PendingSensitiveKind::SvcGroupDisable;
                        pendingSensPkg_ = grp.packageName;
                        pendingSensClass_.clear();
                        pendingSensLabel_ = grp.appDisplayName;
                        pendingSensIsSystem_ = true;
                        pendingSensServices_ = grp.services;
                        activeModal_ = ModalKind::ConfirmSensitiveAction;
                    } else {
                        onDisableServiceGroup_(selectedBrand_, instId, port, grp.packageName, grp.appDisplayName, grp.services, false);
                    }
                }
            }
            break;
        }

        case HitKind::SvcChildStop:
        case HitKind::SvcChildDisable:
        case HitKind::SvcChildEnable: {
            if (wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < basicSvcRows_.size()) {
                const BasicSvcDisplayRow& row = basicSvcRows_[static_cast<size_t>(wasPressed.index)];
                if (row.isChild && row.groupIdx < scan_.serviceGroups.size() &&
                    row.childIdx < scan_.serviceGroups[row.groupIdx].services.size() && !busy_) {
                    const AndroidServiceEntry& svc = scan_.serviceGroups[row.groupIdx].services[row.childIdx];
                    const std::wstring disp = Utf8ToWide(svc.shortName.empty() ? svc.fullClassName : svc.shortName);
                    const bool targetEnable = (wasPressed.kind == HitKind::SvcChildEnable);
                    if (!targetEnable && IsServiceItemSensitiveWarning(svc)) {
                        pendingSensKind_ = (wasPressed.kind == HitKind::SvcChildStop)
                            ? PendingSensitiveKind::SvcStop : PendingSensitiveKind::SvcDisable;
                        pendingSensPkg_ = svc.packageName;
                        pendingSensClass_ = svc.fullClassName;
                        pendingSensLabel_ = disp;
                        pendingSensIsSystem_ = true;
                        pendingSensServices_.clear();
                        activeModal_ = ModalKind::ConfirmSensitiveAction;
                    } else if (wasPressed.kind == HitKind::SvcChildStop && onStopService_) {
                        onStopService_(selectedBrand_, instId, port, svc.packageName, svc.fullClassName, disp, false);
                    } else if (wasPressed.kind != HitKind::SvcChildStop && onToggleService_) {
                        onToggleService_(selectedBrand_, instId, port, svc.packageName, svc.fullClassName, disp, targetEnable, false);
                    }
                }
            }
            break;
        }

        case HitKind::SvcAdvStop:
        case HitKind::SvcAdvDisable:
        case HitKind::SvcAdvEnable: {
            if (wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < filteredAdvSvcIndices_.size() && !busy_) {
                const AndroidServiceEntry& svc = scan_.services[filteredAdvSvcIndices_[static_cast<size_t>(wasPressed.index)]];
                const std::wstring disp = Utf8ToWide(svc.shortName.empty() ? svc.fullClassName : svc.shortName);
                const bool targetEnable = (wasPressed.kind == HitKind::SvcAdvEnable);
                if (!targetEnable && IsServiceItemSensitiveWarning(svc)) {
                    pendingSensKind_ = (wasPressed.kind == HitKind::SvcAdvStop)
                        ? PendingSensitiveKind::SvcStop : PendingSensitiveKind::SvcDisable;
                    pendingSensPkg_ = svc.packageName;
                    pendingSensClass_ = svc.fullClassName;
                    pendingSensLabel_ = disp;
                    pendingSensIsSystem_ = true;
                    pendingSensServices_.clear();
                    activeModal_ = ModalKind::ConfirmSensitiveAction;
                } else if (wasPressed.kind == HitKind::SvcAdvStop && onStopService_) {
                    onStopService_(selectedBrand_, instId, port, svc.packageName, svc.fullClassName, disp, false);
                } else if (wasPressed.kind != HitKind::SvcAdvStop && onToggleService_) {
                    onToggleService_(selectedBrand_, instId, port, svc.packageName, svc.fullClassName, disp, targetEnable, false);
                }
            }
            break;
        }

        default:
            break;
    }

    return true;
}

bool EmulatorView::OnMouseWheel(float delta, const D2D1_RECT_F& bounds) {
    if (connState_ != EmuConnectionState::Connected || activeModal_ != ModalKind::None || brandDropdownOpen_) {
        return false;
    }

    lastBounds_ = bounds;
    hasLastBounds_ = true;
    const LayoutMetrics m = ComputeLayout(bounds);
    if (!m.showMgmtCard) {
        return false;
    }

    scroll_.SetMaxScroll(m.maxScroll);
    if (m.maxScroll <= 0.5f) {
        if (scroll_.CurrentY() > 0.0f || scroll_.IsAnimating()) {
            scroll_.ResetToTop();
            return true;
        }
        return false;
    }

    const float notches = (std::fabs(delta) > 20.0f) ? (delta / 120.0f) : delta;
    const float prevTarget = scroll_.TargetY();
    scroll_.OnWheelNotches(notches);
    return scroll_.IsAnimating() || (std::fabs(scroll_.TargetY() - prevTarget) >= 0.25f);
}

bool EmulatorView::OnChar(wchar_t ch) {
    if (activeModal_ != ModalKind::None) {
        return false;
    }
    if (ch < 0x20 || ch == 0x7F) {
        return false;
    }

    if (portFocused_) {
        if (ch >= L'0' && ch <= L'9' && portText_.size() < kMaxPortLen) {
            portText_.push_back(ch);
            return true;
        }
        return false;
    }

    if (connState_ != EmuConnectionState::Connected) {
        searchFocused_ = false;
        return false;
    }

    if (searchFocused_) {
        if (searchQuery_.size() < kMaxSearchLen) {
            searchQuery_.push_back(ch);
            scroll_.ResetToTop();
            RebuildActiveList();
            return true;
        }
    }
    return false;
}

bool EmulatorView::OnKeyDown(WPARAM vk) {
    if (activeModal_ != ModalKind::None) {
        if (vk == VK_ESCAPE) {
            activeModal_ = ModalKind::None;
            return true;
        }
        if (vk == VK_RETURN) {
            const ModalKind kind = activeModal_;
            activeModal_ = ModalKind::None;
            if (!busy_) {
                if (kind == ModalKind::ConfirmRestore && onRestoreOriginals_) {
                    onRestoreOriginals_(selectedBrand_, GetSelectedInstanceId(), GetPort());
                } else if (kind == ModalKind::ConfirmUninstallUserApp && onUninstallPackage_ && !modalUninstallPkg_.empty()) {
                    onUninstallPackage_(selectedBrand_, GetSelectedInstanceId(), GetPort(),
                                        modalUninstallPkg_, modalUninstallName_, modalUninstallIsSystem_, false);
                } else if (kind == ModalKind::ConfirmForceRestartHung && onConfirmForceRestart_) {
                    onConfirmForceRestart_(selectedBrand_, pendingRestartExePath_);
                } else if (kind == ModalKind::ConfirmSensitiveAction) {
                    DispatchPendingSensitiveAction(GetSelectedInstanceId(), GetPort());
                }
            }
            return true;
        }
        return false;
    }

    if (brandDropdownOpen_ && vk == VK_ESCAPE) {
        CloseOpenDropdown();
        return true;
    }

    const bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;

    if (portFocused_) {
        if (vk == VK_ESCAPE) {
            portFocused_ = false;
            return true;
        }
        if (vk == VK_BACK) {
            if (!portText_.empty()) {
                portText_.pop_back();
                return true;
            }
            return false;
        }
        if (vk == VK_RETURN) {
            portFocused_ = false;
            if (!busy_ && connState_ != EmuConnectionState::Checking && onConnectAndScan_) {
                onConnectAndScan_(selectedBrand_, GetSelectedInstanceId(), GetPort());
            }
            return true;
        }
        if (ctrl && vk == 'V') {
            PasteClipboardIntoActiveInput();
            return true;
        }
        return false;
    }

    if (connState_ != EmuConnectionState::Connected) {
        searchFocused_ = false;
        return false;
    }

    if (searchFocused_) {
        if (vk == VK_ESCAPE) {
            if (!searchQuery_.empty()) {
                searchQuery_.clear();
                scroll_.ResetToTop();
                RebuildActiveList();
            } else {
                searchFocused_ = false;
            }
            return true;
        }
        if (vk == VK_BACK) {
            if (!searchQuery_.empty()) {
                searchQuery_.pop_back();
                scroll_.ResetToTop();
                RebuildActiveList();
                return true;
            }
            return false;
        }
        if (ctrl && vk == 'V') {
            PasteClipboardIntoActiveInput();
            return true;
        }
    }

    return false;
}

void EmulatorView::OnDeactivate() {
    portFocused_ = false;
    searchFocused_ = false;
    brandDropdownOpen_ = false;
    activeModal_ = ModalKind::None;
    draggingScrollbar_ = false;
    scroll_.JumpTo(scroll_.CurrentY());
    if (mgmtFadeAnimating_) {
        mgmtFadeAlpha_ = 1.0f;
        mgmtFadeAnimating_ = false;
    }
    lastMouseX_ = -1.0f;
    lastMouseY_ = -1.0f;
    hoveredListRow_ = -1;
    hover_ = {};
    pressed_ = {};
}

void EmulatorView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedBrushes();
}

bool EmulatorView::WantsHandCursor() const noexcept {
    if (draggingScrollbar_) {
        return true;
    }
    switch (hover_.kind) {
        case HitKind::BtnAutoOptimize:
        case HitKind::BtnRestore:
        case HitKind::BtnFixStartup:
        case HitKind::BtnPurgeAndroidRam:
        case HitKind::DropBrand:
        case HitKind::BtnScanPort:
        case HitKind::BtnConnectOrRescan:
        case HitKind::BtnDisconnect:
        case HitKind::BrandPopupItem:
        case HitKind::SegApps:
        case HitKind::SegServices:
        case HitKind::SegDeepTweaks:
        case HitKind::SearchClear:
        case HitKind::SubFilterPill:
        case HitKind::DeepTweakCard:
        case HitKind::BtnRunRecommended:
        case HitKind::BtnRestoreRecommended:
        case HitKind::ResDpiPreset:
        case HitKind::PointerSpeedPill:
        case HitKind::StrictBgCapPill:
        case HitKind::BtnMaintLogTrim:
        case HitKind::BtnMaintDexopt:
        case HitKind::ConfFpsPill:
        case HitKind::ConfCpuMinus:
        case HitKind::ConfCpuPlus:
        case HitKind::ConfRamMinus:
        case HitKind::ConfRamPlus:
        case HitKind::ConfPromoToggle:
        case HitKind::ConfBtnRead:
        case HitKind::ConfBtnApply:
        case HitKind::ConfBtnRestore:
        case HitKind::AppBtnDisable:
        case HitKind::AppBtnUninstall:
        case HitKind::AppBtnEnable:
        case HitKind::SvcGroupStop:
        case HitKind::SvcGroupDisable:
        case HitKind::SvcGroupToggleExpand:
        case HitKind::SvcChildStop:
        case HitKind::SvcChildDisable:
        case HitKind::SvcChildEnable:
        case HitKind::SvcAdvStop:
        case HitKind::SvcAdvDisable:
        case HitKind::SvcAdvEnable:
        case HitKind::ScrollbarThumb:
        case HitKind::ScrollbarTrack:
        case HitKind::ModalCancel:
        case HitKind::ModalConfirm:
            return true;
        default:
            return false;
    }
}

UiCursor EmulatorView::GetDesiredCursor() const noexcept {
    if (hover_.kind == HitKind::PortInput ||
        (hover_.kind == HitKind::SearchBox && connState_ == EmuConnectionState::Connected)) {
        return UiCursor::IBeam;
    }
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

bool EmulatorView::HasOpenDropdown() const noexcept {
    return brandDropdownOpen_;
}

bool EmulatorView::CloseOpenDropdown() noexcept {
    if (!brandDropdownOpen_) {
        return false;
    }
    brandDropdownOpen_ = false;
    hover_ = {};
    pressed_ = {};
    return true;
}

bool EmulatorView::HasFocusedSearch() const noexcept {
    return connState_ == EmuConnectionState::Connected && searchFocused_;
}

bool EmulatorView::BlurFocusedSearch() noexcept {
    if (!searchFocused_) {
        return false;
    }
    searchFocused_ = false;
    return true;
}

bool EmulatorView::UpdateAnimation(float dtSeconds) {
    if (connState_ != EmuConnectionState::Connected) {
        mgmtFadeAnimating_ = false;
        mgmtFadeAlpha_ = 1.0f;
        if (scroll_.IsAnimating() || scroll_.CurrentY() > 0.0f) {
            scroll_.ResetToTop();
        }
        return false;
    }

    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    bool anyActive = false;

    if (mgmtFadeAnimating_) {
        mgmtFadeElapsed_ += dt;
        const float t = mgmtFadeElapsed_ / kMgmtFadeSec;
        if (t >= 1.0f) {
            mgmtFadeAlpha_ = 1.0f;
            mgmtFadeAnimating_ = false;
            anyActive = true;
        } else {
            mgmtFadeAlpha_ = EaseOutCubic(t);
            anyActive = true;
        }
    }

    const bool scrollMoved = scroll_.Update(dt);
    if (scrollMoved) {
        anyActive = true;
        if (hasLastBounds_ && !draggingScrollbar_ && !brandDropdownOpen_ &&
            activeModal_ == ModalKind::None &&
            draw::PointInRect(lastMouseX_, lastMouseY_, lastBounds_)) {
            const LayoutMetrics m = ComputeLayout(lastBounds_);
            hover_ = HitTest(lastMouseX_, lastMouseY_, m);
            hoveredListRow_ = HitTestListRow(lastMouseX_, lastMouseY_, m);
        }
    }
    if (scroll_.IsAnimating()) {
        anyActive = true;
    }

    return anyActive;
}

bool EmulatorView::NeedsAnimation() const noexcept {
    if (connState_ != EmuConnectionState::Connected) {
        return false;
    }
    return mgmtFadeAnimating_ || scroll_.IsAnimating();
}

void EmulatorView::DispatchPendingSensitiveAction(const std::wstring& instId, int port) {
    const PendingSensitiveKind sk = pendingSensKind_;
    pendingSensKind_ = PendingSensitiveKind::None;
    switch (sk) {
        case PendingSensitiveKind::AppDisable:
            if (onTogglePackage_) onTogglePackage_(selectedBrand_, instId, port, pendingSensPkg_, pendingSensLabel_, false, true);
            break;
        case PendingSensitiveKind::AppUninstall:
            if (onUninstallPackage_) onUninstallPackage_(selectedBrand_, instId, port, pendingSensPkg_, pendingSensLabel_, pendingSensIsSystem_, true);
            break;
        case PendingSensitiveKind::SvcGroupStop:
            if (onStopServiceGroup_) onStopServiceGroup_(selectedBrand_, instId, port, pendingSensPkg_, pendingSensLabel_, pendingSensServices_, true);
            break;
        case PendingSensitiveKind::SvcGroupDisable:
            if (onDisableServiceGroup_) onDisableServiceGroup_(selectedBrand_, instId, port, pendingSensPkg_, pendingSensLabel_, pendingSensServices_, true);
            break;
        case PendingSensitiveKind::SvcStop:
            if (onStopService_) onStopService_(selectedBrand_, instId, port, pendingSensPkg_, pendingSensClass_, pendingSensLabel_, true);
            break;
        case PendingSensitiveKind::SvcDisable:
            if (onToggleService_) onToggleService_(selectedBrand_, instId, port, pendingSensPkg_, pendingSensClass_, pendingSensLabel_, false, true);
            break;
        default:
            break;
    }
    pendingSensServices_.clear();
}

void EmulatorView::PasteClipboardIntoActiveInput() {
    if (!::OpenClipboard(nullptr)) {
        return;
    }
    HANDLE hData = ::GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const auto* raw = static_cast<const wchar_t*>(::GlobalLock(hData));
        if (raw) {
            if (portFocused_) {
                for (const wchar_t* p = raw; *p != L'\0' && portText_.size() < kMaxPortLen; ++p) {
                    if (*p >= L'0' && *p <= L'9') {
                        portText_.push_back(*p);
                    }
                }
            } else if (searchFocused_ && connState_ == EmuConnectionState::Connected) {
                for (const wchar_t* p = raw; *p != L'\0' && searchQuery_.size() < kMaxSearchLen; ++p) {
                    if (*p >= 0x20 && *p != 0x7F) {
                        searchQuery_.push_back(*p);
                    }
                }
                scroll_.ResetToTop();
                RebuildActiveList();
            }
            ::GlobalUnlock(hData);
        }
    }
    ::CloseClipboard();
}

} // namespace volt
