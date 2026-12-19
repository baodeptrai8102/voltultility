#include "views/ProToolsSubView.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <utility>

#include "ui/IconRenderer.h"

namespace volt {
namespace {

constexpr float kHeaderH = 44.0f;
constexpr float kTabBarH = 38.0f;
constexpr float kHeaderTabGap = 8.0f;
constexpr float kTabBodyGap = 12.0f;
constexpr float kCardRadius = 14.0f;
constexpr float kCardGap = 12.0f;
constexpr float kCardPadX = 16.0f;
constexpr float kScrollbarLaneW = 12.0f;
constexpr float kScrollbarW = 5.0f;
constexpr float kScrollbarHoverW = 7.0f;
constexpr float kBottomFadeH = 20.0f;
constexpr float kBottomScrollPad = 108.0f; // >= 104px clearance above Floating Bottom Dock

constexpr std::array<std::wstring_view, 3> kSubTabLabels = {
    L"Công cụ hiệu năng",
    L"Dọn Driver thừa",
    L"BIOS, Công cụ ngoài & Game"
};

struct BiosGuideItem {
    std::wstring_view title;
    std::wstring_view desc;
    std::wstring_view category;
};

constexpr std::array<BiosGuideItem, 8> kBiosGuideItems = {{
    {L"C-States (BIOS)",
     L"Tắt hoặc giới hạn C-States sâu để giảm độ trễ thức dậy nhân CPU khi chơi game.",
     L"BIOS"},
    {L"SpeedStep / Cool'n'Quiet",
     L"Tắt hạ xung tự động trong BIOS trên máy bàn có tản nhiệt ổn định để giữ xung đều.",
     L"BIOS"},
    {L"ReBAR / Above 4G Decoding",
     L"Bật Above 4G Decoding & Resizable BAR giúp CPU truy cập trực tiếp toàn bộ VRAM GPU.",
     L"BIOS"},
    {L"XMP / DOCP / EXPO",
     L"Bật hồ sơ xung RAM chuẩn trong BIOS để đạt đúng tốc độ bus & băng thông thật.",
     L"BIOS"},
    {L"Fan Curve Aggressive",
     L"Thiết lập đường cong quạt chủ động hơn để tránh CPU/GPU hạ xung do quá nhiệt.",
     L"Phần cứng"},
    {L"Chipset & GPU Studio Driver",
     L"Cài trình điều khiển Chipset chính hãng và GPU ổn định mới nhất từ Intel/AMD/NVIDIA.",
     L"Driver"},
    {L"Keo tản PTM7950 / Vệ sinh tản",
     L"Vệ sinh bụi định kỳ 6–12 tháng và thay keo/miếng dẫn nhiệt chất lượng cao.",
     L"Phần cứng"},
    {L"Mouse Polling 1000Hz",
     L"Đặt tần số lấy mẫu chuột 1000Hz ở cổng USB sau mainboard để giảm trễ đầu vào.",
     L"Ngoại vi"}
}};

struct GameGuideItem {
    std::wstring_view title;
    std::wstring_view desc;
};

constexpr std::array<GameGuideItem, 6> kGameGuideItems = {{
    {L"G-Sync / FreeSync + V-Sync Off",
     L"Bật đồng bộ thích ứng trên màn hình và tắt V-Sync trong game để tránh xé hình & trễ phím."},
    {L"DLSS / FSR / XeSS (Quality)",
     L"Bật công nghệ nâng độ phân giải mức Chất lượng để tăng FPS rõ rệt mà vẫn sắc nét."},
    {L"NVIDIA Reflex (Bật + Boost)",
     L"Rút ngắn hàng đợi khung hình GPU, hạ độ trễ hệ thống tức thì cho game đối kháng/FPS."},
    {L"Resolution Scale 90–95%",
     L"Giảm nhẹ tỷ lệ dựng hình 5–10% khi GPU chạm 99% nhằm giữ ổn định 1% Low FPS."},
    {L"Shadow: High → Medium",
     L"Hạ chất lượng đổ bóng xuống Trung bình giúp tăng 10–18% FPS ít ảnh hưởng tầm nhìn."},
    {L"Tắt Ray Tracing trên GPU yếu / iGPU",
     L"Tắt dò tia khi dùng card tầm trung hoặc đồ họa tích hợp để tránh tụt khung hình nặng."}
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

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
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

ID2D1LinearGradientBrush* CreateHorizontalLinearBrush(ID2D1RenderTarget* rt,
                                                      const D2D1_COLOR_F& leftCol,
                                                      const D2D1_COLOR_F& rightCol) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, leftCol},
        {1.0f, rightCol}
    };
    ComScoped<ID2D1GradientStopCollection> stopCol;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &stopCol.ptr)) || !stopCol.ptr) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(1.0f, 0.0f));
    if (FAILED(rt->CreateLinearGradientBrush(props, stopCol.ptr, &br))) {
        return nullptr;
    }
    return br;
}

IDWriteTextFormat* CreateFormat(IDWriteFactory* dw,
                                DWRITE_FONT_WEIGHT weight,
                                float sizeDip,
                                bool wrap = false,
                                const wchar_t* preferredFamily = Theme::FONT_FAMILY) noexcept {
    if (!dw) {
        return nullptr;
    }
    IDWriteTextFormat* fmt = nullptr;
    HRESULT hr = dw->CreateTextFormat(
        preferredFamily,
        nullptr,
        weight,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        sizeDip,
        L"vi-VN",
        &fmt);
    if (FAILED(hr) || !fmt) {
        hr = dw->CreateTextFormat(
            Theme::FONT_FAMILY_FALLBACK,
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            sizeDip,
            L"vi-VN",
            &fmt);
    }
    if (SUCCEEDED(hr) && fmt) {
        fmt->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0u, 0u};
        ComScoped<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(fmt, &ellipsis.ptr)) && ellipsis.ptr) {
            fmt->SetTrimming(&trim, ellipsis.ptr);
        } else {
            fmt->SetTrimming(&trim, nullptr);
        }
    }
    return fmt;
}

void FillRoundRectCachedVert(const UiResources& ui,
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

void FillRoundRectCachedHoriz(const UiResources& ui,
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
        br->SetEndPoint(D2D1::Point2F(rect.right, rect.top));
        br->SetOpacity(op);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), br);
    } else {
        draw::FillRoundRect(ui, rect, radius, Theme::WithAlpha(fallbackCol, fallbackCol.a * extraOpacity));
    }
}

void DrawTactileIceButton(const UiResources& ui,
                          const D2D1_RECT_F& rect,
                          float radius,
                          bool hovered,
                          bool pressed,
                          bool disabled,
                          ID2D1LinearGradientBrush* brIce,
                          ID2D1LinearGradientBrush* brIceHover,
                          std::wstring_view label,
                          IDWriteTextFormat* fmt) noexcept {
    if (disabled) {
        draw::FillRoundRect(ui, rect, radius, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextEllipsis(
            ui, label, fmt,
            D2D1::RectF(rect.left + 6.0f, rect.top, rect.right - 6.0f, rect.bottom),
            Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        return;
    }
    if (pressed) {
        draw::FillRoundRect(ui, rect, radius, Theme::TURBO_PURGE_ICE_PRESSED_BG);
        draw::DrawRoundRect(ui, rect, radius, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.0f);
    } else {
        FillRoundRectCachedVert(
            ui,
            hovered ? brIceHover : brIce,
            rect,
            radius,
            hovered ? Theme::TURBO_PURGE_ICE_HOVER_TOP : Theme::TURBO_PURGE_ICE_TOP);
        draw::DrawRoundRect(
            ui,
            rect,
            radius,
            hovered ? Theme::TURBO_PURGE_ICE_HOVER_BORDER : Theme::TURBO_PURGE_ICE_BORDER,
            1.0f);
        draw::DrawLine(
            ui,
            rect.left + radius,
            rect.top + 1.0f,
            rect.right - radius,
            rect.top + 1.0f,
            Theme::TURBO_PURGE_ICE_SHEEN,
            1.0f);
    }
    draw::DrawTextEllipsis(
        ui,
        label,
        fmt,
        D2D1::RectF(rect.left + 6.0f, rect.top, rect.right - 6.0f, rect.bottom),
        (hovered || pressed) ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
}

void DrawSecondaryButton(const UiResources& ui,
                         const D2D1_RECT_F& rect,
                         float radius,
                         bool hovered,
                         bool pressed,
                         bool enabled,
                         std::wstring_view label,
                         IDWriteTextFormat* fmt) noexcept {
    const D2D1_COLOR_F bg = !enabled
        ? Theme::BG_SURFACE_SUBTLE
        : (pressed ? Theme::ACCENT_SOFT_BG : (hovered ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD));
    const D2D1_COLOR_F bd = !enabled
        ? Theme::BORDER_DEFAULT
        : ((hovered || pressed) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);
    const D2D1_COLOR_F tx = !enabled
        ? Theme::TEXT_MUTED
        : ((hovered || pressed) ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY);
    draw::FillRoundRect(ui, rect, radius, bg);
    draw::DrawRoundRect(ui, rect, radius, bd, 1.0f);
    draw::DrawTextEllipsis(
        ui,
        label,
        fmt,
        D2D1::RectF(rect.left + 6.0f, rect.top, rect.right - 6.0f, rect.bottom),
        tx,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
}

void DrawDangerSoftButton(const UiResources& ui,
                          const D2D1_RECT_F& rect,
                          float radius,
                          bool hovered,
                          bool pressed,
                          bool enabled,
                          std::wstring_view label,
                          IDWriteTextFormat* fmt) noexcept {
    const D2D1_COLOR_F bg = !enabled
        ? Theme::BG_SURFACE_SUBTLE
        : ((hovered || pressed) ? Theme::DANGER_BTN_BG : Theme::RISK49_HIGH_BG);
    const D2D1_COLOR_F bd = !enabled
        ? Theme::BORDER_DEFAULT
        : ((hovered || pressed) ? Theme::DANGER_BTN_BORDER : Theme::RISK49_HIGH_BORDER);
    const D2D1_COLOR_F tx = !enabled
        ? Theme::TEXT_MUTED
        : Theme::RISK49_HIGH_ACCENT;
    draw::FillRoundRect(ui, rect, radius, bg);
    draw::DrawRoundRect(ui, rect, radius, bd, 1.0f);
    draw::DrawTextEllipsis(
        ui,
        label,
        fmt,
        D2D1::RectF(rect.left + 6.0f, rect.top, rect.right - 6.0f, rect.bottom),
        tx,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
}

void DrawPrimaryButton(const UiResources& ui,
                       const D2D1_RECT_F& rect,
                       float radius,
                       bool hovered,
                       bool pressed,
                       bool enabled,
                       ID2D1LinearGradientBrush* brPrimary,
                       ID2D1LinearGradientBrush* brPrimaryHover,
                       std::wstring_view label,
                       IDWriteTextFormat* fmt) noexcept {
    if (!enabled) {
        draw::FillRoundRect(ui, rect, radius, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextEllipsis(
            ui, label, fmt,
            D2D1::RectF(rect.left + 6.0f, rect.top, rect.right - 6.0f, rect.bottom),
            Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        return;
    }
    FillRoundRectCachedHoriz(
        ui,
        (hovered || pressed) ? brPrimaryHover : brPrimary,
        rect,
        radius,
        Theme::ACCENT_PRIMARY);
    draw::DrawTextEllipsis(
        ui,
        label,
        fmt,
        D2D1::RectF(rect.left + 6.0f, rect.top, rect.right - 6.0f, rect.bottom),
        Theme::TEXT_ON_ACCENT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
}

void DrawStatusPill(const UiResources& ui,
                    const D2D1_RECT_F& rect,
                    std::wstring_view text,
                    const D2D1_COLOR_F& bg,
                    const D2D1_COLOR_F& border,
                    const D2D1_COLOR_F& textColor,
                    bool withDot = false,
                    const D2D1_COLOR_F& dotColor = Theme::RISK49_SAFE_ACCENT) noexcept {
    draw::FillRoundRect(ui, rect, Theme::RADIUS_BADGE, bg);
    draw::DrawRoundRect(ui, rect, Theme::RADIUS_BADGE, border, 1.0f);
    float textLeft = rect.left + 6.0f;
    if (withDot) {
        const float cy = (rect.top + rect.bottom) * 0.5f;
        draw::FillCircle(ui, rect.left + 9.0f, cy, 3.0f, dotColor);
        textLeft = rect.left + 15.0f;
    }
    draw::DrawTextEllipsis(
        ui,
        text,
        ui.fontBadge,
        D2D1::RectF(textLeft, rect.top, rect.right - 5.0f, rect.bottom),
        textColor,
        withDot ? DWRITE_TEXT_ALIGNMENT_LEADING : DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
}

std::wstring FormatMsTwoDecimals(double ms) {
    if (!std::isfinite(ms) || ms < 0.0) {
        ms = 0.0;
    }
    wchar_t buf[32]{};
    std::swprintf(buf, std::size(buf), L"%.2f ms", ms);
    return std::wstring(buf);
}

std::wstring FormatOneDecimalGb(double gb) {
    if (!std::isfinite(gb) || gb < 0.0) {
        gb = 0.0;
    }
    wchar_t buf[32]{};
    std::swprintf(buf, std::size(buf), L"%.1f GB", gb);
    return std::wstring(buf);
}

int ComputeCoreGridCols(size_t coreCount) noexcept {
    if (coreCount <= 4u) return (std::max)(1, static_cast<int>(coreCount));
    if (coreCount <= 16u) return 4;
    if (coreCount <= 24u) return 6;
    return 8;
}

} // namespace

ProToolsSubView::ProToolsSubView() = default;

ProToolsSubView::~ProToolsSubView() {
    ReleaseCachedResources();
}

void ProToolsSubView::SetCallbacks(ProToolsSubViewCallbacks cb) {
    callbacks_ = std::move(cb);
}

void ProToolsSubView::SetHardwareInfo(const HardwareSnapshot& hw,
                                      const RamChannelDetail& ram,
                                      const RefreshSummary& refresh) {
    hw_ = hw;
    ram_ = ram;
    refresh_ = refresh;
}

void ProToolsSubView::SetCoreUsage(const CoreUsageSnapshot& cores) {
    coreUsage_ = cores;
}

void ProToolsSubView::SetLiveStates(bool timer05MsActive,
                                    double currentTimerMs,
                                    bool autoStandbyActive,
                                    uint64_t purgeCount,
                                    uint64_t lastFreedMb) {
    timer05MsActive_ = timer05MsActive;
    currentTimerMs_ = currentTimerMs;
    autoStandbyActive_ = autoStandbyActive;
    autoPurgeCount_ = purgeCount;
    lastPurgeFreedMb_ = lastFreedMb;
}

void ProToolsSubView::SetRunningApps(std::vector<RunningAppTarget> apps) {
    runningApps_ = std::move(apps);
    if (hasLastBounds_) {
        const LayoutMetrics m = ComputeLayout(lastBounds_);
        scroll_.SetMaxScroll(m.maxScroll);
    }
}

void ProToolsSubView::SetOrphanDrivers(std::vector<OrphanDriverEntry> drivers, bool scannedOnce) {
    orphanDrivers_ = std::move(drivers);
    orphanScannedOnce_ = scannedOnce;
    if (hasLastBounds_) {
        const LayoutMetrics m = ComputeLayout(lastBounds_);
        scroll_.SetMaxScroll(m.maxScroll);
    }
}

void ProToolsSubView::SetExternalTools(std::vector<ExternalToolInfo> tools) {
    externalTools_ = std::move(tools);
    if (hasLastBounds_) {
        const LayoutMetrics m = ComputeLayout(lastBounds_);
        scroll_.SetMaxScroll(m.maxScroll);
    }
}

void ProToolsSubView::SetBusy(bool busy, const std::wstring& statusText) {
    busy_ = busy;
    busyStatusText_ = statusText;
}

void ProToolsSubView::SetActiveSubTab(int subTab) {
    const int clamped = (std::clamp)(subTab, 0, kSubTabCount - 1);
    if (clamped == activeSubTab_) {
        return;
    }
    activeSubTab_ = clamped;
    draggingScrollbar_ = false;
    scroll_.ResetToTop();
    if (tabUnderlineInit_) {
        tabUnderlineAnimating_ = true;
    }
    if (callbacks_.onSubTabChanged) {
        callbacks_.onSubTabChanged(activeSubTab_);
    }
}

int ProToolsSubView::GetActiveSubTab() const noexcept {
    return activeSubTab_;
}

bool ProToolsSubView::IsPerCoreMonitorVisible() const noexcept {
    return activeSubTab_ == 0;
}

bool ProToolsSubView::IsModalOpen() const noexcept {
    return activeModal_ != ActiveModal::None;
}

DWORD_PTR ProToolsSubView::ComputeAllCoresMask() const noexcept {
    uint32_t cores = coreUsage_.logicalCores;
    if (cores == 0u) {
        cores = hw_.logicalThreads;
    }
    if (cores == 0u) {
        cores = static_cast<uint32_t>(::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    }
    constexpr uint32_t kMaxBits = static_cast<uint32_t>(sizeof(DWORD_PTR) * 8u);
    if (cores == 0u) {
        return static_cast<DWORD_PTR>(1u);
    }
    if (cores >= kMaxBits) {
        return ~static_cast<DWORD_PTR>(0u);
    }
    return (static_cast<DWORD_PTR>(1u) << cores) - static_cast<DWORD_PTR>(1u);
}

DWORD_PTR ProToolsSubView::ComputeExcludeCore0Mask() const noexcept {
    const DWORD_PTR allMask = ComputeAllCoresMask();
    const DWORD_PTR withoutCore0 = allMask & ~static_cast<DWORD_PTR>(1u);
    return (withoutCore0 != 0u) ? withoutCore0 : static_cast<DWORD_PTR>(1u);
}

void ProToolsSubView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (!ui.rt || !ui.factory) {
        return;
    }
    if (cachedRt_ != ui.rt) {
        SafeRelease(brCardBg_);
        SafeRelease(brIceBtn_);
        SafeRelease(brIceBtnHover_);
        SafeRelease(brPrimaryCyan_);
        SafeRelease(brPrimaryCyanHover_);
        SafeRelease(brBottomFade_);
        cachedRt_ = ui.rt;
    }

    if (!roundStrokeStyle_) {
        const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND);
        ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStrokeStyle_);
    }

    if (!brCardBg_) {
        brCardBg_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PRO_CARD_TOP, Theme::TURBO_PRO_CARD_BOT);
    }
    if (!brIceBtn_) {
        brIceBtn_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_TOP, Theme::TURBO_PURGE_ICE_BOT);
    }
    if (!brIceBtnHover_) {
        brIceBtnHover_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_HOVER_TOP, Theme::TURBO_PURGE_ICE_HOVER_BOT);
    }
    if (!brPrimaryCyan_) {
        brPrimaryCyan_ = CreateHorizontalLinearBrush(ui.rt, Theme::ACCENT_PRIMARY, Theme::PRIMARY_BTN_END_CYAN);
    }
    if (!brPrimaryCyanHover_) {
        brPrimaryCyanHover_ = CreateHorizontalLinearBrush(ui.rt, Theme::ACCENT_HOVER, Theme::PRIMARY_BTN_END_CYAN);
    }
    if (!brBottomFade_) {
        brBottomFade_ = CreateVerticalLinearBrush(
            ui.rt,
            Theme::WithAlpha(Theme::VIEWPORT_FADE_COLOR, 0.0f),
            Theme::WithAlpha(Theme::VIEWPORT_FADE_COLOR, 0.92f));
    }

    if (ui.dw) {
        if (!fontTitle20Bold_) {
            fontTitle20Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 19.0f);
        }
        if (!fontModalTitle16Bold_) {
            fontModalTitle16Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 16.0f);
        }
        if (!fontSection14Bold_) {
            fontSection14Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 14.0f);
        }
        if (!fontCardTitle13Semi_) {
            fontCardTitle13Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f);
        }
        if (!fontBtn12Semi_) {
            fontBtn12Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.0f);
        }
        if (!fontDesc115_) {
            fontDesc115_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_REGULAR, 11.5f, true);
        }
        if (!fontBadge11Bold_) {
            fontBadge11Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 11.0f);
        }
        if (!fontMono11Semi_) {
            fontMono11Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.0f, false, L"Consolas");
        }
    }
}

void ProToolsSubView::ReleaseCachedResources() noexcept {
    cachedRt_ = nullptr;
    SafeRelease(roundStrokeStyle_);
    SafeRelease(brCardBg_);
    SafeRelease(brIceBtn_);
    SafeRelease(brIceBtnHover_);
    SafeRelease(brPrimaryCyan_);
    SafeRelease(brPrimaryCyanHover_);
    SafeRelease(brBottomFade_);
    SafeRelease(fontTitle20Bold_);
    SafeRelease(fontModalTitle16Bold_);
    SafeRelease(fontSection14Bold_);
    SafeRelease(fontCardTitle13Semi_);
    SafeRelease(fontBtn12Semi_);
    SafeRelease(fontDesc115_);
    SafeRelease(fontBadge11Bold_);
    SafeRelease(fontMono11Semi_);
}

ProToolsSubView::LayoutMetrics ProToolsSubView::ComputeLayout(const D2D1_RECT_F& contentBounds) const {
    LayoutMetrics m{};

    const float x0 = contentBounds.left;
    const float x1 = (std::max)(x0 + 480.0f, contentBounds.right);
    const float y0 = contentBounds.top;
    const float y1 = (std::max)(y0 + 260.0f, contentBounds.bottom);

    // Fixed Header & Sliding-Underline Sub-Tab Bar
    m.headerRect = D2D1::RectF(x0, y0, x1, y0 + kHeaderH);
    const float tabTop = m.headerRect.bottom + kHeaderTabGap;
    m.tabBarRect = D2D1::RectF(x0, tabTop, x1, tabTop + kTabBarH);

    {
        const float padX = 4.0f;
        const float gapX = 6.0f;
        const float availW = (std::max)(300.0f, (m.tabBarRect.right - m.tabBarRect.left) - 2.0f * padX - 2.0f * gapX);
        const float w0 = std::round(availW * 0.305f);
        const float w1 = std::round(availW * 0.275f);
        const float w2 = availW - w0 - w1;
        float cx = m.tabBarRect.left + padX;
        const float tTop = m.tabBarRect.top + 3.0f;
        const float tBot = m.tabBarRect.bottom - 5.0f;
        m.subTabRects[0] = D2D1::RectF(cx, tTop, cx + w0, tBot);
        cx += w0 + gapX;
        m.subTabRects[1] = D2D1::RectF(cx, tTop, cx + w1, tBot);
        cx += w1 + gapX;
        m.subTabRects[2] = D2D1::RectF(cx, tTop, cx + w2, tBot);
    }

    // Scrollable Viewport & Right Scrollbar Track
    const float vpTop = m.tabBarRect.bottom + kTabBodyGap;
    m.scrollViewport = D2D1::RectF(x0, vpTop, x1 - kScrollbarLaneW, y1);
    m.scrollTrack = D2D1::RectF(x1 - kScrollbarLaneW + 3.0f, vpTop + 4.0f, x1 - 2.0f, (std::max)(vpTop + 32.0f, y1 - kBottomScrollPad + 20.0f));

    const float cx0 = m.scrollViewport.left + 1.0f;
    const float cx1 = (std::max)(cx0 + 360.0f, m.scrollViewport.right - 6.0f);
    const float cw = cx1 - cx0;
    const float scrollY = scroll_.CurrentY();
    float cursorY = vpTop + 2.0f - scrollY;
    const float contentOriginY = cursorY;

    if (activeSubTab_ == 0) {
        // 1. Top 2x2 Live Action Cards
        const float colW = (cw - kCardGap) * 0.5f;
        const float topCardH = 114.0f;

        for (int row = 0; row < 2; ++row) {
            const float rTop = cursorY + static_cast<float>(row) * (topCardH + kCardGap);
            const float rBot = rTop + topCardH;
            m.topCards[static_cast<size_t>(row * 2)] = D2D1::RectF(cx0, rTop, cx0 + colW, rBot);
            m.topCards[static_cast<size_t>(row * 2 + 1)] = D2D1::RectF(cx0 + colW + kCardGap, rTop, cx1, rBot);
        }

        // Card 0 button (0.5ms Timer toggle)
        {
            const D2D1_RECT_F& c = m.topCards[0];
            m.btnTimerToggle = D2D1::RectF(c.right - 14.0f - 114.0f, c.bottom - 12.0f - 30.0f,
                                           c.right - 14.0f, c.bottom - 12.0f);
        }
        // Card 1 buttons (Auto Standby toggle + Purge Now)
        {
            const D2D1_RECT_F& c = m.topCards[1];
            const float bBot = c.bottom - 12.0f;
            const float bTop = bBot - 30.0f;
            const float purgeW = 92.0f;
            const float autoW = 116.0f;
            m.btnPurgeStandbyNow = D2D1::RectF(c.right - 14.0f - purgeW, bTop, c.right - 14.0f, bBot);
            m.btnAutoStandbyToggle = D2D1::RectF(m.btnPurgeStandbyNow.left - 8.0f - autoW, bTop,
                                                 m.btnPurgeStandbyNow.left - 8.0f, bBot);
        }
        // Card 2 buttons (SSD ReTrim + Max Refresh Rate 1-Click)
        {
            const D2D1_RECT_F& c = m.topCards[2];
            const float bBot = c.bottom - 12.0f;
            const float bTop = bBot - 30.0f;
            const float availBtnW = (std::max)(180.0f, (c.right - c.left) - 28.0f - 8.0f);
            const float wTrim = std::round(availBtnW * 0.48f);
            m.btnRunSsdReTrim = D2D1::RectF(c.left + 14.0f, bTop, c.left + 14.0f + wTrim, bBot);
            m.btnApplyMaxRefresh = D2D1::RectF(m.btnRunSsdReTrim.right + 8.0f, bTop, c.right - 14.0f, bBot);
        }

        cursorY += 2.0f * topCardH + kCardGap + kCardGap;

        // 2. Per-Core CPU Monitor Card
        const size_t shownCores = (std::min)(coreUsage_.coreLoadPct.size(), static_cast<size_t>(64u));
        const int cols = ComputeCoreGridCols(shownCores > 0u ? shownCores : 4u);
        const int rows = (shownCores > 0u)
            ? static_cast<int>((shownCores + static_cast<size_t>(cols) - 1u) / static_cast<size_t>(cols))
            : 1;
        const float perCoreH = 54.0f + static_cast<float>(rows) * 28.0f + 12.0f;
        m.perCoreCard = D2D1::RectF(cx0, cursorY, cx1, cursorY + perCoreH);
        cursorY = m.perCoreCard.bottom + kCardGap;

        // 3. Running Apps Affinity & GPU High-Performance Card
        const size_t appCount = (std::min)(runningApps_.size(), kMaxDisplayedApps);
        const float appRowH = 44.0f;
        const float appsHeaderH = 66.0f;
        const float appsBodyH = (appCount > 0u) ? (static_cast<float>(appCount) * appRowH + 8.0f) : 54.0f;
        const float appsCardH = appsHeaderH + appsBodyH + 10.0f;
        m.appsCard = D2D1::RectF(cx0, cursorY, cx1, cursorY + appsCardH);
        m.btnRefreshApps = D2D1::RectF(m.appsCard.right - 14.0f - 134.0f, m.appsCard.top + 14.0f,
                                       m.appsCard.right - 14.0f, m.appsCard.top + 44.0f);

        m.appRows.clear();
        m.appRows.reserve(appCount);
        float rowTop = m.appsCard.top + appsHeaderH;
        for (size_t i = 0; i < appCount; ++i) {
            AppRowRects ar{};
            ar.row = D2D1::RectF(m.appsCard.left + 12.0f, rowTop, m.appsCard.right - 12.0f, rowTop + appRowH);
            const float rcy = (ar.row.top + ar.row.bottom) * 0.5f;
            const float bh = 28.0f;
            const float bt = rcy - bh * 0.5f;
            const float bb = rcy + bh * 0.5f;
            const float gpuW = 78.0f;
            const float allW = 72.0f;
            const float no0W = 82.0f;
            ar.btnGpuHigh = D2D1::RectF(ar.row.right - 8.0f - gpuW, bt, ar.row.right - 8.0f, bb);
            ar.btnAllCores = D2D1::RectF(ar.btnGpuHigh.left - 6.0f - allW, bt, ar.btnGpuHigh.left - 6.0f, bb);
            ar.btnExcludeCore0 = D2D1::RectF(ar.btnAllCores.left - 6.0f - no0W, bt, ar.btnAllCores.left - 6.0f, bb);
            m.appRows.push_back(ar);
            rowTop += appRowH;
        }

        cursorY = m.appsCard.bottom;
    } else if (activeSubTab_ == 1) {
        // Sub-Tab 1: Safe Orphan Driver Scanner & Cleaner
        const float hdrH = 114.0f;
        m.driverHeaderCard = D2D1::RectF(cx0, cursorY, cx1, cursorY + hdrH);
        m.btnScanOrphanDrivers = D2D1::RectF(m.driverHeaderCard.right - 16.0f - 146.0f,
                                             m.driverHeaderCard.top + 14.0f,
                                             m.driverHeaderCard.right - 16.0f,
                                             m.driverHeaderCard.top + 46.0f);
        cursorY = m.driverHeaderCard.bottom + kCardGap;

        const float rowH = 64.0f;
        const float listTopPad = 42.0f;
        const float listBodyH = orphanDrivers_.empty()
            ? 124.0f
            : (static_cast<float>(orphanDrivers_.size()) * rowH + 10.0f);
        m.driverListCard = D2D1::RectF(cx0, cursorY, cx1, cursorY + listTopPad + listBodyH);

        m.driverRows.clear();
        m.driverRows.reserve(orphanDrivers_.size());
        float rt = m.driverListCard.top + listTopPad;
        for (size_t i = 0; i < orphanDrivers_.size(); ++i) {
            DriverRowRects dr{};
            dr.row = D2D1::RectF(m.driverListCard.left + 14.0f, rt, m.driverListCard.right - 14.0f, rt + rowH);
            const float rcy = (dr.row.top + dr.row.bottom) * 0.5f;
            dr.btnDelete = D2D1::RectF(dr.row.right - 118.0f, rcy - 15.0f, dr.row.right - 4.0f, rcy + 15.0f);
            m.driverRows.push_back(dr);
            rt += rowH;
        }

        cursorY = m.driverListCard.bottom;
    } else {
        // Sub-Tab 2: BIOS UEFI + Game Assistant + 10 External Tools
        // 1) BIOS UEFI & Hardware Maintenance Card (8 items = 4 rows x 2 cols)
        const float biosHeaderH = 66.0f;
        const float biosCellH = 56.0f;
        const float biosGapY = 8.0f;
        const float biosCardH = biosHeaderH + 4.0f * biosCellH + 3.0f * biosGapY + 14.0f;
        m.biosCard = D2D1::RectF(cx0, cursorY, cx1, cursorY + biosCardH);
        m.btnRebootBiosUefi = D2D1::RectF(m.biosCard.right - 16.0f - 166.0f,
                                          m.biosCard.top + 14.0f,
                                          m.biosCard.right - 16.0f,
                                          m.biosCard.top + 46.0f);
        cursorY = m.biosCard.bottom + kCardGap;

        // 2) Game Assistant Card (6 items = 3 rows x 2 cols)
        const float gameHeaderH = 54.0f;
        const float gameCellH = 54.0f;
        const float gameGapY = 8.0f;
        const float gameCardH = gameHeaderH + 3.0f * gameCellH + 2.0f * gameGapY + 14.0f;
        m.gameCard = D2D1::RectF(cx0, cursorY, cx1, cursorY + gameCardH);
        cursorY = m.gameCard.bottom + kCardGap;

        // 3) 10 External Tools Card (2-column grid)
        const size_t toolCount = externalTools_.size();
        const int toolRows = (toolCount > 0u) ? static_cast<int>((toolCount + 1u) / 2u) : 1;
        const float toolHeaderH = 50.0f;
        const float toolCellH = 84.0f;
        const float toolGapX = 10.0f;
        const float toolGapY = 10.0f;
        const float toolsBodyH = (toolCount > 0u)
            ? (static_cast<float>(toolRows) * toolCellH + static_cast<float>((std::max)(0, toolRows - 1)) * toolGapY)
            : 54.0f;
        m.toolsCard = D2D1::RectF(cx0, cursorY, cx1, cursorY + toolHeaderH + toolsBodyH + 16.0f);

        m.toolCards.clear();
        m.toolCards.reserve(toolCount);
        const float innerLeft = m.toolsCard.left + 14.0f;
        const float innerRight = m.toolsCard.right - 14.0f;
        const float cellW = (std::max)(180.0f, (innerRight - innerLeft - toolGapX) * 0.5f);
        for (size_t i = 0; i < toolCount; ++i) {
            const int r = static_cast<int>(i / 2u);
            const int col = static_cast<int>(i % 2u);
            const float tx = innerLeft + static_cast<float>(col) * (cellW + toolGapX);
            const float ty = m.toolsCard.top + toolHeaderH + static_cast<float>(r) * (toolCellH + toolGapY);
            ToolCardRects tc{};
            tc.card = D2D1::RectF(tx, ty, tx + cellW, ty + toolCellH);
            tc.btnAction = D2D1::RectF(tc.card.right - 10.0f - 106.0f, tc.card.bottom - 9.0f - 26.0f,
                                       tc.card.right - 10.0f, tc.card.bottom - 9.0f);
            m.toolCards.push_back(tc);
        }

        cursorY = m.toolsCard.bottom;
    }

    const float vpH = (std::max)(1.0f, m.scrollViewport.bottom - m.scrollViewport.top);
    m.contentHeight = (cursorY - contentOriginY) + kBottomScrollPad;
    m.maxScroll = (std::max)(0.0f, m.contentHeight - vpH);

    if (m.maxScroll > 0.5f) {
        const float trackH = (std::max)(20.0f, m.scrollTrack.bottom - m.scrollTrack.top);
        const float visRatio = (std::clamp)(vpH / (std::max)(vpH, m.contentHeight), 0.14f, 1.0f);
        const float thumbH = (std::max)(30.0f, trackH * visRatio);
        const float ratio = (std::clamp)(scroll_.CurrentY() / m.maxScroll, 0.0f, 1.0f);
        const float thumbTop = m.scrollTrack.top + (trackH - thumbH) * ratio;
        m.scrollThumb = D2D1::RectF(m.scrollTrack.left, thumbTop, m.scrollTrack.right, thumbTop + thumbH);
    }

    // Centered Confirmation Modal geometry
    const float mcx = (x0 + x1) * 0.5f;
    const float mcy = (y0 + y1 - 44.0f) * 0.5f;
    float modalW = (activeModal_ == ActiveModal::ConfirmDeleteDriver) ? 476.0f : 458.0f;
    float modalH = (activeModal_ == ActiveModal::ConfirmDeleteDriver) ? 268.0f : 230.0f;
    modalW = (std::min)(modalW, (std::max)(320.0f, (x1 - x0) - 36.0f));
    modalH = (std::min)(modalH, (std::max)(190.0f, (y1 - y0) - 48.0f));

    m.modalRect = D2D1::RectF(mcx - modalW * 0.5f, mcy - modalH * 0.5f,
                              mcx + modalW * 0.5f, mcy + modalH * 0.5f);
    const float btnH = 36.0f;
    const float btnBot = m.modalRect.bottom - 18.0f;
    const float btnTop = btnBot - btnH;
    const float confirmW = (activeModal_ == ActiveModal::ConfirmBiosReboot) ? 168.0f : 144.0f;
    const float cancelW = 88.0f;
    m.modalConfirmRect = D2D1::RectF(m.modalRect.right - 22.0f - confirmW, btnTop,
                                     m.modalRect.right - 22.0f, btnBot);
    m.modalCancelRect = D2D1::RectF(m.modalConfirmRect.left - 10.0f - cancelW, btnTop,
                                    m.modalConfirmRect.left - 10.0f, btnBot);

    return m;
}

ProToolsSubView::HitResult ProToolsSubView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (activeModal_ != ActiveModal::None) {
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

    for (int i = 0; i < kSubTabCount; ++i) {
        if (draw::PointInRect(x, y, m.subTabRects[static_cast<size_t>(i)])) {
            return {HitKind::SubTab, i};
        }
    }

    if (m.maxScroll > 0.5f) {
        const D2D1_RECT_F thumbHit = D2D1::RectF(
            m.scrollThumb.left - 4.0f, m.scrollThumb.top,
            m.scrollThumb.right + 3.0f, m.scrollThumb.bottom);
        if (draw::PointInRect(x, y, thumbHit)) {
            return {HitKind::ScrollbarThumb, 0};
        }
        const D2D1_RECT_F trackHit = D2D1::RectF(
            m.scrollTrack.left - 4.0f, m.scrollTrack.top,
            m.scrollTrack.right + 3.0f, m.scrollTrack.bottom);
        if (draw::PointInRect(x, y, trackHit)) {
            return {HitKind::ScrollbarTrack, 0};
        }
    }

    if (!draw::PointInRect(x, y, m.scrollViewport)) {
        return {};
    }

    if (activeSubTab_ == 0) {
        if (!busy_ && draw::PointInRect(x, y, m.btnTimerToggle)) {
            return {HitKind::BtnToggleTimer05Ms, 0};
        }
        if (!busy_ && draw::PointInRect(x, y, m.btnAutoStandbyToggle)) {
            return {HitKind::BtnToggleAutoStandby, 0};
        }
        if (!busy_ && draw::PointInRect(x, y, m.btnPurgeStandbyNow)) {
            return {HitKind::BtnPurgeStandbyNow, 0};
        }
        const bool ssdBlocked = hw_.storageTypeKnown && !hw_.isSystemSsd;
        if (!busy_ && !ssdBlocked && draw::PointInRect(x, y, m.btnRunSsdReTrim)) {
            return {HitKind::BtnRunSsdReTrim, 0};
        }
        if (!busy_ && draw::PointInRect(x, y, m.btnApplyMaxRefresh)) {
            return {HitKind::BtnApplyMaxRefresh, 0};
        }
        if (!busy_ && draw::PointInRect(x, y, m.btnRefreshApps)) {
            return {HitKind::BtnRefreshApps, 0};
        }
        for (size_t i = 0; i < m.appRows.size(); ++i) {
            const auto& ar = m.appRows[i];
            if (!draw::PointInRect(x, y, ar.row)) {
                continue;
            }
            if (!busy_ && draw::PointInRect(x, y, ar.btnExcludeCore0)) {
                return {HitKind::AppExcludeCore0, static_cast<int>(i)};
            }
            if (!busy_ && draw::PointInRect(x, y, ar.btnAllCores)) {
                return {HitKind::AppResetAllCores, static_cast<int>(i)};
            }
            if (!busy_ && i < runningApps_.size() && !runningApps_[i].fullPath.empty() &&
                draw::PointInRect(x, y, ar.btnGpuHigh)) {
                return {HitKind::AppToggleGpuHigh, static_cast<int>(i)};
            }
        }
    } else if (activeSubTab_ == 1) {
        if (!busy_ && draw::PointInRect(x, y, m.btnScanOrphanDrivers)) {
            return {HitKind::BtnScanOrphanDrivers, 0};
        }
        for (size_t i = 0; i < m.driverRows.size(); ++i) {
            if (!busy_ && draw::PointInRect(x, y, m.driverRows[i].btnDelete)) {
                return {HitKind::BtnDeleteOrphanDriver, static_cast<int>(i)};
            }
        }
    } else {
        if (!busy_ && draw::PointInRect(x, y, m.btnRebootBiosUefi)) {
            return {HitKind::BtnRebootBiosUefi, 0};
        }
        for (size_t i = 0; i < m.toolCards.size(); ++i) {
            if (draw::PointInRect(x, y, m.toolCards[i].btnAction)) {
                return {HitKind::BtnOpenExternalTool, static_cast<int>(i)};
            }
        }
    }

    return {};
}

void ProToolsSubView::Render(const UiResources& ui, const D2D1_RECT_F& contentBounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    lastBounds_ = contentBounds;
    hasLastBounds_ = true;

    EnsureCachedResources(ui);
    icons::EnsureResources(ui.factory);

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    if (!tabUnderlineInit_ || !tabUnderlineAnimating_) {
        const D2D1_RECT_F& target = m.subTabRects[static_cast<size_t>(activeSubTab_)];
        tabUnderlineLeft_ = target.left + 12.0f;
        tabUnderlineWidth_ = (std::max)(24.0f, (target.right - target.left) - 24.0f);
        tabUnderlineInit_ = true;
    }

    ui.rt->PushAxisAlignedClip(contentBounds, D2D1_ANTIALIAS_MODE_ALIASED);

    RenderHeaderAndTabs(ui, m);

    ui.rt->PushAxisAlignedClip(m.scrollViewport, D2D1_ANTIALIAS_MODE_ALIASED);
    if (activeSubTab_ == 0) {
        RenderSubTabLiveTools(ui, m);
    } else if (activeSubTab_ == 1) {
        RenderSubTabOrphanDrivers(ui, m);
    } else {
        RenderSubTabBiosAndTools(ui, m);
    }

    // Soft bottom fade when more content lies below viewport (ZERO PushLayer!)
    if (brBottomFade_ && m.maxScroll > 0.5f) {
        const float rem = m.maxScroll - scroll_.CurrentY();
        if (rem > 1.0f) {
            const float strength = (std::clamp)(rem / kBottomFadeH, 0.0f, 1.0f) *
                                   (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
            if (strength > 0.005f) {
                const D2D1_RECT_F fadeR = D2D1::RectF(
                    m.scrollViewport.left,
                    (std::max)(m.scrollViewport.top, m.scrollViewport.bottom - kBottomFadeH),
                    m.scrollViewport.right,
                    m.scrollViewport.bottom);
                brBottomFade_->SetStartPoint(D2D1::Point2F(fadeR.left, fadeR.top));
                brBottomFade_->SetEndPoint(D2D1::Point2F(fadeR.left, fadeR.bottom));
                brBottomFade_->SetOpacity(strength);
                ui.rt->FillRectangle(fadeR, brBottomFade_);
            }
        }
    }
    ui.rt->PopAxisAlignedClip();

    RenderScrollbar(ui, m);

    if (activeModal_ != ActiveModal::None) {
        RenderActiveModal(ui, contentBounds, m);
    }

    ui.rt->PopAxisAlignedClip();
}

void ProToolsSubView::RenderElevatedCard(const UiResources& ui,
                                         const D2D1_RECT_F& rect,
                                         float radius) const noexcept {
    draw::FillRoundRect(
        ui,
        D2D1::RectF(rect.left - 1.0f, rect.top + 3.0f, rect.right + 1.0f, rect.bottom + 5.0f),
        radius + 1.5f,
        Theme::TURBO_ELEV_SHADOW_2);
    draw::FillRoundRect(
        ui,
        D2D1::RectF(rect.left, rect.top + 1.5f, rect.right, rect.bottom + 3.0f),
        radius + 0.5f,
        Theme::TURBO_ELEV_SHADOW_1);

    FillRoundRectCachedVert(ui, brCardBg_, rect, radius, Theme::TURBO_PRO_CARD_TOP);
    draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
    draw::DrawLine(
        ui,
        rect.left + radius,
        rect.top + 1.0f,
        rect.right - radius,
        rect.top + 1.0f,
        Theme::TURBO_CARD_TOP_HIGHLIGHT,
        1.0f);
}

void ProToolsSubView::RenderHeaderAndTabs(const UiResources& ui, const LayoutMetrics& m) const {
    IDWriteTextFormat* titleFmt = fontTitle20Bold_ ? fontTitle20Bold_ : ui.fontTitle;
    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;

    // Right status pill
    std::wstring badgeText;
    D2D1_COLOR_F badgeBg = Theme::HEADER_PILL_BG;
    D2D1_COLOR_F badgeBd = Theme::HEADER_PILL_BORDER;
    D2D1_COLOR_F badgeTx = Theme::HEADER_PILL_TEXT;
    if (busy_) {
        badgeText = busyStatusText_.empty() ? L"Đang xử lý..." : busyStatusText_;
        badgeBg = Theme::RISK49_WARN_BG;
        badgeBd = Theme::RISK49_WARN_BORDER;
        badgeTx = Theme::RISK49_WARN_ACCENT;
    } else {
        const uint32_t maxHz = (refresh_.maxHz > 0u) ? refresh_.maxHz : (hw_.displayHz > 0u ? hw_.displayHz : 60u);
        const std::wstring ramTag = !ram_.channelLabel.empty()
            ? ram_.channelLabel
            : (!hw_.ramChannelLabel.empty() ? hw_.ramChannelLabel : L"RAM");
        badgeText = ramTag + L" • " + std::to_wstring(maxHz) + L" Hz";
    }
    const float pillW = (std::clamp)(draw::MeasureTextWidth(ui, badgeText, ui.fontBadge, 240.0f) + 22.0f, 108.0f, 240.0f);
    const D2D1_RECT_F pillR = D2D1::RectF(
        m.headerRect.right - pillW,
        m.headerRect.top + 6.0f,
        m.headerRect.right,
        m.headerRect.top + 28.0f);

    draw::DrawTextEllipsis(
        ui,
        L"Công cụ chuyên sâu & BIOS",
        titleFmt,
        D2D1::RectF(m.headerRect.left, m.headerRect.top, pillR.left - 10.0f, m.headerRect.top + 26.0f),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
    draw::DrawTextEllipsis(
        ui,
        L"Công cụ sống độ trễ thấp, dọn gói Driver thừa an toàn, hướng dẫn BIOS UEFI & công cụ chuyên sâu",
        ui.fontSmall,
        D2D1::RectF(m.headerRect.left, m.headerRect.top + 26.0f, m.headerRect.right, m.headerRect.bottom),
        Theme::HEADER_SUBTITLE,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);
    DrawStatusPill(ui, pillR, badgeText, badgeBg, badgeBd, badgeTx, busy_, Theme::RISK49_WARN_ACCENT);

    // 3-Sub-Tab Strip with Sliding Underline Pill
    draw::FillRoundRect(ui, m.tabBarRect, 11.0f, Theme::SEG_WRAP_BG);
    draw::DrawRoundRect(ui, m.tabBarRect, 11.0f, Theme::BORDER_DEFAULT, 1.0f);

    for (int i = 0; i < kSubTabCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& tr = m.subTabRects[idx];
        const bool active = (activeSubTab_ == i);
        const bool hov = (activeModal_ == ActiveModal::None && hover_.kind == HitKind::SubTab && hover_.index == i);

        if (active) {
            draw::FillRoundRect(ui, tr, 8.0f, Theme::BG_CARD);
            draw::DrawRoundRect(ui, tr, 8.0f, Theme::SEG_ACTIVE_BORDER, 1.0f);
        } else if (hov) {
            draw::FillRoundRect(ui, tr, 8.0f, Theme::BG_SURFACE_HOVER);
        }

        std::wstring label(kSubTabLabels[idx]);
        if (i == 1 && orphanScannedOnce_ && !orphanDrivers_.empty()) {
            label += L" (" + std::to_wstring(orphanDrivers_.size()) + L")";
        }

        draw::DrawTextEllipsis(
            ui,
            label,
            btnFmt,
            D2D1::RectF(tr.left + 8.0f, tr.top, tr.right - 8.0f, tr.bottom),
            active ? Theme::SIDEBAR_ACTIVE_TEXT : (hov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY),
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
    }

    // Sliding underline indicator
    if (tabUnderlineWidth_ > 4.0f) {
        const D2D1_RECT_F ulR = D2D1::RectF(
            tabUnderlineLeft_,
            m.tabBarRect.bottom - 3.5f,
            tabUnderlineLeft_ + tabUnderlineWidth_,
            m.tabBarRect.bottom - 1.0f);
        draw::FillRoundRect(ui, ulR, 1.25f, Theme::VERTICAL_BAR_ACTIVE);
    }
}

void ProToolsSubView::RenderSubTabLiveTools(const UiResources& ui, const LayoutMetrics& m) const {
    IDWriteTextFormat* secFmt = fontSection14Bold_ ? fontSection14Bold_ : ui.fontHeading;
    IDWriteTextFormat* cardTitleFmt = fontCardTitle13Semi_ ? fontCardTitle13Semi_ : ui.fontCardTitle;
    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    IDWriteTextFormat* descFmt = fontDesc115_ ? fontDesc115_ : ui.fontSmall;
    IDWriteTextFormat* monoFmt = fontMono11Semi_ ? fontMono11Semi_ : ui.fontBadge;

    // -----------------------------------------------------------------------
    // Card 0: Timer Độ phân giải 0.5ms
    // -----------------------------------------------------------------------
    {
        const D2D1_RECT_F& c = m.topCards[0];
        RenderElevatedCard(ui, c, kCardRadius);

        const std::wstring timerPillText = timer05MsActive_
            ? (L"Đang bật • " + FormatMsTwoDecimals(currentTimerMs_))
            : (L"Mặc định • " + FormatMsTwoDecimals(currentTimerMs_));
        const float pW = (std::clamp)(draw::MeasureTextWidth(ui, timerPillText, ui.fontBadge, 150.0f) + 24.0f, 96.0f, 152.0f);
        const D2D1_RECT_F pR = D2D1::RectF(c.right - 14.0f - pW, c.top + 12.0f, c.right - 14.0f, c.top + 32.0f);

        draw::DrawTextEllipsis(
            ui,
            L"Timer độ phân giải 0.5ms",
            cardTitleFmt,
            D2D1::RectF(c.left + 14.0f, c.top + 11.0f, pR.left - 8.0f, c.top + 33.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        DrawStatusPill(
            ui,
            pR,
            timerPillText,
            timer05MsActive_ ? Theme::RISK49_SAFE_BG : Theme::BG_SURFACE_SUBTLE,
            timer05MsActive_ ? Theme::RISK49_SAFE_BORDER : Theme::BORDER_DEFAULT,
            timer05MsActive_ ? Theme::RISK49_SAFE_ACCENT : Theme::TEXT_SECONDARY,
            true,
            timer05MsActive_ ? Theme::RISK49_SAFE_ACCENT : Theme::TEXT_MUTED);

        draw::DrawTextClipped(
            ui,
            L"Giảm độ trễ khung hình và tăng độ chính xác hẹn giờ khi chơi game; tự nhả về mặc định khi thoát.",
            descFmt,
            D2D1::RectF(c.left + 14.0f, c.top + 37.0f, c.right - 14.0f, m.btnTimerToggle.top - 4.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
            true);

        const bool hov = !busy_ && hover_.kind == HitKind::BtnToggleTimer05Ms;
        const bool prs = !busy_ && pressed_.kind == HitKind::BtnToggleTimer05Ms;
        if (timer05MsActive_) {
            DrawDangerSoftButton(ui, m.btnTimerToggle, 8.0f, hov, prs, !busy_, L"Tắt 0.5ms", btnFmt);
        } else {
            DrawPrimaryButton(ui, m.btnTimerToggle, 8.0f, hov, prs, !busy_, brPrimaryCyan_, brPrimaryCyanHover_, L"Bật 0.5ms", btnFmt);
        }
    }

    // -----------------------------------------------------------------------
    // Card 1: Tự xả Standby RAM (ISLC)
    // -----------------------------------------------------------------------
    {
        const D2D1_RECT_F& c = m.topCards[1];
        RenderElevatedCard(ui, c, kCardRadius);

        const std::wstring_view pillLbl = autoStandbyActive_ ? L"Đang giám sát" : L"Tắt (0% CPU)";
        const float pW = (std::clamp)(draw::MeasureTextWidth(ui, pillLbl, ui.fontBadge, 130.0f) + 24.0f, 88.0f, 128.0f);
        const D2D1_RECT_F pR = D2D1::RectF(c.right - 14.0f - pW, c.top + 12.0f, c.right - 14.0f, c.top + 32.0f);

        draw::DrawTextEllipsis(
            ui,
            L"Tự xả Standby RAM (ISLC)",
            cardTitleFmt,
            D2D1::RectF(c.left + 14.0f, c.top + 11.0f, pR.left - 8.0f, c.top + 33.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        DrawStatusPill(
            ui,
            pR,
            pillLbl,
            autoStandbyActive_ ? Theme::RISK49_SAFE_BG : Theme::BG_SURFACE_SUBTLE,
            autoStandbyActive_ ? Theme::RISK49_SAFE_BORDER : Theme::BORDER_DEFAULT,
            autoStandbyActive_ ? Theme::RISK49_SAFE_ACCENT : Theme::TEXT_SECONDARY,
            true,
            autoStandbyActive_ ? Theme::RISK49_SAFE_ACCENT : Theme::TEXT_MUTED);

        std::wstring standbySub;
        if (autoPurgeCount_ > 0u) {
            standbySub = L"Đã xả tự động " + std::to_wstring(autoPurgeCount_) +
                         L" lần • Gần nhất giải phóng " + std::to_wstring(lastPurgeFreedMb_) +
                         L" MB (an toàn, không đóng app).";
        } else {
            standbySub = L"Tự giải phóng danh sách bộ nhớ chờ khi RAM trống < 1024 MB mà không làm khựng game.";
        }
        draw::DrawTextClipped(
            ui,
            standbySub,
            descFmt,
            D2D1::RectF(c.left + 14.0f, c.top + 37.0f, c.right - 14.0f, m.btnAutoStandbyToggle.top - 4.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
            true);

        const bool hovAuto = !busy_ && hover_.kind == HitKind::BtnToggleAutoStandby;
        const bool prsAuto = !busy_ && pressed_.kind == HitKind::BtnToggleAutoStandby;
        if (autoStandbyActive_) {
            DrawDangerSoftButton(ui, m.btnAutoStandbyToggle, 8.0f, hovAuto, prsAuto, !busy_, L"Tắt tự xả", btnFmt);
        } else {
            DrawPrimaryButton(ui, m.btnAutoStandbyToggle, 8.0f, hovAuto, prsAuto, !busy_, brPrimaryCyan_, brPrimaryCyanHover_, L"Bật tự xả", btnFmt);
        }

        const bool hovPurge = !busy_ && hover_.kind == HitKind::BtnPurgeStandbyNow;
        const bool prsPurge = !busy_ && pressed_.kind == HitKind::BtnPurgeStandbyNow;
        DrawTactileIceButton(ui, m.btnPurgeStandbyNow, 8.0f, hovPurge, prsPurge, busy_, brIceBtn_, brIceBtnHover_, L"Xả ngay", btnFmt);
    }

    // -----------------------------------------------------------------------
    // Card 2: SSD ReTrim & Tần số quét tối đa
    // -----------------------------------------------------------------------
    {
        const D2D1_RECT_F& c = m.topCards[2];
        RenderElevatedCard(ui, c, kCardRadius);

        const uint32_t curHz = (refresh_.currentHz > 0u) ? refresh_.currentHz : (hw_.displayHz > 0u ? hw_.displayHz : 60u);
        const uint32_t maxHz = (refresh_.maxHz >= curHz && refresh_.maxHz > 0u) ? refresh_.maxHz : curHz;
        const std::wstring hzPill = std::to_wstring(curHz) + L" Hz → " + std::to_wstring(maxHz) + L" Hz";
        const float pW = (std::clamp)(draw::MeasureTextWidth(ui, hzPill, ui.fontBadge, 140.0f) + 18.0f, 84.0f, 134.0f);
        const D2D1_RECT_F pR = D2D1::RectF(c.right - 14.0f - pW, c.top + 12.0f, c.right - 14.0f, c.top + 32.0f);

        draw::DrawTextEllipsis(
            ui,
            L"SSD ReTrim & Tần số quét tối đa",
            cardTitleFmt,
            D2D1::RectF(c.left + 14.0f, c.top + 11.0f, pR.left - 8.0f, c.top + 33.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const bool alreadyMax = (curHz >= maxHz);
        DrawStatusPill(
            ui,
            pR,
            hzPill,
            alreadyMax ? Theme::RISK49_SAFE_BG : Theme::PRO49_TAG_REC_BG,
            alreadyMax ? Theme::RISK49_SAFE_BORDER : Theme::HEADER_PILL_BORDER,
            alreadyMax ? Theme::RISK49_SAFE_ACCENT : Theme::PRO49_TAG_REC_TEXT);

        const bool ssdBlocked = hw_.storageTypeKnown && !hw_.isSystemSsd;
        const std::wstring subText = ssdBlocked
            ? L"Ổ hệ thống là HDD (đã khóa ReTrim SSD) • Đặt tần số quét tối đa cho màn hình chính."
            : L"Gửi lệnh ReTrim dọn khối trống cho ổ SSD C: và kích hoạt tần số quét tối đa 1 chạm.";
        draw::DrawTextClipped(
            ui,
            subText,
            descFmt,
            D2D1::RectF(c.left + 14.0f, c.top + 37.0f, c.right - 14.0f, m.btnRunSsdReTrim.top - 4.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
            true);

        const bool hovTrim = !busy_ && !ssdBlocked && hover_.kind == HitKind::BtnRunSsdReTrim;
        const bool prsTrim = !busy_ && !ssdBlocked && pressed_.kind == HitKind::BtnRunSsdReTrim;
        DrawTactileIceButton(
            ui,
            m.btnRunSsdReTrim,
            8.0f,
            hovTrim,
            prsTrim,
            busy_ || ssdBlocked,
            brIceBtn_,
            brIceBtnHover_,
            ssdBlocked ? L"Chỉ dùng cho SSD" : L"Tối ưu SSD (ReTrim)",
            btnFmt);

        const std::wstring hzBtnLbl = L"Đặt " + std::to_wstring(maxHz) + L" Hz 1-Click";
        const bool hovHz = !busy_ && hover_.kind == HitKind::BtnApplyMaxRefresh;
        const bool prsHz = !busy_ && pressed_.kind == HitKind::BtnApplyMaxRefresh;
        DrawSecondaryButton(ui, m.btnApplyMaxRefresh, 8.0f, hovHz, prsHz, !busy_, hzBtnLbl, btnFmt);
    }

    // -----------------------------------------------------------------------
    // Card 3: Bộ nhớ RAM & Phần cứng (Real Single/Dual-Channel)
    // -----------------------------------------------------------------------
    {
        const D2D1_RECT_F& c = m.topCards[3];
        RenderElevatedCard(ui, c, kCardRadius);

        const bool isDual = (ram_.channelCount >= 2) || hw_.isDualChannel;
        const bool isSingle = (ram_.channelCount == 1);
        const std::wstring chLabel = !ram_.channelLabel.empty()
            ? ram_.channelLabel
            : (!hw_.ramChannelLabel.empty() ? hw_.ramChannelLabel : (isDual ? L"Dual-Channel" : L"Đang nhận diện"));
        const float pW = (std::clamp)(draw::MeasureTextWidth(ui, chLabel, ui.fontBadge, 140.0f) + 22.0f, 84.0f, 136.0f);
        const D2D1_RECT_F pR = D2D1::RectF(c.right - 14.0f - pW, c.top + 12.0f, c.right - 14.0f, c.top + 32.0f);

        draw::DrawTextEllipsis(
            ui,
            L"Bộ nhớ RAM & Phần cứng",
            cardTitleFmt,
            D2D1::RectF(c.left + 14.0f, c.top + 11.0f, pR.left - 8.0f, c.top + 33.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        DrawStatusPill(
            ui,
            pR,
            chLabel,
            isDual ? Theme::RISK49_SAFE_BG : (isSingle ? Theme::RISK49_WARN_BG : Theme::BG_SURFACE_SUBTLE),
            isDual ? Theme::RISK49_SAFE_BORDER : (isSingle ? Theme::RISK49_WARN_BORDER : Theme::BORDER_DEFAULT),
            isDual ? Theme::RISK49_SAFE_ACCENT : (isSingle ? Theme::RISK49_WARN_ACCENT : Theme::TEXT_SECONDARY),
            true,
            isDual ? Theme::RISK49_SAFE_ACCENT : (isSingle ? Theme::RISK49_WARN_ACCENT : Theme::TEXT_MUTED));

        std::wstring ramLine = ram_.summaryLine;
        if (ramLine.empty()) {
            const double totalGb = (ram_.totalGb > 0.1) ? ram_.totalGb : hw_.ramTotalGB;
            ramLine = (totalGb > 0.1 ? FormatOneDecimalGb(totalGb) : L"RAM hệ thống");
            if (ram_.dimmCount > 0) {
                ramLine += L" • " + std::to_wstring(ram_.dimmCount) + L" thanh";
            }
            if (ram_.speedMHz > 0u) {
                ramLine += L" • " + std::to_wstring(ram_.speedMHz) + L" MHz";
            }
        }
        draw::DrawTextEllipsis(
            ui,
            ramLine,
            btnFmt,
            D2D1::RectF(c.left + 14.0f, c.top + 42.0f, c.right - 14.0f, c.top + 62.0f),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const std::wstring diskTag = hw_.storageTypeKnown
            ? (hw_.isSystemSsd ? L"Ổ hệ thống: SSD" : L"Ổ hệ thống: HDD")
            : L"Ổ hệ thống: SSD";
        const std::wstring gpuTag = !hw_.gpuVendorLabel.empty() ? hw_.gpuVendorLabel : L"GPU";
        const uint32_t threads = coreUsage_.logicalCores > 0u ? coreUsage_.logicalCores : hw_.logicalThreads;
        std::wstring hwLine2 = diskTag + L"  •  " + gpuTag;
        if (threads > 0u) {
            hwLine2 += L"  •  " + std::to_wstring(threads) + L" luồng CPU";
        }
        draw::DrawTextEllipsis(
            ui,
            hwLine2,
            descFmt,
            D2D1::RectF(c.left + 14.0f, c.top + 64.0f, c.right - 14.0f, c.top + 84.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const std::wstring hintLine = isSingle
            ? L"Gợi ý: Lắp thêm 1 thanh RAM cùng bus để mở Dual-Channel (+15–25% 1% Low FPS)."
            : L"Cấu hình kênh nhớ & ổ đĩa đã nhận diện trực tiếp từ phần cứng thật.";
        draw::DrawTextEllipsis(
            ui,
            hintLine,
            ui.fontBadge,
            D2D1::RectF(c.left + 14.0f, c.top + 86.0f, c.right - 14.0f, c.bottom - 8.0f),
            isSingle ? Theme::RISK49_WARN_ACCENT : Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
    }

    // -----------------------------------------------------------------------
    // Per-Core CPU Monitor Card (ZERO per-frame heap allocations!)
    // -----------------------------------------------------------------------
    {
        const D2D1_RECT_F& pc = m.perCoreCard;
        RenderElevatedCard(ui, pc, kCardRadius);

        wchar_t summaryBuf[64]{};
        const uint32_t coreCountDisp = coreUsage_.logicalCores > 0u
            ? coreUsage_.logicalCores
            : static_cast<uint32_t>(coreUsage_.coreLoadPct.size());
        std::swprintf(summaryBuf, std::size(summaryBuf), L"Tổng CPU: %d%% • %u luồng",
                      (std::clamp)(coreUsage_.totalCpuPct, 0, 100),
                      static_cast<unsigned>(coreCountDisp));
        const std::wstring_view summarySv(summaryBuf);
        const float sumW = (std::clamp)(draw::MeasureTextWidth(ui, summarySv, ui.fontBadge, 180.0f) + 20.0f, 118.0f, 180.0f);
        const D2D1_RECT_F sumPill = D2D1::RectF(pc.right - 14.0f - sumW, pc.top + 12.0f, pc.right - 14.0f, pc.top + 32.0f);

        draw::DrawTextEllipsis(
            ui,
            L"Giám sát tải từng luồng CPU",
            secFmt,
            D2D1::RectF(pc.left + kCardPadX, pc.top + 10.0f, sumPill.left - 8.0f, pc.top + 31.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
        draw::DrawTextEllipsis(
            ui,
            L"Chỉ đo khi mở mục này (0% CPU khi rời tab)",
            ui.fontBadge,
            D2D1::RectF(pc.left + kCardPadX, pc.top + 31.0f, pc.right - kCardPadX, pc.top + 47.0f),
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
        DrawStatusPill(ui, sumPill, summarySv, Theme::PRO49_TAG_REC_BG, Theme::HEADER_PILL_BORDER, Theme::PRO49_TAG_REC_TEXT);

        const size_t shownCores = (std::min)(coreUsage_.coreLoadPct.size(), static_cast<size_t>(64u));
        if (shownCores == 0u) {
            draw::DrawTextEllipsis(
                ui,
                L"Đang lấy mẫu tải từng nhân CPU...",
                ui.fontSmall,
                D2D1::RectF(pc.left + kCardPadX, pc.top + 52.0f, pc.right - kCardPadX, pc.bottom - 10.0f),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
        } else {
            const int cols = ComputeCoreGridCols(shownCores);
            const float gx0 = pc.left + kCardPadX;
            const float gx1 = pc.right - kCardPadX;
            const float colGap = 12.0f;
            const float cellW = (std::max)(60.0f, (gx1 - gx0 - colGap * static_cast<float>(cols - 1)) / static_cast<float>(cols));
            const float gridTop = pc.top + 54.0f;

            wchar_t lblBuf[16]{};
            wchar_t pctBuf[16]{};

            for (size_t i = 0; i < shownCores; ++i) {
                const int r = static_cast<int>(i) / cols;
                const int col = static_cast<int>(i) % cols;
                const float x = gx0 + static_cast<float>(col) * (cellW + colGap);
                const float y = gridTop + static_cast<float>(r) * 28.0f;
                const float cy = y + 12.0f;
                const int pct = (std::clamp)(coreUsage_.coreLoadPct[i], 0, 100);

                std::swprintf(lblBuf, std::size(lblBuf), L"C%u", static_cast<unsigned>(i));
                std::swprintf(pctBuf, std::size(pctBuf), L"%d%%", pct);

                const float lblW = 24.0f;
                const float pctW = 30.0f;
                draw::DrawTextClipped(
                    ui,
                    lblBuf,
                    monoFmt,
                    D2D1::RectF(x, y, x + lblW, y + 24.0f),
                    Theme::TEXT_SECONDARY,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                    false);

                const D2D1_RECT_F trackR = D2D1::RectF(x + lblW + 4.0f, cy - 4.0f, x + cellW - pctW - 4.0f, cy + 4.0f);
                draw::FillRoundRect(ui, trackR, 4.0f, Theme::PRO49_CORE_BAR_BG);

                if (pct > 0 && trackR.right > trackR.left) {
                    const float fillW = (std::max)(4.0f, (trackR.right - trackR.left) * (static_cast<float>(pct) / 100.0f));
                    const D2D1_COLOR_F barCol = (pct >= 80)
                        ? Theme::PRO49_CORE_BAR_HIGH
                        : ((pct >= 45) ? Theme::PRO49_CORE_BAR_MID : Theme::PRO49_CORE_BAR_LOW);
                    draw::FillRoundRect(
                        ui,
                        D2D1::RectF(trackR.left, trackR.top, (std::min)(trackR.right, trackR.left + fillW), trackR.bottom),
                        4.0f,
                        barCol);
                }

                draw::DrawTextClipped(
                    ui,
                    pctBuf,
                    monoFmt,
                    D2D1::RectF(x + cellW - pctW, y, x + cellW, y + 24.0f),
                    (pct >= 80) ? Theme::RISK49_WARN_ACCENT : Theme::TEXT_PRIMARY,
                    DWRITE_TEXT_ALIGNMENT_TRAILING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                    false);
            }
        }
    }

    // -----------------------------------------------------------------------
    // Running Apps Affinity & High-Performance GPU Card
    // -----------------------------------------------------------------------
    {
        const D2D1_RECT_F& ac = m.appsCard;
        RenderElevatedCard(ui, ac, kCardRadius);

        draw::DrawTextEllipsis(
            ui,
            L"Ghim nhân CPU & Ưu tiên GPU Cao cho Game / Giả lập",
            secFmt,
            D2D1::RectF(ac.left + kCardPadX, ac.top + 12.0f, m.btnRefreshApps.left - 10.0f, ac.top + 33.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
        draw::DrawTextEllipsis(
            ui,
            L"Loại trừ Nhân 0 để giảm tranh chấp ngắt DPC và ép chạy GPU hiệu năng cao cho từng tiến trình.",
            ui.fontSmall,
            D2D1::RectF(ac.left + kCardPadX, ac.top + 34.0f, m.btnRefreshApps.left - 10.0f, ac.top + 54.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const bool hovRef = !busy_ && hover_.kind == HitKind::BtnRefreshApps;
        const bool prsRef = !busy_ && pressed_.kind == HitKind::BtnRefreshApps;
        DrawTactileIceButton(ui, m.btnRefreshApps, 8.0f, hovRef, prsRef, busy_, brIceBtn_, brIceBtnHover_, L"Quét lại tiến trình", btnFmt);

        draw::DrawLine(ui, ac.left + 12.0f, ac.top + 60.0f, ac.right - 12.0f, ac.top + 60.0f, Theme::DIVIDER_SOFT, 1.0f);

        if (m.appRows.empty()) {
            draw::DrawTextEllipsis(
                ui,
                L"Nhấn \"Quét lại tiến trình\" để liệt kê game, giả lập hoặc ứng dụng người dùng đang mở.",
                ui.fontSmall,
                D2D1::RectF(ac.left + 16.0f, ac.top + 66.0f, ac.right - 16.0f, ac.bottom - 10.0f),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
        } else {
            const DWORD_PTR ex0Mask = ComputeExcludeCore0Mask();
            for (size_t i = 0; i < m.appRows.size(); ++i) {
                const AppRowRects& ar = m.appRows[i];
                const RunningAppTarget& app = runningApps_[i];
                const bool rowHov = (activeModal_ == ActiveModal::None &&
                                     hover_.index == static_cast<int>(i) &&
                                     (hover_.kind == HitKind::AppExcludeCore0 ||
                                      hover_.kind == HitKind::AppResetAllCores ||
                                      hover_.kind == HitKind::AppToggleGpuHigh));
                if (rowHov) {
                    draw::FillRoundRect(ui, ar.row, 8.0f, Theme::ROW_HOVER);
                }
                if (i + 1u < m.appRows.size()) {
                    draw::DrawLine(ui, ar.row.left + 6.0f, ar.row.bottom - 0.5f, ar.row.right - 6.0f, ar.row.bottom - 0.5f, Theme::ROW_DIVIDER, 1.0f);
                }

                const bool isCore0Excluded = (app.affinityMask != 0u) && ((app.affinityMask & 1ULL) == 0ULL);
                const float textRight = ar.btnExcludeCore0.left - 10.0f;
                draw::DrawTextEllipsis(
                    ui,
                    app.exeName.empty() ? L"Ứng dụng" : app.exeName,
                    cardTitleFmt,
                    D2D1::RectF(ar.row.left + 8.0f, ar.row.top + 4.0f, textRight, ar.row.top + 23.0f),
                    Theme::TEXT_PRIMARY,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                    false);

                std::wstring meta = L"PID " + std::to_wstring(app.pid);
                meta += isCore0Excluded ? L" • Đang bỏ Nhân 0" : L" • Đang chạy mọi nhân";
                if (app.hasHighPerfGpuPref) {
                    meta += L" • GPU Cao: BẬT";
                }
                draw::DrawTextEllipsis(
                    ui,
                    meta,
                    ui.fontBadge,
                    D2D1::RectF(ar.row.left + 8.0f, ar.row.top + 23.0f, textRight, ar.row.bottom - 4.0f),
                    isCore0Excluded || app.hasHighPerfGpuPref ? Theme::ACCENT_TEXT : Theme::TEXT_SECONDARY,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                    false);

                const bool hovNo0 = !busy_ && hover_.kind == HitKind::AppExcludeCore0 && hover_.index == static_cast<int>(i);
                const bool prsNo0 = !busy_ && pressed_.kind == HitKind::AppExcludeCore0 && pressed_.index == static_cast<int>(i);
                if (isCore0Excluded && ex0Mask != static_cast<DWORD_PTR>(1u)) {
                    DrawTactileIceButton(ui, ar.btnExcludeCore0, 7.0f, hovNo0, prsNo0, busy_, brIceBtn_, brIceBtnHover_, L"Bỏ nhân 0", btnFmt);
                } else {
                    DrawSecondaryButton(ui, ar.btnExcludeCore0, 7.0f, hovNo0, prsNo0, !busy_, L"Bỏ nhân 0", btnFmt);
                }

                const bool hovAll = !busy_ && hover_.kind == HitKind::AppResetAllCores && hover_.index == static_cast<int>(i);
                const bool prsAll = !busy_ && pressed_.kind == HitKind::AppResetAllCores && pressed_.index == static_cast<int>(i);
                DrawSecondaryButton(ui, ar.btnAllCores, 7.0f, hovAll, prsAll, !busy_, L"Mọi nhân", btnFmt);

                const bool canGpu = !busy_ && !app.fullPath.empty();
                const bool hovGpu = canGpu && hover_.kind == HitKind::AppToggleGpuHigh && hover_.index == static_cast<int>(i);
                const bool prsGpu = canGpu && pressed_.kind == HitKind::AppToggleGpuHigh && pressed_.index == static_cast<int>(i);
                if (app.hasHighPerfGpuPref && canGpu) {
                    draw::FillRoundRect(ui, ar.btnGpuHigh, 7.0f, (hovGpu || prsGpu) ? Theme::RISK49_SAFE_BORDER : Theme::RISK49_SAFE_BG);
                    draw::DrawRoundRect(ui, ar.btnGpuHigh, 7.0f, Theme::RISK49_SAFE_ACCENT, 1.0f);
                    draw::DrawTextEllipsis(
                        ui,
                        L"GPU Cao ✓",
                        btnFmt,
                        ar.btnGpuHigh,
                        Theme::RISK49_SAFE_ACCENT,
                        DWRITE_TEXT_ALIGNMENT_CENTER,
                        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                        false);
                } else {
                    DrawSecondaryButton(ui, ar.btnGpuHigh, 7.0f, hovGpu, prsGpu, canGpu, L"GPU Cao", btnFmt);
                }
            }
        }
    }
}

void ProToolsSubView::RenderSubTabOrphanDrivers(const UiResources& ui, const LayoutMetrics& m) const {
    IDWriteTextFormat* secFmt = fontSection14Bold_ ? fontSection14Bold_ : ui.fontHeading;
    IDWriteTextFormat* cardTitleFmt = fontCardTitle13Semi_ ? fontCardTitle13Semi_ : ui.fontCardTitle;
    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    IDWriteTextFormat* descFmt = fontDesc115_ ? fontDesc115_ : ui.fontSmall;

    // 1. High-Risk Safety Header Card
    {
        const D2D1_RECT_F& hc = m.driverHeaderCard;
        RenderElevatedCard(ui, hc, kCardRadius);

        // Left 4px vertical red risk strip
        draw::FillRoundRect(
            ui,
            D2D1::RectF(hc.left + 2.0f, hc.top + 10.0f, hc.left + 6.0f, hc.bottom - 10.0f),
            2.0f,
            Theme::RISK49_HIGH_STRIP);

        const float hCy = hc.top + 28.0f;
        icons::DrawShieldAlertMini(
            ui,
            D2D1::RectF(hc.left + 16.0f, hCy - 8.0f, hc.left + 32.0f, hCy + 8.0f),
            Theme::RISK49_HIGH_ACCENT);

        const D2D1_RECT_F riskPill = D2D1::RectF(
            m.btnScanOrphanDrivers.left - 10.0f - 86.0f,
            hc.top + 18.0f,
            m.btnScanOrphanDrivers.left - 10.0f,
            hc.top + 40.0f);
        DrawStatusPill(
            ui,
            riskPill,
            L"Rủi ro cao",
            Theme::RISK49_HIGH_BG,
            Theme::RISK49_HIGH_BORDER,
            Theme::RISK49_HIGH_ACCENT);

        draw::DrawTextEllipsis(
            ui,
            L"Dọn gói Driver thừa không còn sử dụng",
            secFmt,
            D2D1::RectF(hc.left + 40.0f, hc.top + 14.0f, riskPill.left - 8.0f, hc.top + 42.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const bool hovScan = !busy_ && hover_.kind == HitKind::BtnScanOrphanDrivers;
        const bool prsScan = !busy_ && pressed_.kind == HitKind::BtnScanOrphanDrivers;
        DrawPrimaryButton(
            ui,
            m.btnScanOrphanDrivers,
            9.0f,
            hovScan,
            prsScan,
            !busy_,
            brPrimaryCyan_,
            brPrimaryCyanHover_,
            busy_ ? L"Đang quét..." : L"Quét Driver thừa",
            btnFmt);

        const D2D1_RECT_F noticeR = D2D1::RectF(hc.left + 16.0f, hc.top + 54.0f, hc.right - 16.0f, hc.bottom - 12.0f);
        draw::FillRoundRect(ui, noticeR, 9.0f, Theme::RISK49_WARN_BG);
        draw::DrawRoundRect(ui, noticeR, 9.0f, Theme::RISK49_WARN_BORDER, 1.0f);
        icons::DrawWarnTriangleMini(
            ui,
            D2D1::RectF(noticeR.left + 10.0f, noticeR.top + 14.0f, noticeR.left + 24.0f, noticeR.top + 28.0f),
            Theme::RISK49_WARN_ACCENT);
        draw::DrawTextClipped(
            ui,
            L"Chỉ quét gói oemXX.inf cũ không gắn thiết bị — tự sao lưu trước khi xóa — khóa cứng Driver Khởi động / Ổ cứng / Mạng / Âm thanh / Màn hình.",
            descFmt,
            D2D1::RectF(noticeR.left + 32.0f, noticeR.top + 6.0f, noticeR.right - 10.0f, noticeR.bottom - 6.0f),
            Theme::RISK49_WARN_ACCENT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            true);
    }

    // 2. Scanned Orphan Drivers List Card
    {
        const D2D1_RECT_F& lc = m.driverListCard;
        RenderElevatedCard(ui, lc, kCardRadius);

        const std::wstring listTitle = orphanScannedOnce_
            ? (L"Danh sách gói Driver thừa an toàn để gỡ (" + std::to_wstring(orphanDrivers_.size()) + L")")
            : L"Danh sách gói Driver thừa";
        draw::DrawTextEllipsis(
            ui,
            listTitle,
            cardTitleFmt,
            D2D1::RectF(lc.left + kCardPadX, lc.top + 10.0f, lc.right - kCardPadX, lc.top + 32.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
        draw::DrawLine(ui, lc.left + 12.0f, lc.top + 38.0f, lc.right - 12.0f, lc.top + 38.0f, Theme::DIVIDER_SOFT, 1.0f);

        if (orphanDrivers_.empty()) {
            const float cx = (lc.left + lc.right) * 0.5f;
            const float cy = (lc.top + 42.0f + lc.bottom) * 0.5f;
            draw::FillCircle(ui, cx, cy - 22.0f, 18.0f, orphanScannedOnce_ ? Theme::RISK49_SAFE_BG : Theme::ICON_BOX_BG);
            icons::DrawShieldCheckMini(
                ui,
                D2D1::RectF(cx - 8.5f, cy - 30.5f, cx + 8.5f, cy - 13.5f),
                orphanScannedOnce_ ? Theme::RISK49_SAFE_ACCENT : Theme::ICON_STROKE);

            const std::wstring_view emptyTitle = orphanScannedOnce_
                ? L"Không phát hiện gói Driver thừa nào!"
                : L"Chưa quét kho trình điều khiển của Windows";
            const std::wstring_view emptySub = orphanScannedOnce_
                ? L"Mọi gói trình điều khiển đang có đều gắn với phần cứng hoạt động hoặc thuộc nhóm được bảo vệ."
                : L"Nhấn \"Quét Driver thừa\" ở phía trên để kiểm tra an toàn các gói oemXX.inf cũ không còn dùng.";

            draw::DrawTextEllipsis(
                ui,
                emptyTitle,
                cardTitleFmt,
                D2D1::RectF(lc.left + 20.0f, cy + 2.0f, lc.right - 20.0f, cy + 24.0f),
                Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
            draw::DrawTextEllipsis(
                ui,
                emptySub,
                ui.fontSmall,
                D2D1::RectF(lc.left + 20.0f, cy + 24.0f, lc.right - 20.0f, cy + 44.0f),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
        } else {
            for (size_t i = 0; i < m.driverRows.size(); ++i) {
                const DriverRowRects& dr = m.driverRows[i];
                const OrphanDriverEntry& item = orphanDrivers_[i];
                const bool hovRow = (activeModal_ == ActiveModal::None &&
                                     hover_.kind == HitKind::BtnDeleteOrphanDriver &&
                                     hover_.index == static_cast<int>(i));
                if (hovRow) {
                    draw::FillRoundRect(ui, dr.row, 8.0f, Theme::ROW_HOVER);
                }
                if (i + 1u < m.driverRows.size()) {
                    draw::DrawLine(ui, dr.row.left + 4.0f, dr.row.bottom - 0.5f, dr.row.right - 4.0f, dr.row.bottom - 0.5f, Theme::ROW_DIVIDER, 1.0f);
                }

                const float pubW = (std::clamp)(draw::MeasureTextWidth(ui, item.publishedName, ui.fontBadge, 110.0f) + 16.0f, 68.0f, 108.0f);
                const D2D1_RECT_F pubPill = D2D1::RectF(dr.row.left + 6.0f, dr.row.top + 9.0f, dr.row.left + 6.0f + pubW, dr.row.top + 29.0f);
                DrawStatusPill(ui, pubPill, item.publishedName, Theme::PRO49_TAG_REC_BG, Theme::HEADER_PILL_BORDER, Theme::PRO49_TAG_REC_TEXT);

                draw::DrawTextEllipsis(
                    ui,
                    item.originalName.empty() ? L"Gói trình điều khiển bên thứ ba" : item.originalName,
                    cardTitleFmt,
                    D2D1::RectF(pubPill.right + 8.0f, dr.row.top + 8.0f, dr.btnDelete.left - 10.0f, dr.row.top + 30.0f),
                    Theme::TEXT_PRIMARY,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                    false);

                std::wstring detailLine = L"Nhà cung cấp: " + (item.provider.empty() ? L"Không rõ" : item.provider) +
                                          L"  •  Nhóm: " + (item.className.empty() ? L"Khác" : item.className);
                if (!item.versionDate.empty()) {
                    detailLine += L"  •  " + item.versionDate;
                }
                draw::DrawTextEllipsis(
                    ui,
                    detailLine,
                    ui.fontSmall,
                    D2D1::RectF(dr.row.left + 6.0f, dr.row.top + 34.0f, dr.btnDelete.left - 10.0f, dr.row.bottom - 6.0f),
                    Theme::TEXT_SECONDARY,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                    false);

                const bool hovDel = !busy_ && hover_.kind == HitKind::BtnDeleteOrphanDriver && hover_.index == static_cast<int>(i);
                const bool prsDel = !busy_ && pressed_.kind == HitKind::BtnDeleteOrphanDriver && pressed_.index == static_cast<int>(i);
                DrawDangerSoftButton(ui, dr.btnDelete, 8.0f, hovDel, prsDel, !busy_, L"Sao lưu & Xóa", btnFmt);
            }
        }
    }
}

void ProToolsSubView::RenderSubTabBiosAndTools(const UiResources& ui, const LayoutMetrics& m) const {
    IDWriteTextFormat* secFmt = fontSection14Bold_ ? fontSection14Bold_ : ui.fontHeading;
    IDWriteTextFormat* cardTitleFmt = fontCardTitle13Semi_ ? fontCardTitle13Semi_ : ui.fontCardTitle;
    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    IDWriteTextFormat* descFmt = fontDesc115_ ? fontDesc115_ : ui.fontSmall;

    // -----------------------------------------------------------------------
    // Card 1: BIOS UEFI & Bảo dưỡng Phần cứng (ZERO fake toggles!)
    // -----------------------------------------------------------------------
    {
        const D2D1_RECT_F& bc = m.biosCard;
        RenderElevatedCard(ui, bc, kCardRadius);

        // Top subtle BIOS banner band (rounded top corners, crisp flat bottom divider edge)
        const float bandR = kCardRadius - 1.0f;
        const D2D1_RECT_F topBand = D2D1::RectF(bc.left + 1.0f, bc.top + 1.0f, bc.right - 1.0f, bc.top + 58.0f);
        draw::FillRoundRect(ui, topBand, bandR, Theme::PRO49_BIOS_BG);
        const D2D1_COLOR_F bandFlat = draw::ApplyContentAlpha(ui, Theme::PRO49_BIOS_BG);
        if (bandFlat.a > 0.001f) {
            ui.brush->SetColor(bandFlat);
            ui.rt->FillRectangle(
                D2D1::RectF(topBand.left, topBand.bottom - bandR, topBand.right, topBand.bottom),
                ui.brush);
        }
        draw::DrawLine(ui, bc.left + 1.0f, bc.top + 58.0f, bc.right - 1.0f, bc.top + 58.0f, Theme::DIVIDER_SOFT, 1.0f);

        draw::DrawTextEllipsis(
            ui,
            L"BIOS UEFI & Bảo dưỡng Phần cứng",
            secFmt,
            D2D1::RectF(bc.left + kCardPadX, bc.top + 10.0f, m.btnRebootBiosUefi.left - 10.0f, bc.top + 31.0f),
            Theme::PRO49_BIOS_ACCENT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
        draw::DrawTextEllipsis(
            ui,
            L"Danh mục khuyến nghị tinh chỉnh phần cứng & BIOS thực tế (không dùng công tắc giả trong Windows)",
            ui.fontSmall,
            D2D1::RectF(bc.left + kCardPadX, bc.top + 32.0f, m.btnRebootBiosUefi.left - 10.0f, bc.top + 50.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        // High-contrast Obsidian UEFI reboot button
        const bool hovBios = !busy_ && hover_.kind == HitKind::BtnRebootBiosUefi;
        const bool prsBios = !busy_ && pressed_.kind == HitKind::BtnRebootBiosUefi;
        draw::FillRoundRect(
            ui,
            m.btnRebootBiosUefi,
            9.0f,
            busy_ ? Theme::BG_SURFACE_SUBTLE : ((hovBios || prsBios) ? Theme::ACCENT_PRESSED : Theme::PRO49_BIOS_ACCENT));
        draw::DrawTextEllipsis(
            ui,
            L"Vào thẳng BIOS UEFI",
            btnFmt,
            m.btnRebootBiosUefi,
            busy_ ? Theme::TEXT_MUTED : Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const float gx0 = bc.left + 14.0f;
        const float gx1 = bc.right - 14.0f;
        const float gapX = 10.0f;
        const float gapY = 8.0f;
        const float cellW = (std::max)(180.0f, (gx1 - gx0 - gapX) * 0.5f);
        const float cellH = 56.0f;
        const float gridTop = bc.top + 66.0f;

        for (size_t i = 0; i < kBiosGuideItems.size(); ++i) {
            const int r = static_cast<int>(i / 2u);
            const int col = static_cast<int>(i % 2u);
            const float x = gx0 + static_cast<float>(col) * (cellW + gapX);
            const float y = gridTop + static_cast<float>(r) * (cellH + gapY);
            const D2D1_RECT_F cellR = D2D1::RectF(x, y, x + cellW, y + cellH);

            draw::FillRoundRect(ui, cellR, 9.0f, Theme::BG_CARD_TINT);
            draw::DrawRoundRect(ui, cellR, 9.0f, Theme::BORDER_DEFAULT, 1.0f);

            const D2D1_RECT_F catPill = D2D1::RectF(cellR.right - 8.0f - 64.0f, cellR.top + 6.0f, cellR.right - 8.0f, cellR.top + 23.0f);
            DrawStatusPill(ui, catPill, kBiosGuideItems[i].category, Theme::PRO49_TAG_REC_BG, Theme::HEADER_PILL_BORDER, Theme::PRO49_TAG_REC_TEXT);

            draw::DrawTextEllipsis(
                ui,
                kBiosGuideItems[i].title,
                btnFmt,
                D2D1::RectF(cellR.left + 10.0f, cellR.top + 5.0f, catPill.left - 6.0f, cellR.top + 24.0f),
                Theme::TITLE_GENZ,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
            draw::DrawTextClipped(
                ui,
                kBiosGuideItems[i].desc,
                descFmt,
                D2D1::RectF(cellR.left + 10.0f, cellR.top + 24.0f, cellR.right - 10.0f, cellR.bottom - 5.0f),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
                true);
        }
    }

    // -----------------------------------------------------------------------
    // Card 2: Trợ lý Thiết lập Game (Tính từ màn hình thật)
    // -----------------------------------------------------------------------
    {
        const D2D1_RECT_F& gc = m.gameCard;
        RenderElevatedCard(ui, gc, kCardRadius);

        const uint32_t maxHz = (refresh_.maxHz > 0u) ? refresh_.maxHz : (hw_.displayHz > 0u ? hw_.displayHz : 60u);
        const int capFps = (refresh_.recommendedFrameCap > 0)
            ? refresh_.recommendedFrameCap
            : (std::max)(30, static_cast<int>(std::lround(static_cast<double>(maxHz) * 0.95)));
        const std::wstring capPill = L"Frame Cap đề xuất: " + std::to_wstring(capFps) + L" FPS (" + std::to_wstring(maxHz) + L"Hz × 0.95)";
        const float capW = (std::clamp)(draw::MeasureTextWidth(ui, capPill, ui.fontBadge, 280.0f) + 24.0f, 180.0f, 290.0f);
        const D2D1_RECT_F capR = D2D1::RectF(gc.right - 14.0f - capW, gc.top + 13.0f, gc.right - 14.0f, gc.top + 35.0f);

        draw::DrawTextEllipsis(
            ui,
            L"Trợ lý Thiết lập Game",
            secFmt,
            D2D1::RectF(gc.left + kCardPadX, gc.top + 12.0f, capR.left - 10.0f, gc.top + 36.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        DrawStatusPill(
            ui,
            capR,
            capPill,
            Theme::RISK49_SAFE_BG,
            Theme::RISK49_SAFE_BORDER,
            Theme::RISK49_SAFE_ACCENT,
            true,
            Theme::RISK49_SAFE_ACCENT);

        draw::DrawLine(ui, gc.left + 12.0f, gc.top + 46.0f, gc.right - 12.0f, gc.top + 46.0f, Theme::DIVIDER_SOFT, 1.0f);

        const float gx0 = gc.left + 14.0f;
        const float gx1 = gc.right - 14.0f;
        const float gapX = 10.0f;
        const float gapY = 8.0f;
        const float cellW = (std::max)(180.0f, (gx1 - gx0 - gapX) * 0.5f);
        const float cellH = 54.0f;
        const float gridTop = gc.top + 54.0f;

        for (size_t i = 0; i < kGameGuideItems.size(); ++i) {
            const int r = static_cast<int>(i / 2u);
            const int col = static_cast<int>(i % 2u);
            const float x = gx0 + static_cast<float>(col) * (cellW + gapX);
            const float y = gridTop + static_cast<float>(r) * (cellH + gapY);
            const D2D1_RECT_F cellR = D2D1::RectF(x, y, x + cellW, y + cellH);

            draw::FillRoundRect(ui, cellR, 9.0f, Theme::BG_CARD_TINT);
            draw::DrawRoundRect(ui, cellR, 9.0f, Theme::BORDER_DEFAULT, 1.0f);

            draw::DrawTextEllipsis(
                ui,
                kGameGuideItems[i].title,
                btnFmt,
                D2D1::RectF(cellR.left + 10.0f, cellR.top + 5.0f, cellR.right - 10.0f, cellR.top + 23.0f),
                Theme::ACCENT_TEXT,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
            draw::DrawTextClipped(
                ui,
                kGameGuideItems[i].desc,
                descFmt,
                D2D1::RectF(cellR.left + 10.0f, cellR.top + 23.0f, cellR.right - 10.0f, cellR.bottom - 4.0f),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
                true);
        }
    }

    // -----------------------------------------------------------------------
    // Card 3: 10 Công cụ Ngoài Chuyên sâu (Nhận diện thật)
    // -----------------------------------------------------------------------
    {
        const D2D1_RECT_F& tc = m.toolsCard;
        RenderElevatedCard(ui, tc, kCardRadius);

        size_t installedCount = 0u;
        for (const auto& t : externalTools_) {
            if (t.installed) {
                ++installedCount;
            }
        }
        const std::wstring countStr = L"Đã phát hiện: " + std::to_wstring(installedCount) + L"/" + std::to_wstring(externalTools_.size());
        const float cntW = (std::clamp)(draw::MeasureTextWidth(ui, countStr, ui.fontBadge, 160.0f) + 20.0f, 114.0f, 162.0f);
        const D2D1_RECT_F cntPill = D2D1::RectF(tc.right - 14.0f - cntW, tc.top + 12.0f, tc.right - 14.0f, tc.top + 34.0f);

        draw::DrawTextEllipsis(
            ui,
            L"10 Công cụ Ngoài Chuyên sâu",
            secFmt,
            D2D1::RectF(tc.left + kCardPadX, tc.top + 11.0f, cntPill.left - 10.0f, tc.top + 35.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
        DrawStatusPill(ui, cntPill, countStr, Theme::PRO49_TAG_REC_BG, Theme::HEADER_PILL_BORDER, Theme::PRO49_TAG_REC_TEXT);
        draw::DrawLine(ui, tc.left + 12.0f, tc.top + 42.0f, tc.right - 12.0f, tc.top + 42.0f, Theme::DIVIDER_SOFT, 1.0f);

        if (m.toolCards.empty()) {
            draw::DrawTextEllipsis(
                ui,
                L"Đang quét danh sách công cụ ngoài chuyên sâu...",
                ui.fontSmall,
                D2D1::RectF(tc.left + 16.0f, tc.top + 50.0f, tc.right - 16.0f, tc.bottom - 12.0f),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
        } else {
            for (size_t i = 0; i < m.toolCards.size(); ++i) {
                const ToolCardRects& tr = m.toolCards[i];
                const ExternalToolInfo& tool = externalTools_[i];
                const bool hovBtn = (activeModal_ == ActiveModal::None &&
                                     hover_.kind == HitKind::BtnOpenExternalTool &&
                                     hover_.index == static_cast<int>(i));
                const bool prsBtn = (activeModal_ == ActiveModal::None &&
                                     pressed_.kind == HitKind::BtnOpenExternalTool &&
                                     pressed_.index == static_cast<int>(i));

                draw::FillRoundRect(ui, tr.card, 10.0f, tool.installed ? Theme::BG_CARD : Theme::BG_CARD_TINT);
                draw::DrawRoundRect(ui, tr.card, 10.0f,
                                    hovBtn ? Theme::BORDER_ACTIVE : (tool.recommendedForThisPc ? Theme::HEADER_PILL_BORDER : Theme::BORDER_DEFAULT),
                                    1.0f);

                // Top-right pills: Status (Đã cài / Chưa cài) + optional Khuyên dùng
                const float stW = 62.0f;
                const D2D1_RECT_F stPill = D2D1::RectF(tr.card.right - 10.0f - stW, tr.card.top + 8.0f, tr.card.right - 10.0f, tr.card.top + 26.0f);
                DrawStatusPill(
                    ui,
                    stPill,
                    tool.installed ? L"Đã cài" : L"Chưa cài",
                    tool.installed ? Theme::RISK49_SAFE_BG : Theme::BG_SURFACE_SUBTLE,
                    tool.installed ? Theme::RISK49_SAFE_BORDER : Theme::BORDER_DEFAULT,
                    tool.installed ? Theme::RISK49_SAFE_ACCENT : Theme::TEXT_SECONDARY);

                float titleRight = stPill.left - 6.0f;
                if (tool.recommendedForThisPc) {
                    const float recW = 74.0f;
                    const D2D1_RECT_F recPill = D2D1::RectF(stPill.left - 5.0f - recW, tr.card.top + 8.0f, stPill.left - 5.0f, tr.card.top + 26.0f);
                    DrawStatusPill(ui, recPill, L"Khuyên dùng", Theme::PRO49_TAG_REC_BG, Theme::HEADER_PILL_BORDER, Theme::PRO49_TAG_REC_TEXT);
                    titleRight = recPill.left - 6.0f;
                }

                draw::DrawTextEllipsis(
                    ui,
                    tool.name,
                    cardTitleFmt,
                    D2D1::RectF(tr.card.left + 10.0f, tr.card.top + 7.0f, titleRight, tr.card.top + 27.0f),
                    Theme::TITLE_GENZ,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                    false);

                draw::DrawTextEllipsis(
                    ui,
                    tool.purpose,
                    descFmt,
                    D2D1::RectF(tr.card.left + 10.0f, tr.card.top + 29.0f, tr.card.right - 10.0f, tr.btnAction.top - 3.0f),
                    Theme::TEXT_SECONDARY,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                    false);

                if (tool.installed) {
                    DrawTactileIceButton(ui, tr.btnAction, 7.0f, hovBtn, prsBtn, false, brIceBtn_, brIceBtnHover_, L"Mở ứng dụng", btnFmt);
                } else {
                    DrawSecondaryButton(ui, tr.btnAction, 7.0f, hovBtn, prsBtn, true, L"Tải chính chủ", btnFmt);
                }
            }
        }
    }
}

void ProToolsSubView::RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const {
    if (m.maxScroll <= 0.5f) {
        return;
    }
    const bool hov = (activeModal_ == ActiveModal::None && hover_.kind == HitKind::ScrollbarThumb);
    const bool expanded = draggingScrollbar_ || hov;
    const float w = expanded ? kScrollbarHoverW : kScrollbarW;
    const D2D1_RECT_F drawR = D2D1::RectF(
        m.scrollThumb.right - w,
        m.scrollThumb.top,
        m.scrollThumb.right,
        m.scrollThumb.bottom);
    const D2D1_COLOR_F col = draggingScrollbar_
        ? Theme::SCROLL_THUMB_DRAG
        : (hov ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
    draw::FillRoundRect(ui, drawR, w * 0.5f, col);
}

void ProToolsSubView::RenderActiveModal(const UiResources& ui,
                                        const D2D1_RECT_F& contentBounds,
                                        const LayoutMetrics& m) const {
    const D2D1_COLOR_F scrimCol = draw::ApplyContentAlpha(ui, Theme::MODAL_SCRIM_LIGHT);
    if (scrimCol.a > 0.001f) {
        ui.brush->SetColor(scrimCol);
        ui.rt->FillRectangle(contentBounds, ui.brush);
    }

    const D2D1_RECT_F& mr = m.modalRect;
    RenderElevatedCard(ui, mr, 16.0f);

    const float ix = mr.left + 22.0f;
    const float ir = mr.right - 22.0f;
    const float hdrCy = mr.top + 30.0f;
    IDWriteTextFormat* hdrFmt = fontModalTitle16Bold_ ? fontModalTitle16Bold_ : ui.fontHeading;
    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;

    if (activeModal_ == ActiveModal::ConfirmBiosReboot) {
        icons::DrawWarnTriangleMini(
            ui,
            D2D1::RectF(ix, hdrCy - 8.0f, ix + 16.0f, hdrCy + 8.0f),
            Theme::RISK49_WARN_ACCENT);
        draw::DrawTextEllipsis(
            ui,
            L"Xác nhận vào thẳng BIOS UEFI?",
            hdrFmt,
            D2D1::RectF(ix + 24.0f, mr.top + 16.0f, ir, mr.top + 44.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const float divY = mr.top + 54.0f;
        draw::DrawLine(ui, mr.left + 1.0f, divY, mr.right - 1.0f, divY, Theme::DIVIDER_SOFT, 1.0f);

        draw::DrawTextClipped(
            ui,
            L"Máy tính sẽ tự động khởi động lại vào màn hình thiết lập BIOS / UEFI sau 5 giây. Vui lòng lưu tất cả tệp đang làm việc và đóng ứng dụng quan trọng trước khi tiếp tục.",
            ui.fontBody,
            D2D1::RectF(ix, divY + 14.0f, ir, m.modalCancelRect.top - 12.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
            true);

        DrawSecondaryButton(
            ui,
            m.modalCancelRect,
            10.0f,
            hover_.kind == HitKind::ModalCancel,
            pressed_.kind == HitKind::ModalCancel,
            true,
            L"Hủy",
            btnFmt);

        const bool hovConf = hover_.kind == HitKind::ModalConfirm;
        const bool prsConf = pressed_.kind == HitKind::ModalConfirm;
        draw::FillRoundRect(ui, m.modalConfirmRect, 10.0f, (hovConf || prsConf) ? Theme::ACCENT_PRESSED : Theme::PRO49_BIOS_ACCENT);
        draw::DrawTextEllipsis(
            ui,
            L"Vào BIOS sau 5 giây",
            btnFmt,
            m.modalConfirmRect,
            Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
    } else if (activeModal_ == ActiveModal::ConfirmDeleteDriver) {
        icons::DrawShieldAlertMini(
            ui,
            D2D1::RectF(ix, hdrCy - 8.0f, ix + 16.0f, hdrCy + 8.0f),
            Theme::RISK49_HIGH_ACCENT);
        draw::DrawTextEllipsis(
            ui,
            L"Xác nhận sao lưu & xóa gói Driver thừa?",
            hdrFmt,
            D2D1::RectF(ix + 24.0f, mr.top + 16.0f, ir, mr.top + 44.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const float divY = mr.top + 54.0f;
        draw::DrawLine(ui, mr.left + 1.0f, divY, mr.right - 1.0f, divY, Theme::DIVIDER_SOFT, 1.0f);

        const D2D1_RECT_F sumBox = D2D1::RectF(ix, divY + 12.0f, ir, divY + 70.0f);
        draw::FillRoundRect(ui, sumBox, 10.0f, Theme::BG_CARD_TINT);
        draw::DrawRoundRect(ui, sumBox, 10.0f, Theme::RISK49_HIGH_BORDER, 1.0f);

        const std::wstring topLine = pendingDeleteDriver_.publishedName +
            (pendingDeleteDriver_.originalName.empty() ? L"" : (L"  •  " + pendingDeleteDriver_.originalName));
        draw::DrawTextEllipsis(
            ui,
            topLine,
            fontCardTitle13Semi_ ? fontCardTitle13Semi_ : ui.fontBody,
            D2D1::RectF(sumBox.left + 12.0f, sumBox.top + 8.0f, sumBox.right - 12.0f, sumBox.top + 30.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const std::wstring botLine = L"Nhà cung cấp: " +
            (pendingDeleteDriver_.provider.empty() ? L"Không rõ" : pendingDeleteDriver_.provider) +
            L"  •  Nhóm: " +
            (pendingDeleteDriver_.className.empty() ? L"Khác" : pendingDeleteDriver_.className);
        draw::DrawTextEllipsis(
            ui,
            botLine,
            ui.fontSmall,
            D2D1::RectF(sumBox.left + 12.0f, sumBox.top + 32.0f, sumBox.right - 12.0f, sumBox.bottom - 8.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        draw::DrawTextClipped(
            ui,
            L"Sora Utility sẽ tự động xuất bản sao lưu đầy đủ trước khi gỡ gói trình điều khiển thừa này khỏi kho Driver Store.",
            ui.fontBody,
            D2D1::RectF(ix, sumBox.bottom + 12.0f, ir, m.modalCancelRect.top - 10.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
            true);

        DrawSecondaryButton(
            ui,
            m.modalCancelRect,
            10.0f,
            hover_.kind == HitKind::ModalCancel,
            pressed_.kind == HitKind::ModalCancel,
            true,
            L"Hủy",
            btnFmt);

        DrawDangerSoftButton(
            ui,
            m.modalConfirmRect,
            10.0f,
            hover_.kind == HitKind::ModalConfirm,
            pressed_.kind == HitKind::ModalConfirm,
            true,
            L"Sao lưu & Xóa",
            btnFmt);
    }
}

void ProToolsSubView::ConfirmActiveModalAction() {
    if (activeModal_ == ActiveModal::ConfirmBiosReboot) {
        activeModal_ = ActiveModal::None;
        if (callbacks_.onRebootToBiosUefi) {
            callbacks_.onRebootToBiosUefi();
        }
    } else if (activeModal_ == ActiveModal::ConfirmDeleteDriver) {
        const std::wstring pubName = pendingDeleteDriver_.publishedName;
        activeModal_ = ActiveModal::None;
        if (!pubName.empty() && callbacks_.onDeleteOrphanDriver) {
            callbacks_.onDeleteOrphanDriver(pubName);
        }
    }
}

bool ProToolsSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    if (draggingScrollbar_) {
        if (m.maxScroll > 0.5f) {
            const float trackH = m.scrollTrack.bottom - m.scrollTrack.top;
            const float thumbH = m.scrollThumb.bottom - m.scrollThumb.top;
            const float travel = (std::max)(1.0f, trackH - thumbH);
            const float newTop = (std::clamp)(y - scrollbarDragOffsetY_, m.scrollTrack.top, m.scrollTrack.top + travel);
            scroll_.SetDragTarget(((newTop - m.scrollTrack.top) / travel) * m.maxScroll);
            return true;
        }
        draggingScrollbar_ = false;
        return true;
    }

    const HitResult nextHover = HitTest(x, y, m);
    if (nextHover != hover_) {
        hover_ = nextHover;
        return true;
    }
    return false;
}

bool ProToolsSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    const HitResult hit = HitTest(x, y, m);
    hover_ = hit;
    pressed_ = hit;

    if (activeModal_ != ActiveModal::None) {
        if (hit.kind == HitKind::ModalBackdrop) {
            activeModal_ = ActiveModal::None;
            pressed_ = {};
            hover_ = HitTest(x, y, m);
            return true;
        }
        return hit.kind != HitKind::None;
    }

    if (hit.kind == HitKind::ScrollbarThumb && m.maxScroll > 0.5f) {
        draggingScrollbar_ = true;
        scrollbarDragOffsetY_ = y - m.scrollThumb.top;
        return true;
    }
    if (hit.kind == HitKind::ScrollbarTrack && m.maxScroll > 0.5f) {
        const float trackH = m.scrollTrack.bottom - m.scrollTrack.top;
        const float thumbH = m.scrollThumb.bottom - m.scrollThumb.top;
        const float travel = (std::max)(1.0f, trackH - thumbH);
        const float newTop = (std::clamp)(y - thumbH * 0.5f, m.scrollTrack.top, m.scrollTrack.top + travel);
        scroll_.SetDragTarget(((newTop - m.scrollTrack.top) / travel) * m.maxScroll);
        draggingScrollbar_ = true;
        scrollbarDragOffsetY_ = thumbH * 0.5f;
        return true;
    }

    return hit.kind != HitKind::None;
}

bool ProToolsSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    if (draggingScrollbar_) {
        draggingScrollbar_ = false;
        pressed_ = {};
        hover_ = HitTest(x, y, m);
        return true;
    }

    const HitResult releaseHit = HitTest(x, y, m);
    const HitResult downHit = pressed_;
    pressed_ = {};
    hover_ = releaseHit;

    if (downHit.kind == HitKind::None || downHit != releaseHit) {
        return downHit.kind != HitKind::None;
    }

    switch (releaseHit.kind) {
        case HitKind::ModalCancel:
            activeModal_ = ActiveModal::None;
            hover_ = HitTest(x, y, m);
            return true;

        case HitKind::ModalConfirm:
            ConfirmActiveModalAction();
            hover_ = HitTest(x, y, ComputeLayout(contentBounds));
            return true;

        case HitKind::SubTab:
            SetActiveSubTab(releaseHit.index);
            hover_ = HitTest(x, y, ComputeLayout(contentBounds));
            return true;

        case HitKind::BtnToggleTimer05Ms:
            if (!busy_ && callbacks_.onToggleTimer05Ms) {
                callbacks_.onToggleTimer05Ms(!timer05MsActive_);
            }
            return true;

        case HitKind::BtnToggleAutoStandby:
            if (!busy_ && callbacks_.onToggleAutoStandby) {
                callbacks_.onToggleAutoStandby(!autoStandbyActive_, kDefaultStandbyFreeThresholdMb, kDefaultStandbyListThresholdMb);
            }
            return true;

        case HitKind::BtnPurgeStandbyNow:
            if (!busy_ && callbacks_.onPurgeStandbyNow) {
                callbacks_.onPurgeStandbyNow();
            }
            return true;

        case HitKind::BtnRunSsdReTrim:
            if (!busy_ && !(hw_.storageTypeKnown && !hw_.isSystemSsd) && callbacks_.onRunSsdReTrim) {
                callbacks_.onRunSsdReTrim();
            }
            return true;

        case HitKind::BtnApplyMaxRefresh:
            if (!busy_ && callbacks_.onApplyMaxRefreshRate) {
                callbacks_.onApplyMaxRefreshRate();
            }
            return true;

        case HitKind::BtnRefreshApps:
            if (!busy_ && callbacks_.onRefreshApps) {
                callbacks_.onRefreshApps();
            }
            return true;

        case HitKind::AppExcludeCore0: {
            if (!busy_ && releaseHit.index >= 0 &&
                static_cast<size_t>(releaseHit.index) < runningApps_.size() &&
                callbacks_.onPinAppAffinity) {
                const auto& app = runningApps_[static_cast<size_t>(releaseHit.index)];
                callbacks_.onPinAppAffinity(app.pid, ComputeExcludeCore0Mask(), app.exeName);
            }
            return true;
        }

        case HitKind::AppResetAllCores: {
            if (!busy_ && releaseHit.index >= 0 &&
                static_cast<size_t>(releaseHit.index) < runningApps_.size() &&
                callbacks_.onPinAppAffinity) {
                const auto& app = runningApps_[static_cast<size_t>(releaseHit.index)];
                callbacks_.onPinAppAffinity(app.pid, ComputeAllCoresMask(), app.exeName);
            }
            return true;
        }

        case HitKind::AppToggleGpuHigh: {
            if (!busy_ && releaseHit.index >= 0 &&
                static_cast<size_t>(releaseHit.index) < runningApps_.size() &&
                callbacks_.onToggleAppGpuHighPerf) {
                const auto& app = runningApps_[static_cast<size_t>(releaseHit.index)];
                if (!app.fullPath.empty()) {
                    callbacks_.onToggleAppGpuHighPerf(app.fullPath, !app.hasHighPerfGpuPref, app.exeName);
                }
            }
            return true;
        }

        case HitKind::BtnScanOrphanDrivers:
            if (!busy_ && callbacks_.onScanOrphanDrivers) {
                callbacks_.onScanOrphanDrivers();
            }
            return true;

        case HitKind::BtnDeleteOrphanDriver: {
            if (!busy_ && releaseHit.index >= 0 &&
                static_cast<size_t>(releaseHit.index) < orphanDrivers_.size()) {
                pendingDeleteDriver_ = orphanDrivers_[static_cast<size_t>(releaseHit.index)];
                activeModal_ = ActiveModal::ConfirmDeleteDriver;
                hover_ = HitTest(x, y, ComputeLayout(contentBounds));
            }
            return true;
        }

        case HitKind::BtnRebootBiosUefi:
            if (!busy_) {
                activeModal_ = ActiveModal::ConfirmBiosReboot;
                hover_ = HitTest(x, y, ComputeLayout(contentBounds));
            }
            return true;

        case HitKind::BtnOpenExternalTool: {
            if (releaseHit.index >= 0 &&
                static_cast<size_t>(releaseHit.index) < externalTools_.size() &&
                callbacks_.onOpenExternalTool) {
                callbacks_.onOpenExternalTool(externalTools_[static_cast<size_t>(releaseHit.index)]);
            }
            return true;
        }

        default:
            return false;
    }
}

bool ProToolsSubView::OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds) {
    if (activeModal_ != ActiveModal::None) {
        return false;
    }
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;

    const LayoutMetrics m = ComputeLayout(contentBounds);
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

bool ProToolsSubView::OnKeyDown(WPARAM vk) {
    if (activeModal_ != ActiveModal::None) {
        if (vk == VK_ESCAPE) {
            activeModal_ = ActiveModal::None;
            return true;
        }
        if (vk == VK_RETURN) {
            ConfirmActiveModalAction();
            return true;
        }
        return false;
    }
    return false;
}

void ProToolsSubView::OnDeactivate() {
    draggingScrollbar_ = false;
    activeModal_ = ActiveModal::None;
    tabUnderlineAnimating_ = false;
    scroll_.JumpTo(scroll_.CurrentY());
    lastMouseX_ = -1.0f;
    lastMouseY_ = -1.0f;
    hover_ = {};
    pressed_ = {};
}

void ProToolsSubView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

bool ProToolsSubView::WantsHandCursor() const noexcept {
    if (draggingScrollbar_) {
        return true;
    }
    switch (hover_.kind) {
        case HitKind::SubTab:
        case HitKind::BtnToggleTimer05Ms:
        case HitKind::BtnToggleAutoStandby:
        case HitKind::BtnPurgeStandbyNow:
        case HitKind::BtnRunSsdReTrim:
        case HitKind::BtnApplyMaxRefresh:
        case HitKind::BtnRefreshApps:
        case HitKind::AppExcludeCore0:
        case HitKind::AppResetAllCores:
        case HitKind::AppToggleGpuHigh:
        case HitKind::BtnScanOrphanDrivers:
        case HitKind::BtnDeleteOrphanDriver:
        case HitKind::BtnRebootBiosUefi:
        case HitKind::BtnOpenExternalTool:
        case HitKind::ScrollbarThumb:
        case HitKind::ScrollbarTrack:
        case HitKind::ModalCancel:
        case HitKind::ModalConfirm:
            return true;
        default:
            return false;
    }
}

UiCursor ProToolsSubView::GetDesiredCursor() const noexcept {
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

bool ProToolsSubView::UpdateAnimation(float dtSeconds) {
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    bool anyActive = false;

    const bool scrollMoved = scroll_.Update(dt);
    if (scrollMoved) {
        anyActive = true;
        if (hasLastBounds_ && !draggingScrollbar_ && activeModal_ == ActiveModal::None &&
            draw::PointInRect(lastMouseX_, lastMouseY_, lastBounds_)) {
            const LayoutMetrics m = ComputeLayout(lastBounds_);
            hover_ = HitTest(lastMouseX_, lastMouseY_, m);
        }
    }
    if (scroll_.IsAnimating()) {
        anyActive = true;
    }

    if (tabUnderlineAnimating_ && hasLastBounds_) {
        const LayoutMetrics m = ComputeLayout(lastBounds_);
        const D2D1_RECT_F& target = m.subTabRects[static_cast<size_t>(activeSubTab_)];
        const float targetL = target.left + 12.0f;
        const float targetW = (std::max)(24.0f, (target.right - target.left) - 24.0f);
        const float k = 1.0f - std::exp(-18.0f * dt);
        tabUnderlineLeft_ += (targetL - tabUnderlineLeft_) * k;
        tabUnderlineWidth_ += (targetW - tabUnderlineWidth_) * k;
        if (std::fabs(targetL - tabUnderlineLeft_) < 0.35f &&
            std::fabs(targetW - tabUnderlineWidth_) < 0.35f) {
            tabUnderlineLeft_ = targetL;
            tabUnderlineWidth_ = targetW;
            tabUnderlineAnimating_ = false;
        }
        anyActive = true;
    }

    return anyActive;
}

bool ProToolsSubView::NeedsAnimation() const noexcept {
    return scroll_.IsAnimating() || tabUnderlineAnimating_;
}

} // namespace volt
