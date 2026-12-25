#include "views/RepairView.h"

#include "core/AppBrand.h"
#include "ui/IconRenderer.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <utility>

namespace volt {
namespace {

constexpr float kMarginX = 22.0f;
constexpr float kHeaderH = 52.0f;

// Shared 2-Mode Switcher in header
constexpr float kModeWrapH = 36.0f;
constexpr float kModeWrapRadius = 11.0f;
constexpr float kModeWrapPad = 3.0f;
constexpr float kModePillGap = 4.0f;
constexpr float kModePillRadius = 8.0f;
constexpr std::array<float, 2> kModePillWidths = {134.0f, 148.0f};
constexpr std::array<std::wstring_view, 2> kModeLabels = {
    L"Tạo khôi phục",
    L"Sửa lỗi hệ thống"
};

// Mode 0 (Hybrid VOLT + VSS Restore) Metrics
constexpr float kRebootBannerTopGap = 10.0f;
constexpr float kRebootBannerH = 44.0f;
constexpr float kRebootBannerRadius = 10.0f;
constexpr float kRebootCancelBtnW = 190.0f;
constexpr float kRebootCancelBtnH = 30.0f;

constexpr float kToolbarTopGap = 12.0f;
constexpr float kToolbarH = 36.0f;
constexpr float kTableSearchW = 240.0f;
constexpr float kRefreshBtnW = 36.0f;
constexpr float kQuickNetBtnW = 198.0f;
constexpr float kDeleteBtnW = 136.0f;
constexpr float kCreateBtnW = 150.0f;
constexpr float kToolbarGap = 10.0f;

constexpr float kTableTopGap = 12.0f;
constexpr float kTableHeaderH = 40.0f;
constexpr float kTableRowH = 54.0f;
constexpr float kTableBusyBannerH = 54.0f;
constexpr float kTableBottomPad = 12.0f;
constexpr float kCheckboxSize = 16.0f;
constexpr float kCheckboxRadius = 4.5f;

constexpr float kColCheckW = 48.0f;
constexpr float kColDateW = 166.0f;
constexpr float kColKindW = 148.0f;
constexpr float kColActionW = 132.0f;

constexpr float kKindPillW = 106.0f;
constexpr float kKindPillH = 24.0f;
constexpr float kKindPillRadius = 8.0f;
constexpr float kRowRestoreBtnW = 96.0f;
constexpr float kRowRestoreBtnH = 30.0f;
constexpr float kRowRestoreBtnRadius = 8.0f;

// Modals Metrics
constexpr float kModalRadius = 18.0f;
constexpr float kModalPad = 24.0f;
constexpr float kRestoreModalW = 560.0f;
constexpr float kCreateModalW = 460.0f;
constexpr float kRadioCardH = 74.0f;
constexpr float kRadioCardRadius = 12.0f;
constexpr float kRadioCardGap = 10.0f;
constexpr float kModalBtnH = 38.0f;
constexpr float kModalBtnRadius = 10.0f;
constexpr float kModalCloseBtnSz = 28.0f;
constexpr float kCreateInputH = 40.0f;
constexpr size_t kMaxBackupNameLen = 64u;

// Mode 1 (SystemRepairer) Metrics — 100% preserved
constexpr float kSearchH = 32.0f;
constexpr float kSearchRadius = 10.0f;
constexpr size_t kMaxSearchLen = 64u;

constexpr float kFilterTopGap = 12.0f;
constexpr float kFilterPillH = 32.0f;
constexpr float kFilterPillRadius = 9.0f;
constexpr float kFilterPillGap = 8.0f;

constexpr float kGridTopGap = 12.0f;
constexpr float kViewportBottomMargin = 108.0f; // >= 108px clearance above 8-tab Floating Bottom Dock
constexpr float kBottomScrollPad = 48.0f;       // Clean extra scroll room above bottom fade mask
constexpr float kBottomFadeHeight = 22.0f;

constexpr float kScrollbarLaneW = 12.0f;
constexpr float kScrollbarWidth = 5.0f;
constexpr float kScrollbarWidthHover = 7.0f;

constexpr float kSectionHeaderH = 26.0f;
constexpr float kSectionHeaderBottomGap = 6.0f;
constexpr float kSectionGroupGap = 16.0f;

constexpr float kColGap = 14.0f;
constexpr float kRowGap = 12.0f;
constexpr float kCardH = 74.0f;
constexpr float kCardRadius = 14.0f;
constexpr float kIconBoxSize = 38.0f;
constexpr float kIconBoxRadius = 11.0f;
constexpr float kFixBtnW = 96.0f;
constexpr float kFixBtnH = 32.0f;
constexpr float kFixBtnRadius = 9.0f;

constexpr float kPi = 3.14159265358979323846f;

struct FilterTabInfo {
    RepairCategory category;
    std::wstring_view label;
    float pillWidth;
};

constexpr std::array<FilterTabInfo, 5> kFilterTabs = {{
    {RepairCategory::All,            L"Tất cả",                  68.0f},
    {RepairCategory::Network,        L"Mạng & Kết nối",         122.0f},
    {RepairCategory::SystemUi,       L"Hệ thống & Giao diện",   154.0f},
    {RepairCategory::ServicesUpdate, L"Dịch vụ & Cập nhật",     144.0f},
    {RepairCategory::DevicesUtils,   L"Thiết bị & Tiện ích",    142.0f},
}};

constexpr std::array<RepairCategory, 4> kOrderedGroups = {
    RepairCategory::Network,
    RepairCategory::SystemUi,
    RepairCategory::ServicesUpdate,
    RepairCategory::DevicesUtils,
};

struct RadioCardMeta {
    HybridRestoreMode mode;
    std::wstring_view title;
    std::wstring_view desc;
    std::wstring_view badgeLabel;
    bool hasBadge;
    bool isFullBadge;
};

constexpr std::array<RadioCardMeta, 3> kRestoreRadioCards = {{
    {
        HybridRestoreMode::QuickVolt,
        L"Khôi phục nhanh Sora",
        L"Phục hồi Registry, Dịch vụ, tệp Hosts và sơ đồ nguồn ngay lập tức.",
        L"Nhanh",
        true,
        false
    },
    {
        HybridRestoreMode::FullRestoreAndReboot,
        L"Khôi phục & Khởi động lại",
        L"Phục hồi 100% cấu hình hệ thống rồi hiện thông báo Windows tự khởi động lại sau 10 giây.",
        L"Đầy đủ",
        true,
        true
    },
    {
        HybridRestoreMode::WindowsNativeRstrui,
        L"Trình khôi phục Windows",
        L"Mở công cụ System Restore mặc định của Windows.",
        L"",
        false,
        false
    }
}};

std::wstring_view CategoryLabel(RepairCategory cat) noexcept {
    switch (cat) {
    case RepairCategory::Network:        return L"Mạng & Kết nối";
    case RepairCategory::SystemUi:       return L"Hệ thống & Giao diện";
    case RepairCategory::ServicesUpdate: return L"Dịch vụ & Cập nhật";
    case RepairCategory::DevicesUtils:   return L"Thiết bị & Tiện ích";
    case RepairCategory::All:
    default:                             return L"Tất cả";
    }
}

std::wstring_view ProtectionLabel(HybridProtectionKind kind) noexcept {
    switch (kind) {
    case HybridProtectionKind::VoltPlusVss: return L"Sora + VSS";
    case HybridProtectionKind::VoltAppOnly: return L"Sora App";
    case HybridProtectionKind::WindowsVss:  return L"Windows VSS";
    default:                                return L"Sora App";
    }
}

D2D1_COLOR_F ProtectionPillBg(HybridProtectionKind kind) noexcept {
    switch (kind) {
    case HybridProtectionKind::VoltPlusVss: return Theme::VSS45_PILL_VOLT_VSS_BG;
    case HybridProtectionKind::VoltAppOnly: return Theme::VSS45_PILL_VOLT_APP_BG;
    case HybridProtectionKind::WindowsVss:  return Theme::VSS45_PILL_WIN_VSS_BG;
    default:                                return Theme::VSS45_PILL_VOLT_APP_BG;
    }
}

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

class ScopedClipboard {
public:
    explicit ScopedClipboard(HWND owner = nullptr) noexcept
        : open_(::OpenClipboard(owner) != FALSE) {}
    ~ScopedClipboard() noexcept {
        if (open_) {
            ::CloseClipboard();
        }
    }
    ScopedClipboard(const ScopedClipboard&) = delete;
    ScopedClipboard& operator=(const ScopedClipboard&) = delete;
    explicit operator bool() const noexcept { return open_; }

private:
    bool open_ = false;
};

class ScopedGlobalLock {
public:
    explicit ScopedGlobalLock(HGLOBAL hMem) noexcept
        : handle_(hMem), ptr_(hMem ? ::GlobalLock(hMem) : nullptr) {}
    ~ScopedGlobalLock() noexcept {
        if (handle_ && ptr_) {
            ::GlobalUnlock(handle_);
        }
    }
    ScopedGlobalLock(const ScopedGlobalLock&) = delete;
    ScopedGlobalLock& operator=(const ScopedGlobalLock&) = delete;
    const void* Get() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    HGLOBAL handle_ = nullptr;
    void* ptr_ = nullptr;
};

std::wstring ToLowerVi(std::wstring s) {
    if (!s.empty()) {
        ::CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
    }
    return s;
}

std::wstring TrimSpaces(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && std::iswspace(static_cast<wint_t>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::iswspace(static_cast<wint_t>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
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
        D2D1::Point2F(0.0f, 1.0f)
    );
    if (FAILED(rt->CreateLinearGradientBrush(props, stopCol.ptr, &br))) {
        return nullptr;
    }
    return br;
}

void FillRoundRectVertCached(const UiResources& ui,
                             ID2D1LinearGradientBrush* br,
                             const D2D1_RECT_F& rect,
                             float radius,
                             const D2D1_COLOR_F& fallbackCol) noexcept {
    if (!ui.rt || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }
    if (br) {
        br->SetStartPoint(D2D1::Point2F(rect.left, rect.top));
        br->SetEndPoint(D2D1::Point2F(rect.left, rect.bottom));
        br->SetOpacity(op);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), br);
    } else {
        draw::FillRoundRect(ui, rect, radius, fallbackCol);
    }
}

void DrawCardElevationShadow(const UiResources& ui,
                             const D2D1_RECT_F& rect,
                             float radius) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const D2D1_COLOR_F s2 = draw::ApplyContentAlpha(ui, Theme::TURBO_ELEV_SHADOW_2);
    if (s2.a > 0.0005f) {
        ui.brush->SetColor(s2);
        const D2D1_RECT_F r2 = D2D1::RectF(rect.left, rect.top + 2.0f, rect.right, rect.bottom + 2.0f);
        ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(r2, radius, radius), ui.brush, 2.0f);
    }
    const D2D1_COLOR_F s1 = draw::ApplyContentAlpha(ui, Theme::TURBO_ELEV_SHADOW_1);
    if (s1.a > 0.0005f) {
        ui.brush->SetColor(s1);
        const D2D1_RECT_F r1 = D2D1::RectF(rect.left, rect.top + 1.0f, rect.right, rect.bottom + 1.0f);
        ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(r1, radius, radius), ui.brush, 1.5f);
    }
}

void DrawCloseGlyph(const UiResources& ui,
                    float cx,
                    float cy,
                    const D2D1_COLOR_F& color,
                    float half = 3.2f,
                    float strokeW = 1.4f) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);
    ui.rt->DrawLine(D2D1::Point2F(cx - half, cy - half), D2D1::Point2F(cx + half, cy + half), ui.brush, strokeW);
    ui.rt->DrawLine(D2D1::Point2F(cx + half, cy - half), D2D1::Point2F(cx - half, cy + half), ui.brush, strokeW);
}

void DrawCheckmarkGlyph(const UiResources& ui,
                        float cx,
                        float cy,
                        float halfSpan,
                        const D2D1_COLOR_F& color,
                        ID2D1StrokeStyle* strokeStyle,
                        float strokeW = 1.85f) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);
    const D2D1_POINT_2F p0 = D2D1::Point2F(cx - halfSpan * 0.80f, cy + halfSpan * 0.06f);
    const D2D1_POINT_2F p1 = D2D1::Point2F(cx - halfSpan * 0.20f, cy + halfSpan * 0.65f);
    const D2D1_POINT_2F p2 = D2D1::Point2F(cx + halfSpan * 0.82f, cy - halfSpan * 0.56f);
    ui.rt->DrawLine(p0, p1, ui.brush, strokeW, strokeStyle);
    ui.rt->DrawLine(p1, p2, ui.brush, strokeW, strokeStyle);
}

void DrawCheckboxControl(const UiResources& ui,
                         const D2D1_RECT_F& rect,
                         int state, // 0 = unchecked, 1 = checked, 2 = indeterminate
                         bool hovered,
                         bool enabled,
                         ID2D1StrokeStyle* strokeStyle) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;

    if (!enabled) {
        draw::FillRoundRect(ui, rect, kCheckboxRadius, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, rect, kCheckboxRadius, Theme::BORDER_DEFAULT, 1.0f);
        return;
    }

    if (state == 1 || state == 2) {
        draw::FillRoundRect(ui, rect, kCheckboxRadius, Theme::CHECKBOX_CHECKED_BG);
        if (state == 1) {
            DrawCheckmarkGlyph(ui, cx, cy, 4.4f, Theme::VSS45_PILL_TEXT, strokeStyle, 1.8f);
        } else {
            const D2D1_COLOR_F dashCol = draw::ApplyContentAlpha(ui, Theme::VSS45_PILL_TEXT);
            if (dashCol.a > 0.001f) {
                ui.brush->SetColor(dashCol);
                ui.rt->DrawLine(
                    D2D1::Point2F(cx - 4.0f, cy),
                    D2D1::Point2F(cx + 4.0f, cy),
                    ui.brush,
                    1.9f,
                    strokeStyle
                );
            }
        }
    } else {
        draw::FillRoundRect(
            ui, rect, kCheckboxRadius,
            hovered ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD);
        draw::DrawRoundRect(
            ui, rect, kCheckboxRadius,
            hovered ? Theme::VSS45_RADIO_SEL_BORDER : Theme::CHECKBOX_BORDER,
            1.25f);
    }
}

// Normalized 24x24 (0..24) 4-square Layout icon for SystemUi
ID2D1PathGeometry* BuildLayout4SqGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) {
        geo->Release();
        return nullptr;
    }

    auto addRoundedSquare = [&](float x, float y, float w, float h, float r) {
        sink.ptr->BeginFigure(D2D1::Point2F(x + r, y), D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddLine(D2D1::Point2F(x + w - r, y));
        sink.ptr->AddArc(D2D1::ArcSegment(
            D2D1::Point2F(x + w, y + r), D2D1::SizeF(r, r), 0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        sink.ptr->AddLine(D2D1::Point2F(x + w, y + h - r));
        sink.ptr->AddArc(D2D1::ArcSegment(
            D2D1::Point2F(x + w - r, y + h), D2D1::SizeF(r, r), 0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        sink.ptr->AddLine(D2D1::Point2F(x + r, y + h));
        sink.ptr->AddArc(D2D1::ArcSegment(
            D2D1::Point2F(x, y + h - r), D2D1::SizeF(r, r), 0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        sink.ptr->AddLine(D2D1::Point2F(x, y + r));
        sink.ptr->AddArc(D2D1::ArcSegment(
            D2D1::Point2F(x + r, y), D2D1::SizeF(r, r), 0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);
    };

    addRoundedSquare(3.5f, 3.5f, 7.0f, 7.0f, 1.5f);
    addRoundedSquare(13.5f, 3.5f, 7.0f, 7.0f, 1.5f);
    addRoundedSquare(3.5f, 13.5f, 7.0f, 7.0f, 1.5f);
    addRoundedSquare(13.5f, 13.5f, 7.0f, 7.0f, 1.5f);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Normalized 24x24 (0..24) circular dual-arrow Refresh icon for ServicesUpdate & Refresh Button
ID2D1PathGeometry* BuildRefreshArrowsGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) {
        geo->Release();
        return nullptr;
    }

    constexpr float cx = 12.0f;
    constexpr float cy = 12.0f;
    constexpr float r = 7.6f;

    auto pt = [&](float deg) -> D2D1_POINT_2F {
        const float rad = deg * (kPi / 180.0f);
        return D2D1::Point2F(cx + r * std::cos(rad), cy + r * std::sin(rad));
    };

    const D2D1_POINT_2F p1Start = pt(205.0f);
    const D2D1_POINT_2F p1End = pt(335.0f);
    sink.ptr->BeginFigure(p1Start, D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddArc(D2D1::ArcSegment(
        p1End, D2D1::SizeF(r, r), 0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    sink.ptr->BeginFigure(D2D1::Point2F(p1End.x - 3.3f, p1End.y - 1.3f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(p1End);
    sink.ptr->AddLine(D2D1::Point2F(p1End.x + 0.5f, p1End.y - 3.8f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    const D2D1_POINT_2F p2Start = pt(25.0f);
    const D2D1_POINT_2F p2End = pt(155.0f);
    sink.ptr->BeginFigure(p2Start, D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddArc(D2D1::ArcSegment(
        p2End, D2D1::SizeF(r, r), 0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    sink.ptr->BeginFigure(D2D1::Point2F(p2End.x + 3.3f, p2End.y + 1.3f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(p2End);
    sink.ptr->AddLine(D2D1::Point2F(p2End.x - 0.5f, p2End.y + 3.8f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Normalized 24x24 (0..24) clean Gear icon (8 teeth + inner hub) for DevicesUtils
ID2D1PathGeometry* BuildGearGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) {
        geo->Release();
        return nullptr;
    }

    constexpr float cx = 12.0f;
    constexpr float cy = 12.0f;
    constexpr int kTeeth = 8;
    constexpr float rOuter = 8.9f;
    constexpr float rInner = 6.5f;

    auto pt = [&](float radius, float angleRad) -> D2D1_POINT_2F {
        return D2D1::Point2F(cx + radius * std::cos(angleRad), cy + radius * std::sin(angleRad));
    };

    const float step = (2.0f * kPi) / static_cast<float>(kTeeth);
    for (int i = 0; i < kTeeth; ++i) {
        const float base = static_cast<float>(i) * step;
        const D2D1_POINT_2F p0 = pt(rInner, base - step * 0.24f);
        const D2D1_POINT_2F p1 = pt(rOuter, base - step * 0.14f);
        const D2D1_POINT_2F p2 = pt(rOuter, base + step * 0.14f);
        const D2D1_POINT_2F p3 = pt(rInner, base + step * 0.24f);
        if (i == 0) {
            sink.ptr->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
        } else {
            sink.ptr->AddLine(p0);
        }
        sink.ptr->AddLine(p1);
        sink.ptr->AddLine(p2);
        sink.ptr->AddLine(p3);
    }
    sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

    constexpr float rHub = 2.8f;
    sink.ptr->BeginFigure(D2D1::Point2F(cx + rHub, cy), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddArc(D2D1::ArcSegment(
        D2D1::Point2F(cx - rHub, cy), D2D1::SizeF(rHub, rHub), 0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    sink.ptr->AddArc(D2D1::ArcSegment(
        D2D1::Point2F(cx + rHub, cy), D2D1::SizeF(rHub, rHub), 0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

void DrawNormalizedGeo(const UiResources& ui,
                       ID2D1PathGeometry* geo,
                       ID2D1StrokeStyle* strokeStyle,
                       const D2D1_RECT_F& rect,
                       const D2D1_COLOR_F& color,
                       float strokeWidth) noexcept {
    if (!ui.rt || !ui.brush || !geo) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    const float w = rect.right - rect.left;
    const float h = rect.bottom - rect.top;
    const float sz = (std::min)(w, h);
    if (sz <= 1.0f) {
        return;
    }
    const float scale = sz / 24.0f;
    const float tx = rect.left + (w - sz) * 0.5f;
    const float ty = rect.top + (h - sz) * 0.5f;

    D2D1_MATRIX_3X2_F prevXf{};
    ui.rt->GetTransform(&prevXf);
    const D2D1_ANTIALIAS_MODE prevAa = ui.rt->GetAntialiasMode();

    ui.rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    ui.rt->SetTransform(
        D2D1::Matrix3x2F::Scale(scale, scale) *
        D2D1::Matrix3x2F::Translation(tx, ty) *
        prevXf
    );

    ui.brush->SetColor(eff);
    ui.rt->DrawGeometry(geo, ui.brush, strokeWidth / scale, strokeStyle);

    ui.rt->SetTransform(prevXf);
    ui.rt->SetAntialiasMode(prevAa);
}

IDWriteTextFormat* CreateTextFormat(IDWriteFactory* dw,
                                    float fontSize,
                                    DWRITE_FONT_WEIGHT weight,
                                    DWRITE_TEXT_ALIGNMENT hAlign,
                                    DWRITE_PARAGRAPH_ALIGNMENT vAlign,
                                    bool wrap,
                                    IDWriteInlineObject** outEllipsis = nullptr) noexcept {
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
    fmt->SetTextAlignment(hAlign);
    fmt->SetParagraphAlignment(vAlign);
    fmt->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);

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

} // namespace

RepairView::RepairView() {
    RebuildFilter();
    RecomputeSelectedCount();
    RebuildHybridFilter();
}

RepairView::~RepairView() {
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

void RepairView::SetBusyRepairId(const std::string& repairId) {
    busyRepairId_ = repairId;
    if (!busyRepairId_.empty() && pressed_.kind == HitKind::CardFixBtn) {
        pressed_ = {};
    }
}

void RepairView::SetOnRunRepair(std::function<void(const std::string& id, const std::wstring& title)> cb) {
    onRunRepair_ = std::move(cb);
}

void RepairView::SetRestoreCallbacks(RepairRestoreCallbacks cb) {
    restoreCb_ = std::move(cb);
}

void RepairView::SetHybridRestorePoints(std::vector<HybridRestorePoint> points) {
    hybridPoints_ = std::move(points);

    // Preserve only still-existing non-baseline selections
    std::unordered_set<std::string> validKeys;
    validKeys.reserve(hybridPoints_.size());
    for (const auto& pt : hybridPoints_) {
        if (!pt.isFactoryBaseline) {
            validKeys.insert(PointSelectionKey(pt));
        }
    }
    for (auto it = selectedPointKeys_.begin(); it != selectedPointKeys_.end();) {
        if (validKeys.find(*it) == validKeys.end()) {
            it = selectedPointKeys_.erase(it);
        } else {
            ++it;
        }
    }

    RecomputeSelectedCount();
    RebuildHybridFilter();
}

void RepairView::SetRestoreBusy(bool busy, const HybridProgressInfo& progress) {
    const bool wasBusy = restoreBusy_;
    restoreBusy_ = busy;
    restoreProgress_ = progress;
    if (busy) {
        restoreProgress_.percent = (std::clamp)(restoreProgress_.percent, 0, 100);
        if (pressed_.kind == HitKind::CreateBackupBtn ||
            pressed_.kind == HitKind::DeleteSelectedBtn ||
            pressed_.kind == HitKind::TableRowRestoreBtn ||
            pressed_.kind == HitKind::ModalConfirmBtn) {
            pressed_ = {};
        }
    } else if (wasBusy && activeModal_ == ActiveModal::RestoreMethod && modalWaitingRestoreFinish_) {
        CloseModal();
    }
}

void RepairView::SetPendingRebootBanner(bool active, int secondsLeft) {
    pendingRebootActive_ = active;
    pendingRebootSeconds_ = (secondsLeft > 0) ? secondsLeft : 0;
}

void RepairView::SetActiveMode(int mode) {
    const int clamped = (mode == 1) ? 1 : 0;
    if (clamped == activeMode_) {
        return;
    }
    activeMode_ = clamped;
    searchFocused_ = false;
    tableSearchFocused_ = false;
    draggingScrollbar_ = false;
    draggingTableScrollbar_ = false;
    hover_ = {};
    pressed_ = {};
}

int RepairView::GetActiveMode() const noexcept {
    return activeMode_;
}

void RepairView::OpenRestoreModalForPoint(const HybridRestorePoint& target) {
    modalTarget_ = target;
    if (target.protection == HybridProtectionKind::WindowsVss) {
        selectedRestoreMode_ = HybridRestoreMode::WindowsNativeRstrui;
    } else {
        selectedRestoreMode_ = HybridRestoreMode::FullRestoreAndReboot;
    }
    activeModal_ = ActiveModal::RestoreMethod;
    modalWaitingRestoreFinish_ = false;
    searchFocused_ = false;
    tableSearchFocused_ = false;
    createInputFocused_ = false;
    draggingScrollbar_ = false;
    draggingTableScrollbar_ = false;
    hover_ = {};
    pressed_ = {};
}

void RepairView::OpenRestoreModalForBaselineOrLatest() {
    if (hybridPoints_.empty()) {
        return;
    }

    const HybridRestorePoint* chosen = nullptr;

    // 1. Prefer immutable Factory Baseline backed by VOLT
    for (const auto& pt : hybridPoints_) {
        if (pt.isFactoryBaseline && pt.protection != HybridProtectionKind::WindowsVss) {
            chosen = &pt;
            break;
        }
    }
    // 2. Any Factory Baseline
    if (!chosen) {
        for (const auto& pt : hybridPoints_) {
            if (pt.isFactoryBaseline) {
                chosen = &pt;
                break;
            }
        }
    }
    // 3. Latest VOLT-backed snapshot (list is sorted descending by sortEpoch)
    if (!chosen) {
        for (const auto& pt : hybridPoints_) {
            if (pt.protection != HybridProtectionKind::WindowsVss) {
                chosen = &pt;
                break;
            }
        }
    }
    // 4. Fallback to newest point (e.g. Windows VSS)
    if (!chosen) {
        chosen = &hybridPoints_.front();
    }

    OpenRestoreModalForPoint(*chosen);
}

void RepairView::OpenCreateBackupModal(const std::wstring& defaultName) {
    if (restoreBusy_) {
        return;
    }
    createNameInput_ = defaultName.empty()
        ? VoltHybridVssEngine::GenerateDefaultName()
        : defaultName;
    if (createNameInput_.size() > kMaxBackupNameLen) {
        createNameInput_.resize(kMaxBackupNameLen);
    }
    activeModal_ = ActiveModal::CreateBackup;
    modalWaitingRestoreFinish_ = false;
    createInputFocused_ = true;
    searchFocused_ = false;
    tableSearchFocused_ = false;
    draggingScrollbar_ = false;
    draggingTableScrollbar_ = false;
    hover_ = {};
    pressed_ = {};
}

bool RepairView::IsModalOpen() const noexcept {
    return activeModal_ != ActiveModal::None;
}

bool RepairView::HasFocusedSearch() const noexcept {
    if (activeModal_ == ActiveModal::CreateBackup) {
        return createInputFocused_;
    }
    if (activeModal_ != ActiveModal::None) {
        return false;
    }
    return (activeMode_ == 0) ? tableSearchFocused_ : searchFocused_;
}

bool RepairView::BlurFocusedSearch() noexcept {
    const bool had = searchFocused_ || tableSearchFocused_ || createInputFocused_;
    searchFocused_ = false;
    tableSearchFocused_ = false;
    createInputFocused_ = false;
    return had;
}

std::string RepairView::PointSelectionKey(const HybridRestorePoint& pt) {
    if (!pt.id.empty()) {
        return pt.id;
    }
    return "vss_" + std::to_string(pt.winVssSeqNum) + "_" + std::to_string(pt.sortEpoch);
}

void RepairView::RecomputeSelectedCount() noexcept {
    size_t count = 0;
    for (const auto& pt : hybridPoints_) {
        if (pt.isFactoryBaseline) {
            continue;
        }
        try {
            if (selectedPointKeys_.find(PointSelectionKey(pt)) != selectedPointKeys_.end()) {
                ++count;
            }
        } catch (...) {
            // Keep noexcept guarantee
        }
    }
    selectedDeletableCount_ = count;
}

size_t RepairView::CountSelectedDeletablePoints() const noexcept {
    return selectedDeletableCount_;
}

size_t RepairView::CountVisibleDeletablePoints() const noexcept {
    size_t count = 0;
    for (size_t idx : filteredHybridIndices_) {
        if (idx < hybridPoints_.size() && !hybridPoints_[idx].isFactoryBaseline) {
            ++count;
        }
    }
    return count;
}

bool RepairView::IsRadioModeEnabled(int radioIdx) const noexcept {
    if (radioIdx < 0 || radioIdx >= kRestoreRadioCount) {
        return false;
    }
    if (modalTarget_.protection == HybridProtectionKind::WindowsVss) {
        return (radioIdx == 2); // Only WindowsNativeRstrui enabled for WindowsVss-only points
    }
    return true;
}

void RepairView::CloseModal() noexcept {
    activeModal_ = ActiveModal::None;
    modalWaitingRestoreFinish_ = false;
    createInputFocused_ = false;
    hover_ = {};
    pressed_ = {};
}

void RepairView::SubmitCreateBackupModal() {
    if (restoreBusy_) {
        return;
    }
    std::wstring finalName = TrimSpaces(createNameInput_);
    if (finalName.empty()) {
        finalName = VoltHybridVssEngine::GenerateDefaultName();
    }
    CloseModal();
    if (restoreCb_.onCreateBackup) {
        restoreCb_.onCreateBackup(finalName);
    }
}

void RepairView::SubmitRestoreModal() {
    if (restoreBusy_) {
        return;
    }
    HybridRestoreMode mode = selectedRestoreMode_;
    if (modalTarget_.protection == HybridProtectionKind::WindowsVss) {
        mode = HybridRestoreMode::WindowsNativeRstrui;
    }
    const HybridRestorePoint target = modalTarget_;

    if (mode == HybridRestoreMode::WindowsNativeRstrui) {
        CloseModal();
        if (restoreCb_.onStartRestore) {
            restoreCb_.onStartRestore(target, mode);
        }
        return;
    }

    if (restoreCb_.onStartRestore) {
        modalWaitingRestoreFinish_ = true;
        restoreBusy_ = true;
        restoreProgress_ = HybridProgressInfo{
            2, 0, 8, L"Phát hiện & kiểm tra nền tảng (VSS/Vault) → Chuẩn bị khôi phục..."
        };
        restoreCb_.onStartRestore(target, mode);
    } else {
        CloseModal();
    }
}

void RepairView::EnsureDeviceResources(const UiResources& ui) noexcept {
    if (!ui.rt) {
        return;
    }
    if (cachedRt_ != ui.rt) {
        ReleaseDeviceResources();
        cachedRt_ = ui.rt;
        brCardBg_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PRO_CARD_TOP, Theme::TURBO_PRO_CARD_BOT);
        brBtnIce_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_TOP, Theme::TURBO_PURGE_ICE_BOT);
        brBtnIceHover_ = CreateVerticalLinearBrush(
            ui.rt, Theme::TURBO_PURGE_ICE_HOVER_TOP, Theme::TURBO_PURGE_ICE_HOVER_BOT);
        brBottomFade_ = CreateVerticalLinearBrush(
            ui.rt,
            Theme::WithAlpha(Theme::VIEWPORT_FADE_COLOR, 0.0f),
            Theme::VIEWPORT_FADE_COLOR
        );
        brPrimary45_ = CreateVerticalLinearBrush(
            ui.rt, Theme::VSS45_BTN_PRIMARY_TOP, Theme::VSS45_BTN_PRIMARY_BOT);
        brPrimary45Hover_ = CreateVerticalLinearBrush(
            ui.rt, Theme::VSS45_BTN_PRIMARY_HOV_TOP, Theme::VSS45_BTN_PRIMARY_HOV_BOT);
    }
}

void RepairView::EnsureIndependentResources(const UiResources& ui) noexcept {
    if (ui.factory && cachedFactory_ != ui.factory) {
        SafeRelease(strokeRound_);
        SafeRelease(geoLayout4Sq_);
        SafeRelease(geoRefreshArrows_);
        SafeRelease(geoGear_);
        cachedFactory_ = ui.factory;

        const D2D1_STROKE_STYLE_PROPERTIES strokeProps = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND,
            4.0f,
            D2D1_DASH_STYLE_SOLID,
            0.0f
        );
        ui.factory->CreateStrokeStyle(strokeProps, nullptr, 0, &strokeRound_);
        geoLayout4Sq_ = BuildLayout4SqGeometry(ui.factory);
        geoRefreshArrows_ = BuildRefreshArrowsGeometry(ui.factory);
        geoGear_ = BuildGearGeometry(ui.factory);
    }

    if (ui.dw && cachedDw_ != ui.dw) {
        SafeRelease(ellipsisCardTitle_);
        SafeRelease(ellipsisCardDesc_);
        SafeRelease(fmtTitle22_);
        SafeRelease(fmtModalTitle18_);
        SafeRelease(fmtGroup14_);
        SafeRelease(fmtCardTitle135_);
        SafeRelease(fmtCardDesc115_);
        SafeRelease(fmtRadioDesc12Wrap_);
        SafeRelease(fmtBtn125_);
        SafeRelease(fmtPill11Bold_);
        SafeRelease(fmtTableHead12_);
        cachedDw_ = ui.dw;

        fmtTitle22_ = CreateTextFormat(
            ui.dw, 22.0f, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtModalTitle18_ = CreateTextFormat(
            ui.dw, 18.0f, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtGroup14_ = CreateTextFormat(
            ui.dw, 14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtCardTitle135_ = CreateTextFormat(
            ui.dw, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, &ellipsisCardTitle_);
        fmtCardDesc115_ = CreateTextFormat(
            ui.dw, 11.5f, DWRITE_FONT_WEIGHT_REGULAR,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, &ellipsisCardDesc_);
        fmtRadioDesc12Wrap_ = CreateTextFormat(
            ui.dw, 12.0f, DWRITE_FONT_WEIGHT_REGULAR,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
        fmtBtn125_ = CreateTextFormat(
            ui.dw, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtPill11Bold_ = CreateTextFormat(
            ui.dw, 11.0f, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtTableHead12_ = CreateTextFormat(
            ui.dw, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }
}

void RepairView::ReleaseDeviceResources() noexcept {
    SafeRelease(brCardBg_);
    SafeRelease(brBtnIce_);
    SafeRelease(brBtnIceHover_);
    SafeRelease(brBottomFade_);
    SafeRelease(brPrimary45_);
    SafeRelease(brPrimary45Hover_);
    cachedRt_ = nullptr;
}

void RepairView::ReleaseIndependentResources() noexcept {
    SafeRelease(strokeRound_);
    SafeRelease(geoLayout4Sq_);
    SafeRelease(geoRefreshArrows_);
    SafeRelease(geoGear_);
    cachedFactory_ = nullptr;

    SafeRelease(ellipsisCardTitle_);
    SafeRelease(ellipsisCardDesc_);
    SafeRelease(fmtTitle22_);
    SafeRelease(fmtModalTitle18_);
    SafeRelease(fmtGroup14_);
    SafeRelease(fmtCardTitle135_);
    SafeRelease(fmtCardDesc115_);
    SafeRelease(fmtRadioDesc12Wrap_);
    SafeRelease(fmtBtn125_);
    SafeRelease(fmtPill11Bold_);
    SafeRelease(fmtTableHead12_);
    cachedDw_ = nullptr;
}

void RepairView::RebuildFilter() {
    filteredCatalogIndices_.clear();
    const auto& catalog = SystemRepairer::GetCatalog();
    const std::wstring needle = ToLowerVi(searchQuery_);

    for (size_t i = 0; i < catalog.size(); ++i) {
        const RepairItemDef& item = catalog[i];
        if (activeCategory_ != RepairCategory::All && item.category != activeCategory_) {
            continue;
        }
        if (!needle.empty()) {
            const std::wstring titleLow = ToLowerVi(item.title);
            const std::wstring descLow = ToLowerVi(item.description);
            const std::wstring catLow = ToLowerVi(std::wstring(CategoryLabel(item.category)));
            if (titleLow.find(needle) == std::wstring::npos &&
                descLow.find(needle) == std::wstring::npos &&
                catLow.find(needle) == std::wstring::npos) {
                continue;
            }
        }
        filteredCatalogIndices_.push_back(i);
    }
}

void RepairView::RebuildHybridFilter() {
    filteredHybridIndices_.clear();
    filteredHybridIndices_.reserve(hybridPoints_.size());
    const std::wstring needle = ToLowerVi(tableSearchQuery_);

    for (size_t i = 0; i < hybridPoints_.size(); ++i) {
        const HybridRestorePoint& pt = hybridPoints_[i];
        if (!needle.empty()) {
            const std::wstring nameLow = ToLowerVi(pt.name);
            const std::wstring dateLow = ToLowerVi(pt.createdFormatted);
            const std::wstring kindLow = ToLowerVi(std::wstring(ProtectionLabel(pt.protection)));
            const std::wstring baseTag = pt.isFactoryBaseline ? ToLowerVi(L"Mốc gốc") : std::wstring{};
            if (nameLow.find(needle) == std::wstring::npos &&
                dateLow.find(needle) == std::wstring::npos &&
                kindLow.find(needle) == std::wstring::npos &&
                (baseTag.empty() || baseTag.find(needle) == std::wstring::npos)) {
                continue;
            }
        }
        filteredHybridIndices_.push_back(i);
    }
}

RepairView::LayoutMetrics RepairView::ComputeLayout(const D2D1_RECT_F& bounds) const {
    LayoutMetrics m{};

    const float extraPadX = (bounds.left < kMarginX) ? (kMarginX - bounds.left) : 0.0f;
    const float x0 = bounds.left + extraPadX;
    const float x1 = (std::max)(x0 + 360.0f, bounds.right - extraPadX);
    const float innerW = x1 - x0;
    const float y0 = bounds.top;

    // 1. Shared Header Row (52px) + Right-Aligned 2-Mode Switcher
    m.headerRect = D2D1::RectF(x0, y0, x1, y0 + kHeaderH);
    const float switcherW =
        kModeWrapPad * 2.0f + kModePillWidths[0] + kModePillGap + kModePillWidths[1];
    const float switcherTop = y0 + (kHeaderH - kModeWrapH) * 0.5f;
    m.modeWrapRect = D2D1::RectF(x1 - switcherW, switcherTop, x1, switcherTop + kModeWrapH);

    float mx = m.modeWrapRect.left + kModeWrapPad;
    for (int i = 0; i < kModeCount; ++i) {
        const float w = kModePillWidths[static_cast<size_t>(i)];
        m.modePillRects[static_cast<size_t>(i)] = D2D1::RectF(
            mx,
            m.modeWrapRect.top + kModeWrapPad,
            mx + w,
            m.modeWrapRect.bottom - kModeWrapPad
        );
        mx += w + kModePillGap;
    }

    // -------------------------------------------------------------------------
    // Mode 0 Layout: Tạo khôi phục (Hybrid VOLT + Windows VSS)
    // -------------------------------------------------------------------------
    if (activeMode_ == 0) {
        float curY = m.headerRect.bottom;

        // Pending 10s Reboot Banner (only when active)
        if (pendingRebootActive_) {
            curY += kRebootBannerTopGap;
            m.rebootBannerRect = D2D1::RectF(x0, curY, x1, curY + kRebootBannerH);
            const float btnCy = (m.rebootBannerRect.top + m.rebootBannerRect.bottom) * 0.5f;
            m.rebootCancelBtnRect = D2D1::RectF(
                m.rebootBannerRect.right - 10.0f - kRebootCancelBtnW,
                btnCy - kRebootCancelBtnH * 0.5f,
                m.rebootBannerRect.right - 10.0f,
                btnCy + kRebootCancelBtnH * 0.5f
            );
            curY = m.rebootBannerRect.bottom;
        }

        // Toolbar Row (36px)
        curY += kToolbarTopGap;
        m.toolbarRect = D2D1::RectF(x0, curY, x1, curY + kToolbarH);

        // Left: Search Box (240px) + Refresh button (36px)
        m.tableSearchRect = D2D1::RectF(x0, curY, x0 + kTableSearchW, curY + kToolbarH);
        m.tableSearchClearRect = D2D1::RectF(
            m.tableSearchRect.right - 26.0f,
            m.tableSearchRect.top + 5.0f,
            m.tableSearchRect.right - 4.0f,
            m.tableSearchRect.bottom - 5.0f
        );
        m.refreshBtnRect = D2D1::RectF(
            m.tableSearchRect.right + 8.0f,
            curY,
            m.tableSearchRect.right + 8.0f + kRefreshBtnW,
            curY + kToolbarH
        );

        // Right-aligned action buttons (Right-to-Left)
        m.createBackupBtnRect = D2D1::RectF(x1 - kCreateBtnW, curY, x1, curY + kToolbarH);
        const float delRight = m.createBackupBtnRect.left - kToolbarGap;
        m.deleteSelectedBtnRect = D2D1::RectF(delRight - kDeleteBtnW, curY, delRight, curY + kToolbarH);
        const float netRight = m.deleteSelectedBtnRect.left - kToolbarGap;
        m.quickNetWifiBtnRect = D2D1::RectF(
            (std::max)(m.refreshBtnRect.right + 8.0f, netRight - kQuickNetBtnW),
            curY,
            netRight,
            curY + kToolbarH
        );

        // 5-Column Backup Table Card (>= 108px Dock clearance)
        const float tableTop = m.toolbarRect.bottom + kTableTopGap;
        const float tableBottom = (std::max)(tableTop + 160.0f, bounds.bottom - kViewportBottomMargin);
        m.tableCardRect = D2D1::RectF(x0, tableTop, x1, tableBottom);
        m.tableHeaderRect = D2D1::RectF(x0, tableTop, x1, tableTop + kTableHeaderH);

        const float bodyRight = (std::max)(x0 + 200.0f, x1 - kScrollbarLaneW);
        m.tableBodyViewport = D2D1::RectF(
            x0 + 1.0f,
            m.tableHeaderRect.bottom,
            bodyRight,
            (std::max)(m.tableHeaderRect.bottom + 40.0f, tableBottom - 1.0f)
        );

        // 5 Column X boundaries
        m.colCheckRight = x0 + kColCheckW;
        m.colActionRight = bodyRight;
        m.colKindRight = (std::max)(m.colCheckRight + 160.0f, m.colActionRight - kColActionW);
        m.colDateRight = (std::max)(m.colCheckRight + 120.0f, m.colKindRight - kColKindW);
        m.colNameRight = (std::max)(m.colCheckRight + 80.0f, m.colDateRight - kColDateW);

        // Master Checkbox centered in Col 1 of Table Header
        const float mcx = (x0 + m.colCheckRight) * 0.5f + 2.0f;
        const float mcy = (m.tableHeaderRect.top + m.tableHeaderRect.bottom) * 0.5f;
        m.tableMasterCheckRect = D2D1::RectF(
            mcx - kCheckboxSize * 0.5f,
            mcy - kCheckboxSize * 0.5f,
            mcx + kCheckboxSize * 0.5f,
            mcy + kCheckboxSize * 0.5f
        );

        // Table scrollable content height
        const float busyTopPad = (restoreBusy_ && activeModal_ == ActiveModal::None)
            ? (kTableBusyBannerH + 8.0f)
            : 0.0f;
        const float rowsH = static_cast<float>(filteredHybridIndices_.size()) * kTableRowH;
        m.tableContentHeight = filteredHybridIndices_.empty()
            ? (busyTopPad + 140.0f)
            : (busyTopPad + rowsH + kTableBottomPad);
        const float bodyH = m.tableBodyViewport.bottom - m.tableBodyViewport.top;
        m.tableMaxScroll = (std::max)(0.0f, m.tableContentHeight - bodyH);

        // Table Scrollbar track & thumb
        const float trackTop = m.tableBodyViewport.top + 6.0f;
        const float trackBottom = (std::max)(trackTop + 40.0f, m.tableBodyViewport.bottom - 6.0f);
        const float trackRight = x1 - 4.0f;
        const float trackLeft = trackRight - kScrollbarWidth;
        m.tableScrollTrackRect = D2D1::RectF(trackLeft, trackTop, trackRight, trackBottom);

        if (m.tableMaxScroll > 0.5f) {
            const float trackH = m.tableScrollTrackRect.bottom - m.tableScrollTrackRect.top;
            const float visibleRatio = (std::clamp)(
                bodyH / (std::max)(1.0f, m.tableContentHeight), 0.14f, 1.0f);
            const float thumbH = (std::max)(34.0f, trackH * visibleRatio);
            const float scrollRatio = (std::clamp)(tableScroll_.CurrentY() / m.tableMaxScroll, 0.0f, 1.0f);
            const float thumbTop = m.tableScrollTrackRect.top + (trackH - thumbH) * scrollRatio;
            m.tableScrollThumbRect = D2D1::RectF(trackLeft, thumbTop, trackRight, thumbTop + thumbH);
        }

        return m;
    }

    // -------------------------------------------------------------------------
    // Mode 1 Layout: Sửa lỗi hệ thống (100% preserved existing 16+ tools grid)
    // -------------------------------------------------------------------------
    const float filterY = m.headerRect.bottom + kFilterTopGap;
    m.filterBarRect = D2D1::RectF(x0, filterY, x1, filterY + kFilterPillH);
    float px = x0;
    for (int i = 0; i < kFilterCount; ++i) {
        const float w = kFilterTabs[static_cast<size_t>(i)].pillWidth;
        m.filterPillRects[static_cast<size_t>(i)] = D2D1::RectF(px, filterY, px + w, filterY + kFilterPillH);
        px += w + kFilterPillGap;
    }

    // Right-aligned Search Box on Filter Row (plenty of clearance from the 5 pills)
    const float searchW = (std::clamp)(std::round(innerW * 0.22f), 210.0f, 260.0f);
    const float searchLeft = (std::max)(m.filterPillRects[kFilterCount - 1].right + 12.0f, x1 - searchW);
    m.searchRect = D2D1::RectF(searchLeft, filterY, x1, filterY + kSearchH);
    m.searchClearRect = D2D1::RectF(
        m.searchRect.right - 26.0f,
        m.searchRect.top + 4.0f,
        m.searchRect.right - 4.0f,
        m.searchRect.bottom - 4.0f
    );

    // Scrollable 2-Column Grid Viewport (>= 108px Dock clearance)
    const float gridTop = m.filterBarRect.bottom + kGridTopGap;
    const float gridRight = (std::max)(x0 + 1.0f, x1 - kScrollbarLaneW);
    const float viewportBottom = (std::max)(gridTop + 120.0f, bounds.bottom - kViewportBottomMargin);
    m.gridViewport = D2D1::RectF(x0, gridTop, gridRight, viewportBottom);

    const float gridW = (std::max)(0.0f, m.gridViewport.right - m.gridViewport.left);
    m.colWidth = (std::max)(120.0f, (gridW - kColGap) * 0.5f);

    const auto& catalog = SystemRepairer::GetCatalog();
    const bool showGrouped = (activeCategory_ == RepairCategory::All && searchQuery_.empty());

    float cursorY = 2.0f;
    if (showGrouped) {
        for (size_t g = 0; g < kOrderedGroups.size(); ++g) {
            const RepairCategory cat = kOrderedGroups[g];
            std::vector<size_t> groupItems;
            groupItems.reserve(6);
            for (size_t idx : filteredCatalogIndices_) {
                if (catalog[idx].category == cat) {
                    groupItems.push_back(idx);
                }
            }
            if (groupItems.empty()) {
                continue;
            }
            if (!m.sectionHeaders.empty()) {
                cursorY += kSectionGroupGap;
            }
            m.sectionHeaders.push_back(SectionHeaderSlot{cat, cursorY});
            cursorY += kSectionHeaderH + kSectionHeaderBottomGap;

            const size_t rowCount = (groupItems.size() + 1u) / 2u;
            for (size_t k = 0; k < groupItems.size(); ++k) {
                const size_t row = k / 2u;
                const size_t col = k % 2u;
                CardSlot slot{};
                slot.catalogIndex = groupItems[k];
                slot.contentX = static_cast<float>(col) * (m.colWidth + kColGap);
                slot.contentY = cursorY + static_cast<float>(row) * (kCardH + kRowGap);
                slot.width = m.colWidth;
                slot.height = kCardH;
                m.cards.push_back(slot);
            }
            cursorY += static_cast<float>(rowCount) * kCardH +
                       static_cast<float>(rowCount > 0u ? (rowCount - 1u) : 0u) * kRowGap;
        }
    } else {
        const size_t count = filteredCatalogIndices_.size();
        const size_t rowCount = (count + 1u) / 2u;
        for (size_t k = 0; k < count; ++k) {
            const size_t row = k / 2u;
            const size_t col = k % 2u;
            CardSlot slot{};
            slot.catalogIndex = filteredCatalogIndices_[k];
            slot.contentX = static_cast<float>(col) * (m.colWidth + kColGap);
            slot.contentY = cursorY + static_cast<float>(row) * (kCardH + kRowGap);
            slot.width = m.colWidth;
            slot.height = kCardH;
            m.cards.push_back(slot);
        }
        if (rowCount > 0u) {
            cursorY += static_cast<float>(rowCount) * kCardH +
                       static_cast<float>(rowCount - 1u) * kRowGap;
        } else {
            cursorY = 120.0f;
        }
    }

    m.contentHeight = m.cards.empty() ? 120.0f : (cursorY + kBottomScrollPad);
    const float viewportH = m.gridViewport.bottom - m.gridViewport.top;
    m.maxScroll = (std::max)(0.0f, m.contentHeight - viewportH);

    // Thin 5px Scrollbar aligned with gridViewport
    const float trackTop = m.gridViewport.top + 2.0f;
    const float trackBottom = (std::max)(trackTop + 40.0f, m.gridViewport.bottom - 4.0f);
    const float trackRight = x1 - 2.0f;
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

    return m;
}

RepairView::ModalMetrics RepairView::ComputeModalLayout(const D2D1_RECT_F& bounds) const noexcept {
    ModalMetrics mm{};
    const float cx = (bounds.left + bounds.right) * 0.5f;
    const float cy = (bounds.top + bounds.bottom) * 0.5f;
    const float availW = (std::max)(320.0f, (bounds.right - bounds.left) - 40.0f);

    if (activeModal_ == ActiveModal::RestoreMethod) {
        const float cardW = (std::min)(kRestoreModalW, availW);
        const float progressExtraH = restoreBusy_ ? 56.0f : 0.0f;
        const float cardH = 420.0f + progressExtraH;

        mm.cardRect = D2D1::RectF(
            std::round(cx - cardW * 0.5f),
            std::round(cy - cardH * 0.5f),
            std::round(cx + cardW * 0.5f),
            std::round(cy + cardH * 0.5f)
        );
        mm.closeBtnRect = D2D1::RectF(
            mm.cardRect.right - kModalPad - kModalCloseBtnSz + 6.0f,
            mm.cardRect.top + kModalPad - 4.0f,
            mm.cardRect.right - kModalPad + 6.0f,
            mm.cardRect.top + kModalPad - 4.0f + kModalCloseBtnSz
        );

        const float contentL = mm.cardRect.left + kModalPad;
        const float contentR = mm.cardRect.right - kModalPad;
        float ry = mm.cardRect.top + kModalPad + 64.0f;
        for (int i = 0; i < kRestoreRadioCount; ++i) {
            mm.radioRects[static_cast<size_t>(i)] = D2D1::RectF(contentL, ry, contentR, ry + kRadioCardH);
            ry += kRadioCardH + kRadioCardGap;
        }

        if (restoreBusy_) {
            const float progTop = ry + 6.0f;
            mm.progressAreaRect = D2D1::RectF(contentL, progTop, contentR, progTop + 42.0f);
        }

        const float btnBottom = mm.cardRect.bottom - kModalPad;
        const float btnTop = btnBottom - kModalBtnH;
        const float confirmW = 186.0f;
        const float cancelW = 104.0f;
        mm.confirmBtnRect = D2D1::RectF(contentR - confirmW, btnTop, contentR, btnBottom);
        mm.cancelBtnRect = D2D1::RectF(
            mm.confirmBtnRect.left - 12.0f - cancelW, btnTop, mm.confirmBtnRect.left - 12.0f, btnBottom);
    } else if (activeModal_ == ActiveModal::CreateBackup) {
        const float cardW = (std::min)(kCreateModalW, availW);
        const float cardH = 248.0f;

        mm.cardRect = D2D1::RectF(
            std::round(cx - cardW * 0.5f),
            std::round(cy - cardH * 0.5f),
            std::round(cx + cardW * 0.5f),
            std::round(cy + cardH * 0.5f)
        );
        mm.closeBtnRect = D2D1::RectF(
            mm.cardRect.right - kModalPad - kModalCloseBtnSz + 6.0f,
            mm.cardRect.top + kModalPad - 4.0f,
            mm.cardRect.right - kModalPad + 6.0f,
            mm.cardRect.top + kModalPad - 4.0f + kModalCloseBtnSz
        );

        const float contentL = mm.cardRect.left + kModalPad;
        const float contentR = mm.cardRect.right - kModalPad;
        const float inputTop = mm.cardRect.top + kModalPad + 92.0f;
        mm.inputRect = D2D1::RectF(contentL, inputTop, contentR, inputTop + kCreateInputH);
        mm.inputClearRect = D2D1::RectF(
            mm.inputRect.right - 30.0f,
            mm.inputRect.top + 6.0f,
            mm.inputRect.right - 6.0f,
            mm.inputRect.bottom - 6.0f
        );

        const float btnBottom = mm.cardRect.bottom - kModalPad;
        const float btnTop = btnBottom - kModalBtnH;
        const float confirmW = 132.0f;
        const float cancelW = 100.0f;
        mm.confirmBtnRect = D2D1::RectF(contentR - confirmW, btnTop, contentR, btnBottom);
        mm.cancelBtnRect = D2D1::RectF(
            mm.confirmBtnRect.left - 12.0f - cancelW, btnTop, mm.confirmBtnRect.left - 12.0f, btnBottom);
    }

    return mm;
}

D2D1_RECT_F RepairView::ComputeCardScreenRect(const LayoutMetrics& m, const CardSlot& slot) const noexcept {
    const float left = m.gridViewport.left + slot.contentX;
    const float top = m.gridViewport.top + slot.contentY - scroll_.CurrentY();
    return D2D1::RectF(left, top, left + slot.width, top + slot.height);
}

D2D1_RECT_F RepairView::ComputeFixBtnRect(const D2D1_RECT_F& cardRect) const noexcept {
    const float right = cardRect.right - 14.0f;
    const float left = right - kFixBtnW;
    const float cy = (cardRect.top + cardRect.bottom) * 0.5f;
    return D2D1::RectF(left, cy - kFixBtnH * 0.5f, right, cy + kFixBtnH * 0.5f);
}

D2D1_RECT_F RepairView::ComputeTableRowRect(const LayoutMetrics& m, size_t visibleRowIdx) const noexcept {
    const float busyTopPad = (restoreBusy_ && activeModal_ == ActiveModal::None)
        ? (kTableBusyBannerH + 8.0f)
        : 0.0f;
    const float top = m.tableBodyViewport.top + busyTopPad +
                      static_cast<float>(visibleRowIdx) * kTableRowH - tableScroll_.CurrentY();
    return D2D1::RectF(m.tableBodyViewport.left, top, m.tableBodyViewport.right, top + kTableRowH);
}

D2D1_RECT_F RepairView::ComputeTableRowCheckRect(const LayoutMetrics& m,
                                                 const D2D1_RECT_F& rowRect) const noexcept {
    const float cx = (m.tableCardRect.left + m.colCheckRight) * 0.5f + 2.0f;
    const float cy = (rowRect.top + rowRect.bottom) * 0.5f;
    return D2D1::RectF(
        cx - kCheckboxSize * 0.5f,
        cy - kCheckboxSize * 0.5f,
        cx + kCheckboxSize * 0.5f,
        cy + kCheckboxSize * 0.5f
    );
}

D2D1_RECT_F RepairView::ComputeTableRowRestoreBtnRect(const LayoutMetrics& m,
                                                      const D2D1_RECT_F& rowRect) const noexcept {
    const float cx = (m.colKindRight + m.colActionRight) * 0.5f;
    const float cy = (rowRect.top + rowRect.bottom) * 0.5f;
    return D2D1::RectF(
        cx - kRowRestoreBtnW * 0.5f,
        cy - kRowRestoreBtnH * 0.5f,
        cx + kRowRestoreBtnW * 0.5f,
        cy + kRowRestoreBtnH * 0.5f
    );
}

RepairView::HitTarget RepairView::HitTestModal(float x, float y, const D2D1_RECT_F& bounds) const noexcept {
    if (activeModal_ == ActiveModal::None || x < 0.0f || y < 0.0f) {
        return {};
    }
    const ModalMetrics mm = ComputeModalLayout(bounds);

    if (!draw::PointInRect(x, y, mm.cardRect)) {
        return {HitKind::ModalScrim, 0};
    }
    if (draw::PointInRect(x, y, mm.closeBtnRect)) {
        return {HitKind::ModalCloseBtn, 0};
    }
    if (draw::PointInRect(x, y, mm.confirmBtnRect)) {
        return {HitKind::ModalConfirmBtn, 0};
    }
    if (draw::PointInRect(x, y, mm.cancelBtnRect)) {
        return {HitKind::ModalCancelBtn, 0};
    }

    if (activeModal_ == ActiveModal::RestoreMethod) {
        for (int i = 0; i < kRestoreRadioCount; ++i) {
            if (draw::PointInRect(x, y, mm.radioRects[static_cast<size_t>(i)])) {
                return {HitKind::ModalRadioCard, i};
            }
        }
    } else if (activeModal_ == ActiveModal::CreateBackup) {
        if (!createNameInput_.empty() && draw::PointInRect(x, y, mm.inputClearRect)) {
            return {HitKind::ModalCreateInputClear, 0};
        }
        if (draw::PointInRect(x, y, mm.inputRect)) {
            return {HitKind::ModalCreateInput, 0};
        }
    }

    return {};
}

RepairView::HitTarget RepairView::HitTest(float x,
                                          float y,
                                          const LayoutMetrics& m,
                                          const D2D1_RECT_F& bounds) const noexcept {
    if (x < 0.0f || y < 0.0f) {
        return {};
    }
    if (activeModal_ != ActiveModal::None) {
        return HitTestModal(x, y, bounds);
    }

    // Shared 2-mode switcher pills
    for (int i = 0; i < kModeCount; ++i) {
        if (draw::PointInRect(x, y, m.modePillRects[static_cast<size_t>(i)])) {
            return {HitKind::ModeTab, i};
        }
    }

    if (activeMode_ == 0) {
        if (pendingRebootActive_ && draw::PointInRect(x, y, m.rebootCancelBtnRect)) {
            return {HitKind::RebootCancelBtn, 0};
        }
        if (!tableSearchQuery_.empty() && draw::PointInRect(x, y, m.tableSearchClearRect)) {
            return {HitKind::TableSearchClear, 0};
        }
        if (draw::PointInRect(x, y, m.tableSearchRect)) {
            return {HitKind::TableSearchBox, 0};
        }
        if (draw::PointInRect(x, y, m.refreshBtnRect)) {
            return {HitKind::RefreshPointsBtn, 0};
        }
        if (draw::PointInRect(x, y, m.quickNetWifiBtnRect)) {
            return {HitKind::QuickNetWifiBtn, 0};
        }
        if (draw::PointInRect(x, y, m.deleteSelectedBtnRect)) {
            return {HitKind::DeleteSelectedBtn, 0};
        }
        if (draw::PointInRect(x, y, m.createBackupBtnRect)) {
            return {HitKind::CreateBackupBtn, 0};
        }

        // Master checkbox (generous 28x28 hit rect around 16x16 box)
        const D2D1_RECT_F masterHit = D2D1::RectF(
            m.tableMasterCheckRect.left - 6.0f,
            m.tableMasterCheckRect.top - 6.0f,
            m.tableMasterCheckRect.right + 6.0f,
            m.tableMasterCheckRect.bottom + 6.0f
        );
        if (draw::PointInRect(x, y, masterHit)) {
            return {HitKind::TableMasterCheck, 0};
        }

        // Table scrollbar
        if (m.tableMaxScroll > 0.5f) {
            const D2D1_RECT_F hitThumb = D2D1::RectF(
                m.tableScrollThumbRect.left - 5.0f,
                m.tableScrollThumbRect.top,
                m.tableScrollThumbRect.right + 4.0f,
                m.tableScrollThumbRect.bottom
            );
            if (draw::PointInRect(x, y, hitThumb)) {
                return {HitKind::TableScrollbarThumb, 0};
            }
            const D2D1_RECT_F hitTrack = D2D1::RectF(
                m.tableScrollTrackRect.left - 5.0f,
                m.tableScrollTrackRect.top,
                m.tableScrollTrackRect.right + 4.0f,
                m.tableScrollTrackRect.bottom
            );
            if (draw::PointInRect(x, y, hitTrack)) {
                return {HitKind::TableScrollbarTrack, 0};
            }
        }

        // Table rows
        if (draw::PointInRect(x, y, m.tableBodyViewport)) {
            for (size_t i = 0; i < filteredHybridIndices_.size(); ++i) {
                const D2D1_RECT_F rowR = ComputeTableRowRect(m, i);
                if (rowR.bottom < m.tableBodyViewport.top || rowR.top > m.tableBodyViewport.bottom) {
                    continue;
                }
                if (draw::PointInRect(x, y, rowR)) {
                    const D2D1_RECT_F btnR = ComputeTableRowRestoreBtnRect(m, rowR);
                    if (draw::PointInRect(x, y, btnR)) {
                        return {HitKind::TableRowRestoreBtn, static_cast<int>(i)};
                    }
                    const D2D1_RECT_F chkR = ComputeTableRowCheckRect(m, rowR);
                    const D2D1_RECT_F chkHit = D2D1::RectF(
                        chkR.left - 8.0f, chkR.top - 8.0f, chkR.right + 8.0f, chkR.bottom + 8.0f);
                    if (draw::PointInRect(x, y, chkHit)) {
                        return {HitKind::TableRowCheck, static_cast<int>(i)};
                    }
                    return {};
                }
            }
        }

        return {};
    }

    // Mode 1 (SystemRepairer) HitTest
    if (!searchQuery_.empty() && draw::PointInRect(x, y, m.searchClearRect)) {
        return {HitKind::SearchClear, 0};
    }
    if (draw::PointInRect(x, y, m.searchRect)) {
        return {HitKind::SearchBox, 0};
    }

    for (int i = 0; i < kFilterCount; ++i) {
        if (draw::PointInRect(x, y, m.filterPillRects[static_cast<size_t>(i)])) {
            return {HitKind::FilterPill, i};
        }
    }

    if (m.maxScroll > 0.5f) {
        const D2D1_RECT_F hitThumb = D2D1::RectF(
            m.scrollThumbRect.left - 5.0f,
            m.scrollThumbRect.top,
            m.scrollThumbRect.right + 4.0f,
            m.scrollThumbRect.bottom
        );
        if (draw::PointInRect(x, y, hitThumb)) {
            return {HitKind::ScrollbarThumb, 0};
        }
        const D2D1_RECT_F hitTrack = D2D1::RectF(
            m.scrollTrackRect.left - 5.0f,
            m.scrollTrackRect.top,
            m.scrollTrackRect.right + 4.0f,
            m.scrollTrackRect.bottom
        );
        if (draw::PointInRect(x, y, hitTrack)) {
            return {HitKind::ScrollbarTrack, 0};
        }
    }

    if (draw::PointInRect(x, y, m.gridViewport)) {
        for (size_t i = 0; i < m.cards.size(); ++i) {
            const D2D1_RECT_F cardR = ComputeCardScreenRect(m, m.cards[i]);
            if (cardR.bottom < m.gridViewport.top || cardR.top > m.gridViewport.bottom) {
                continue;
            }
            if (draw::PointInRect(x, y, cardR)) {
                const D2D1_RECT_F btnR = ComputeFixBtnRect(cardR);
                if (draw::PointInRect(x, y, btnR)) {
                    return {HitKind::CardFixBtn, static_cast<int>(i)};
                }
                return {HitKind::CardBody, static_cast<int>(i)};
            }
        }
    }

    return {};
}

void RepairView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    lastBounds_ = bounds;
    hasLastBounds_ = true;

    EnsureDeviceResources(ui);
    EnsureIndependentResources(ui);
    icons::EnsureResources(ui.factory);

    LayoutMetrics m = ComputeLayout(bounds);

    if (activeMode_ == 0) {
        tableScroll_.SetMaxScroll(m.tableMaxScroll);
        if (m.tableMaxScroll > 0.5f) {
            const float trackH = m.tableScrollTrackRect.bottom - m.tableScrollTrackRect.top;
            const float bodyH = m.tableBodyViewport.bottom - m.tableBodyViewport.top;
            const float visibleRatio = (std::clamp)(
                bodyH / (std::max)(1.0f, m.tableContentHeight), 0.14f, 1.0f);
            const float thumbH = (std::max)(34.0f, trackH * visibleRatio);
            const float scrollRatio = (std::clamp)(tableScroll_.SnappedY(ui.dpiScale) / m.tableMaxScroll, 0.0f, 1.0f);
            const float thumbTop = m.tableScrollTrackRect.top + (trackH - thumbH) * scrollRatio;
            m.tableScrollThumbRect = D2D1::RectF(
                m.tableScrollTrackRect.left, thumbTop, m.tableScrollTrackRect.right, thumbTop + thumbH);
        }

        RenderHeaderAndSwitcher(ui, m);
        if (pendingRebootActive_) {
            RenderRebootBanner(ui, m);
        }
        RenderRestoreToolbar(ui, m);
        RenderBackupTable(ui, m);
        RenderTableBottomFade(ui, m);
        RenderTableScrollbar(ui, m);
    } else {
        scroll_.SetMaxScroll(m.maxScroll);
        if (m.maxScroll > 0.5f) {
            const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
            const float viewportH = m.gridViewport.bottom - m.gridViewport.top;
            const float visibleRatio = (std::clamp)(
                viewportH / (std::max)(1.0f, m.contentHeight), 0.14f, 1.0f);
            const float thumbH = (std::max)(34.0f, trackH * visibleRatio);
            const float scrollRatio = (std::clamp)(scroll_.SnappedY(ui.dpiScale) / m.maxScroll, 0.0f, 1.0f);
            const float thumbTop = m.scrollTrackRect.top + (trackH - thumbH) * scrollRatio;
            m.scrollThumbRect = D2D1::RectF(
                m.scrollTrackRect.left, thumbTop, m.scrollTrackRect.right, thumbTop + thumbH);
        }

        RenderHeaderAndSwitcher(ui, m);
        RenderFilterPillsAndSearch(ui, m);
        RenderCards(ui, m);
        RenderBottomFade(ui, m);
        RenderScrollbar(ui, m);
    }

    if (activeModal_ != ActiveModal::None) {
        RenderActiveModal(ui, bounds);
    }
}

void RepairView::RenderHeaderAndSwitcher(const UiResources& ui, const LayoutMetrics& m) const {
    float textRight = (std::max)(m.headerRect.left + 200.0f, m.modeWrapRect.left - 16.0f);

    // Optional busy repair badge left of mode switcher when Mode 1 is actively repairing
    if (activeMode_ == 1 && !busyRepairId_.empty()) {
        std::wstring statusText = L"Đang thực thi sửa lỗi...";
        if (const RepairItemDef* busyItem = SystemRepairer::FindItem(busyRepairId_)) {
            statusText = L"Đang chạy: " + busyItem->title;
        }
        const float badgeW = (std::min)(
            260.0f,
            (std::max)(132.0f, draw::MeasureTextWidth(ui, statusText, ui.fontBadge, 240.0f) + 20.0f));
        const float badgeCy = (m.headerRect.top + m.headerRect.bottom) * 0.5f;
        const D2D1_RECT_F badgeR = D2D1::RectF(
            m.modeWrapRect.left - 12.0f - badgeW,
            badgeCy - 13.0f,
            m.modeWrapRect.left - 12.0f,
            badgeCy + 13.0f
        );
        if (badgeR.left > m.headerRect.left + 260.0f) {
            draw::DrawPastelBadge(
                ui,
                badgeR,
                statusText,
                Theme::STATUS_WARN_BG,
                Theme::VSS_BADGE_BORDER,
                Theme::STATUS_WARN,
                8.0f
            );
            textRight = badgeR.left - 12.0f;
        }
    }

    const D2D1_RECT_F titleR = D2D1::RectF(
        m.headerRect.left, m.headerRect.top, textRight, m.headerRect.top + 29.0f);
    const D2D1_RECT_F subR = D2D1::RectF(
        m.headerRect.left, m.headerRect.top + 30.0f, textRight, m.headerRect.bottom);

    if (activeMode_ == 0) {
        draw::DrawTextClipped(
            ui,
            L"Tạo khôi phục",
            fmtTitle22_ ? fmtTitle22_ : ui.fontTitle,
            titleR,
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        draw::DrawTextEllipsis(
            ui,
            L"Tạo và quản lý điểm khôi phục hệ thống Sora + Windows VSS",
            ui.fontSmall,
            subR,
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    } else {
        draw::DrawTextClipped(
            ui,
            L"Sửa lỗi hệ thống",
            fmtTitle22_ ? fmtTitle22_ : ui.fontTitle,
            titleR,
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        const std::wstring headerSub =
            L"Khắc phục nhanh " + std::to_wstring(SystemRepairer::GetCatalog().size()) +
            L" sự cố mạng, giao diện, dịch vụ và thiết bị trên Windows.";
        draw::DrawTextEllipsis(
            ui,
            headerSub,
            ui.fontSmall,
            subR,
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // 2-Mode Segmented Switcher
    draw::FillRoundRect(ui, m.modeWrapRect, kModeWrapRadius, Theme::SEG_WRAP_BG);
    draw::DrawRoundRect(ui, m.modeWrapRect, kModeWrapRadius, Theme::BORDER_DEFAULT, 1.0f);

    for (int i = 0; i < kModeCount; ++i) {
        const D2D1_RECT_F& pillR = m.modePillRects[static_cast<size_t>(i)];
        const bool isActive = (activeMode_ == i);
        const bool isHover =
            (!isActive && activeModal_ == ActiveModal::None &&
             hover_.kind == HitKind::ModeTab && hover_.index == i);

        if (isActive) {
            DrawCardElevationShadow(ui, pillR, kModePillRadius);
            draw::FillRoundRect(ui, pillR, kModePillRadius, Theme::BG_CARD);
            draw::DrawRoundRect(ui, pillR, kModePillRadius, Theme::SEG_ACTIVE_BORDER, 1.0f);
        } else if (isHover) {
            draw::FillRoundRect(ui, pillR, kModePillRadius, Theme::BG_SURFACE_HOVER);
        }

        draw::DrawTextClipped(
            ui,
            kModeLabels[static_cast<size_t>(i)],
            isActive ? (fmtBtn125_ ? fmtBtn125_ : ui.fontSmall) : ui.fontSmall,
            pillR,
            isActive ? Theme::VSS45_PILL_VOLT_APP_BG
                     : (isHover ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY),
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }
}

void RepairView::RenderRebootBanner(const UiResources& ui, const LayoutMetrics& m) const {
    if (!pendingRebootActive_) {
        return;
    }

    draw::FillRoundRect(ui, m.rebootBannerRect, kRebootBannerRadius, Theme::VSS45_REBOOT_BAR_BG);
    draw::DrawRoundRect(ui, m.rebootBannerRect, kRebootBannerRadius, Theme::VSS45_REBOOT_BAR_BORDER, 1.2f);

    const float cy = (m.rebootBannerRect.top + m.rebootBannerRect.bottom) * 0.5f;
    const D2D1_RECT_F shieldR = D2D1::RectF(
        m.rebootBannerRect.left + 12.0f, cy - 8.5f, m.rebootBannerRect.left + 29.0f, cy + 8.5f);
    icons::DrawShieldAlertMini(ui, shieldR, Theme::VSS45_REBOOT_BAR_BORDER);

    const D2D1_RECT_F msgR = D2D1::RectF(
        shieldR.right + 10.0f,
        m.rebootBannerRect.top,
        m.rebootCancelBtnRect.left - 12.0f,
        m.rebootBannerRect.bottom
    );
    const std::wstring rebootMsg =
        std::wstring(L"Đang chuẩn bị khởi động lại theo lệnh ") + kAppFullTitle + L"...";
    draw::DrawTextEllipsis(
        ui,
        rebootMsg,
        fmtBtn125_ ? fmtBtn125_ : ui.fontBody,
        msgR,
        Theme::VSS45_REBOOT_BAR_TXT,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    const bool cancelHov = (activeModal_ == ActiveModal::None && hover_.kind == HitKind::RebootCancelBtn);
    const bool cancelPress = (activeModal_ == ActiveModal::None && pressed_.kind == HitKind::RebootCancelBtn);
    const D2D1_COLOR_F btnBg = cancelPress
        ? Theme::DANGER_BTN_BG
        : (cancelHov ? Theme::DANGER_SOFT_BG : Theme::BG_CARD);
    const D2D1_COLOR_F btnBd = (cancelHov || cancelPress)
        ? Theme::DANGER_BTN_BORDER
        : Theme::VSS45_REBOOT_BAR_BORDER;
    const D2D1_COLOR_F btnFg = (cancelHov || cancelPress)
        ? Theme::DANGER_BTN_TEXT
        : Theme::VSS45_REBOOT_BAR_TXT;

    draw::FillRoundRect(ui, m.rebootCancelBtnRect, 8.0f, btnBg);
    draw::DrawRoundRect(ui, m.rebootCancelBtnRect, 8.0f, btnBd, 1.1f);

    const int displaySec = (pendingRebootSeconds_ > 0) ? pendingRebootSeconds_ : 10;
    const std::wstring cancelText = L"Hủy khởi động lại (" + std::to_wstring(displaySec) + L"s)";
    draw::DrawTextClipped(
        ui,
        cancelText,
        fmtBtn125_ ? fmtBtn125_ : ui.fontSmall,
        m.rebootCancelBtnRect,
        btnFg,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
}

void RepairView::RenderRestoreToolbar(const UiResources& ui, const LayoutMetrics& m) const {
    const bool modalOpen = (activeModal_ != ActiveModal::None);

    // 1. Left Search Box (w=240, h=36, r=10)
    const bool searchHover =
        !modalOpen && (hover_.kind == HitKind::TableSearchBox || hover_.kind == HitKind::TableSearchClear);
    const D2D1_COLOR_F searchBorder = tableSearchFocused_
        ? Theme::VSS45_RADIO_SEL_BORDER
        : (searchHover ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);

    draw::FillRoundRect(ui, m.tableSearchRect, kSearchRadius, Theme::BG_CARD);
    draw::DrawRoundRect(ui, m.tableSearchRect, kSearchRadius, searchBorder, tableSearchFocused_ ? 1.4f : 1.0f);

    const float cy = (m.tableSearchRect.top + m.tableSearchRect.bottom) * 0.5f;
    const D2D1_RECT_F glassR = D2D1::RectF(
        m.tableSearchRect.left + 11.0f, cy - 6.5f, m.tableSearchRect.left + 24.0f, cy + 6.5f);
    icons::DrawSearchGlass(ui, glassR, tableSearchFocused_ ? Theme::ACCENT_TEXT : Theme::TEXT_MUTED);

    const float textLeft = m.tableSearchRect.left + 32.0f;
    const float queryRight = tableSearchQuery_.empty()
        ? (m.tableSearchRect.right - 10.0f)
        : (m.tableSearchClearRect.left - 4.0f);
    const D2D1_RECT_F queryR = D2D1::RectF(textLeft, m.tableSearchRect.top, queryRight, m.tableSearchRect.bottom);

    if (tableSearchQuery_.empty()) {
        draw::DrawTextClipped(
            ui,
            L"Tìm kiếm",
            ui.fontSmall,
            queryR,
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        if (tableSearchFocused_ && !modalOpen) {
            draw::DrawLine(ui, textLeft + 1.0f, cy - 7.5f, textLeft + 1.0f, cy + 7.5f, Theme::ACCENT_PRIMARY, 1.4f);
        }
    } else {
        draw::DrawTextEllipsis(
            ui,
            tableSearchQuery_,
            ui.fontSmall,
            queryR,
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        if (tableSearchFocused_ && !modalOpen) {
            const float measuredW = draw::MeasureTextWidth(ui, tableSearchQuery_, ui.fontSmall, queryRight - textLeft);
            const float caretX = (std::min)(queryRight - 1.0f, textLeft + measuredW + 1.5f);
            draw::DrawLine(ui, caretX, cy - 7.5f, caretX, cy + 7.5f, Theme::ACCENT_PRIMARY, 1.4f);
        }

        const bool clearHov = (!modalOpen && hover_.kind == HitKind::TableSearchClear);
        const float cx = (m.tableSearchClearRect.left + m.tableSearchClearRect.right) * 0.5f;
        const float ccy = (m.tableSearchClearRect.top + m.tableSearchClearRect.bottom) * 0.5f;
        if (clearHov) {
            draw::FillCircle(ui, cx, ccy, 8.5f, Theme::BG_SURFACE_HOVER);
        }
        DrawCloseGlyph(ui, cx, ccy, clearHov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY);
    }

    // 2. Compact Refresh Points Icon Button (36x36, r=10)
    const bool refEnabled = !restoreBusy_;
    const bool refHov = (!modalOpen && refEnabled && hover_.kind == HitKind::RefreshPointsBtn);
    const bool refPress = (!modalOpen && refEnabled && pressed_.kind == HitKind::RefreshPointsBtn);
    draw::FillRoundRect(
        ui, m.refreshBtnRect, 10.0f,
        !refEnabled ? Theme::BG_SURFACE_SUBTLE
                    : (refPress ? Theme::ACCENT_SOFT_BG : (refHov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD)));
    draw::DrawRoundRect(
        ui, m.refreshBtnRect, 10.0f,
        (refHov || refPress) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT, 1.0f);
    const D2D1_RECT_F refIconR = D2D1::RectF(
        m.refreshBtnRect.left + 9.0f,
        m.refreshBtnRect.top + 9.0f,
        m.refreshBtnRect.right - 9.0f,
        m.refreshBtnRect.bottom - 9.0f
    );
    if (geoRefreshArrows_) {
        DrawNormalizedGeo(
            ui, geoRefreshArrows_, strokeRound_, refIconR,
            refEnabled ? (refHov ? Theme::VSS45_PILL_VOLT_APP_BG : Theme::TEXT_SECONDARY) : Theme::TEXT_MUTED,
            1.65f);
    }

    // 3. Secondary Quick Button: "Khôi phục Mạng & Wi-Fi" (Ice Pill)
    const bool netEnabled = (!restoreBusy_ && busyRepairId_.empty());
    const bool netHov = (!modalOpen && netEnabled && hover_.kind == HitKind::QuickNetWifiBtn);
    const bool netPress = (!modalOpen && netEnabled && pressed_.kind == HitKind::QuickNetWifiBtn);
    if (!netEnabled) {
        draw::FillRoundRect(ui, m.quickNetWifiBtnRect, 10.0f, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, m.quickNetWifiBtnRect, 10.0f, Theme::BORDER_DEFAULT, 1.0f);
    } else if (netPress) {
        draw::FillRoundRect(ui, m.quickNetWifiBtnRect, 10.0f, Theme::TURBO_PURGE_ICE_PRESSED_BG);
        draw::DrawRoundRect(ui, m.quickNetWifiBtnRect, 10.0f, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.15f);
    } else if (netHov) {
        FillRoundRectVertCached(
            ui, brBtnIceHover_, m.quickNetWifiBtnRect, 10.0f, Theme::TURBO_PURGE_ICE_HOVER_TOP);
        draw::DrawRoundRect(ui, m.quickNetWifiBtnRect, 10.0f, Theme::TURBO_PURGE_ICE_HOVER_BORDER, 1.15f);
    } else {
        FillRoundRectVertCached(ui, brBtnIce_, m.quickNetWifiBtnRect, 10.0f, Theme::TURBO_PURGE_ICE_TOP);
        draw::DrawRoundRect(ui, m.quickNetWifiBtnRect, 10.0f, Theme::TURBO_PURGE_ICE_BORDER, 1.1f);
    }

    const D2D1_COLOR_F netFg = !netEnabled
        ? Theme::TEXT_MUTED
        : (netHov || netPress ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT);
    const float ncy = (m.quickNetWifiBtnRect.top + m.quickNetWifiBtnRect.bottom) * 0.5f;
    const D2D1_RECT_F netIconR = D2D1::RectF(
        m.quickNetWifiBtnRect.left + 11.0f, ncy - 7.0f, m.quickNetWifiBtnRect.left + 25.0f, ncy + 7.0f);
    icons::DrawTweakIcon(ui, IconType::Globe, netIconR, netFg, 1.5f);
    const D2D1_RECT_F netTextR = D2D1::RectF(
        netIconR.right + 5.0f, m.quickNetWifiBtnRect.top, m.quickNetWifiBtnRect.right - 8.0f, m.quickNetWifiBtnRect.bottom);
    draw::DrawTextClipped(
        ui,
        L"Khôi phục Mạng & Wi-Fi",
        fmtBtn125_ ? fmtBtn125_ : ui.fontSmall,
        netTextR,
        netFg,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // 4. Secondary Button: "Xóa đã chọn" (enabled ONLY when >= 1 non-baseline checked)
    const size_t selCount = CountSelectedDeletablePoints();
    const bool delEnabled = (!restoreBusy_ && selCount > 0u);
    const bool delHov = (!modalOpen && delEnabled && hover_.kind == HitKind::DeleteSelectedBtn);
    const bool delPress = (!modalOpen && delEnabled && pressed_.kind == HitKind::DeleteSelectedBtn);

    D2D1_COLOR_F delBg = Theme::BG_SURFACE_SUBTLE;
    D2D1_COLOR_F delBd = Theme::BORDER_DEFAULT;
    D2D1_COLOR_F delFg = Theme::TEXT_MUTED;
    if (delEnabled) {
        if (delPress) {
            delBg = Theme::DANGER_BTN_BG;
            delBd = Theme::DANGER_BTN_BORDER;
            delFg = Theme::DANGER_BTN_TEXT;
        } else if (delHov) {
            delBg = Theme::DANGER_SOFT_BG;
            delBd = Theme::DANGER_SOFT_BORDER;
            delFg = Theme::DANGER_TEXT;
        } else {
            delBg = Theme::BG_CARD;
            delBd = Theme::BORDER_ACTIVE;
            delFg = Theme::TEXT_PRIMARY;
        }
    }
    draw::FillRoundRect(ui, m.deleteSelectedBtnRect, 10.0f, delBg);
    draw::DrawRoundRect(ui, m.deleteSelectedBtnRect, 10.0f, delBd, 1.0f);

    const std::wstring delLabel = (selCount > 0u)
        ? (L"Xóa đã chọn (" + std::to_wstring(selCount) + L")")
        : L"Xóa đã chọn";
    draw::DrawTextClipped(
        ui,
        delLabel,
        fmtBtn125_ ? fmtBtn125_ : ui.fontSmall,
        m.deleteSelectedBtnRect,
        delFg,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // 5. Primary Button: "+ Tạo khôi phục" (VSS45_BTN_PRIMARY_TOP -> BOT)
    const bool createEnabled = !restoreBusy_;
    const bool createHov = (!modalOpen && createEnabled && hover_.kind == HitKind::CreateBackupBtn);
    const bool createPress = (!modalOpen && createEnabled && pressed_.kind == HitKind::CreateBackupBtn);

    if (!createEnabled) {
        draw::FillRoundRect(ui, m.createBackupBtnRect, 10.0f, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, m.createBackupBtnRect, 10.0f, Theme::BORDER_DEFAULT, 1.0f);
    } else if (createHov || createPress) {
        FillRoundRectVertCached(
            ui, brPrimary45Hover_, m.createBackupBtnRect, 10.0f, Theme::VSS45_BTN_PRIMARY_HOV_TOP);
        draw::DrawLine(
            ui,
            m.createBackupBtnRect.left + 10.0f,
            m.createBackupBtnRect.top + 1.0f,
            m.createBackupBtnRect.right - 10.0f,
            m.createBackupBtnRect.top + 1.0f,
            Theme::TURBO_BTN_TOP_SHEEN,
            1.0f
        );
    } else {
        FillRoundRectVertCached(
            ui, brPrimary45_, m.createBackupBtnRect, 10.0f, Theme::VSS45_BTN_PRIMARY_TOP);
        draw::DrawLine(
            ui,
            m.createBackupBtnRect.left + 10.0f,
            m.createBackupBtnRect.top + 1.0f,
            m.createBackupBtnRect.right - 10.0f,
            m.createBackupBtnRect.top + 1.0f,
            Theme::TURBO_BTN_TOP_SHEEN,
            1.0f
        );
    }

    draw::DrawTextClipped(
        ui,
        L"+ Tạo khôi phục",
        fmtBtn125_ ? fmtBtn125_ : ui.fontSmall,
        m.createBackupBtnRect,
        createEnabled ? Theme::VSS45_PILL_TEXT : Theme::TEXT_MUTED,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
}

void RepairView::RenderBackupTable(const UiResources& ui, const LayoutMetrics& m) const {
    const bool modalOpen = (activeModal_ != ActiveModal::None);

    // Card surface + soft elevation
    DrawCardElevationShadow(ui, m.tableCardRect, kCardRadius);
    FillRoundRectVertCached(ui, brCardBg_, m.tableCardRect, kCardRadius, Theme::BG_CARD);
    draw::DrawRoundRect(ui, m.tableCardRect, kCardRadius, Theme::BORDER_DEFAULT, 1.0f);
    draw::DrawLine(
        ui,
        m.tableCardRect.left + kCardRadius,
        m.tableCardRect.top + 1.0f,
        m.tableCardRect.right - kCardRadius,
        m.tableCardRect.top + 1.0f,
        Theme::TURBO_CARD_TOP_HIGHLIGHT,
        1.0f
    );

    // Table Header Bar (40px, BG_SURFACE_SUBTLE clipped cleanly to top inner radius — ZERO PushLayer)
    const D2D1_RECT_F hdrClip = D2D1::RectF(
        m.tableCardRect.left + 1.0f,
        m.tableCardRect.top + 1.0f,
        m.tableCardRect.right - 1.0f,
        m.tableHeaderRect.bottom
    );
    ui.rt->PushAxisAlignedClip(hdrClip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    const D2D1_RECT_F hdrExtended = D2D1::RectF(
        hdrClip.left, hdrClip.top, hdrClip.right, hdrClip.bottom + kCardRadius);
    draw::FillRoundRect(ui, hdrExtended, kCardRadius - 1.0f, Theme::BG_SURFACE_SUBTLE);
    ui.rt->PopAxisAlignedClip();

    draw::DrawLine(
        ui,
        m.tableCardRect.left + 1.0f,
        m.tableHeaderRect.bottom,
        m.tableCardRect.right - 1.0f,
        m.tableHeaderRect.bottom,
        Theme::ROW_DIVIDER,
        1.0f
    );

    // Master Checkbox state across visible non-baseline rows
    size_t visibleDeletable = 0u;
    size_t visibleSelected = 0u;
    for (size_t idx : filteredHybridIndices_) {
        if (idx < hybridPoints_.size() && !hybridPoints_[idx].isFactoryBaseline) {
            ++visibleDeletable;
            if (selectedPointKeys_.find(PointSelectionKey(hybridPoints_[idx])) != selectedPointKeys_.end()) {
                ++visibleSelected;
            }
        }
    }
    const int masterState = (visibleDeletable == 0u || visibleSelected == 0u)
        ? 0
        : (visibleSelected == visibleDeletable ? 1 : 2);
    const bool masterHover =
        (!modalOpen && !restoreBusy_ && visibleDeletable > 0u && hover_.kind == HitKind::TableMasterCheck);
    DrawCheckboxControl(
        ui,
        m.tableMasterCheckRect,
        masterState,
        masterHover,
        (!restoreBusy_ && visibleDeletable > 0u),
        strokeRound_
    );

    // Column Header Titles
    IDWriteTextFormat* headFmt = fmtTableHead12_ ? fmtTableHead12_ : ui.fontSmall;
    draw::DrawTextClipped(
        ui,
        L"Tên bản sao lưu",
        headFmt,
        D2D1::RectF(m.colCheckRight + 6.0f, m.tableHeaderRect.top, m.colNameRight - 8.0f, m.tableHeaderRect.bottom),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
    draw::DrawTextClipped(
        ui,
        L"Thời gian tạo",
        headFmt,
        D2D1::RectF(m.colNameRight + 6.0f, m.tableHeaderRect.top, m.colDateRight - 8.0f, m.tableHeaderRect.bottom),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
    draw::DrawTextClipped(
        ui,
        L"Loại bảo vệ",
        headFmt,
        D2D1::RectF(m.colDateRight, m.tableHeaderRect.top, m.colKindRight, m.tableHeaderRect.bottom),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
    draw::DrawTextClipped(
        ui,
        L"Thao tác",
        headFmt,
        D2D1::RectF(m.colKindRight, m.tableHeaderRect.top, m.colActionRight, m.tableHeaderRect.bottom),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // Clipped Scrollable Table Body (ALIASED + ScopedScrollTextMode + integer pixel-snapped scroll)
    const float snappedTableY = tableScroll_.SnappedY(ui.dpiScale);
    const float tableDy = tableScroll_.CurrentY() - snappedTableY;
    ui.rt->PushAxisAlignedClip(m.tableBodyViewport, D2D1_ANTIALIAS_MODE_ALIASED);
    {
        draw::ScopedScrollTextMode scrollMode(ui, tableScroll_.IsAnimating());
        const UiResources scrollUi = scrollMode.MakeUi(ui);

        // Inline live progress strip when creating/deleting/refreshing outside modals (viewport-culled)
        if (restoreBusy_ && activeModal_ == ActiveModal::None) {
            const D2D1_RECT_F busyR = D2D1::RectF(
                m.tableBodyViewport.left + 14.0f,
                m.tableBodyViewport.top + 8.0f - snappedTableY,
                m.tableBodyViewport.right - 14.0f,
                m.tableBodyViewport.top + 8.0f + kTableBusyBannerH - 6.0f - snappedTableY
            );
            if (busyR.bottom >= m.tableBodyViewport.top - 2.0f && busyR.top <= m.tableBodyViewport.bottom + 2.0f) {
                draw::FillRoundRect(scrollUi, busyR, 10.0f, Theme::VSS45_RADIO_SEL_BG);
                draw::DrawRoundRect(scrollUi, busyR, 10.0f, Theme::HEADER_PILL_BORDER, 1.0f);

                const int pct = (std::clamp)(restoreProgress_.percent, 0, 100);
                const std::wstring_view label = restoreProgress_.stepLabel.empty()
                    ? std::wstring_view(L"Đang xử lý điểm khôi phục Sora + Windows VSS...")
                    : std::wstring_view(restoreProgress_.stepLabel);
                const std::wstring pctStr = std::to_wstring(pct) + L"%";

                draw::DrawTextEllipsis(
                    scrollUi,
                    label,
                    fmtBtn125_ ? fmtBtn125_ : scrollUi.fontSmall,
                    D2D1::RectF(busyR.left + 14.0f, busyR.top + 6.0f, busyR.right - 68.0f, busyR.top + 24.0f),
                    Theme::VSS45_REBOOT_BAR_TXT,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
                draw::DrawTextClipped(
                    scrollUi,
                    pctStr,
                    fmtBtn125_ ? fmtBtn125_ : scrollUi.fontSmall,
                    D2D1::RectF(busyR.right - 64.0f, busyR.top + 6.0f, busyR.right - 14.0f, busyR.top + 24.0f),
                    Theme::VSS45_PILL_VOLT_APP_BG,
                    DWRITE_TEXT_ALIGNMENT_TRAILING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );

                const D2D1_RECT_F trackR = D2D1::RectF(
                    busyR.left + 14.0f, busyR.bottom - 13.0f, busyR.right - 14.0f, busyR.bottom - 6.0f);
                draw::FillRoundRect(scrollUi, trackR, 3.5f, Theme::ST32_PROG_TRACK);
                const float fillW = (trackR.right - trackR.left) * (static_cast<float>(pct) / 100.0f);
                if (fillW > 2.0f) {
                    const D2D1_RECT_F fillR = D2D1::RectF(
                        trackR.left, trackR.top, (std::min)(trackR.right, trackR.left + fillW), trackR.bottom);
                    FillRoundRectVertCached(scrollUi, brPrimary45_, fillR, 3.5f, Theme::VSS45_BTN_PRIMARY_TOP);
                }
            }
        }

        if (filteredHybridIndices_.empty()) {
            if (!restoreBusy_) {
                const float bodyCy = (m.tableBodyViewport.top + m.tableBodyViewport.bottom) * 0.5f;
                const float bodyCx = (m.tableBodyViewport.left + m.tableBodyViewport.right) * 0.5f;
                const D2D1_RECT_F iconR = D2D1::RectF(bodyCx - 16.0f, bodyCy - 46.0f, bodyCx + 16.0f, bodyCy - 14.0f);
                if (hybridPoints_.empty()) {
                    icons::DrawShieldCheckMini(scrollUi, iconR, Theme::ACCENT_PRIMARY);
                } else {
                    icons::DrawSearchGlass(scrollUi, iconR, Theme::TEXT_MUTED);
                }

                const std::wstring_view emptyTitle = hybridPoints_.empty()
                    ? L"Chưa có điểm khôi phục nào được lưu"
                    : L"Không tìm thấy điểm khôi phục phù hợp";
                const std::wstring_view emptySub = hybridPoints_.empty()
                    ? L"Nhấn \"+ Tạo khôi phục\" để tạo bản sao lưu Sora + Windows VSS bảo vệ 8 phân hệ."
                    : L"Thử xóa từ khóa tìm kiếm để xem toàn bộ danh sách điểm khôi phục.";

                draw::DrawTextEllipsis(
                    scrollUi,
                    emptyTitle,
                    scrollUi.fontCardTitle,
                    D2D1::RectF(m.tableBodyViewport.left + 24.0f, bodyCy - 6.0f,
                                m.tableBodyViewport.right - 24.0f, bodyCy + 18.0f),
                    Theme::TEXT_PRIMARY,
                    DWRITE_TEXT_ALIGNMENT_CENTER,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
                draw::DrawTextEllipsis(
                    scrollUi,
                    emptySub,
                    scrollUi.fontSmall,
                    D2D1::RectF(m.tableBodyViewport.left + 24.0f, bodyCy + 20.0f,
                                m.tableBodyViewport.right - 24.0f, bodyCy + 42.0f),
                    Theme::TEXT_SECONDARY,
                    DWRITE_TEXT_ALIGNMENT_CENTER,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
            }
        } else {
            // Render Visible Backup Rows (viewport-culled)
            for (size_t i = 0; i < filteredHybridIndices_.size(); ++i) {
                D2D1_RECT_F rowR = ComputeTableRowRect(m, i);
                rowR.top += tableDy;
                rowR.bottom += tableDy;
                if (rowR.bottom < m.tableBodyViewport.top - 2.0f || rowR.top > m.tableBodyViewport.bottom + 2.0f) {
                    continue;
                }

                const size_t ptIdx = filteredHybridIndices_[i];
                if (ptIdx >= hybridPoints_.size()) {
                    continue;
                }
                const HybridRestorePoint& pt = hybridPoints_[ptIdx];
                const bool isBaseline = pt.isFactoryBaseline;
                const bool isChecked = !isBaseline &&
                    (selectedPointKeys_.find(PointSelectionKey(pt)) != selectedPointKeys_.end());
                const bool isRowBtnHover =
                    (!modalOpen && !restoreBusy_ && hover_.kind == HitKind::TableRowRestoreBtn &&
                     hover_.index == static_cast<int>(i));
                const bool isRowBtnPress =
                    (!modalOpen && !restoreBusy_ && pressed_.kind == HitKind::TableRowRestoreBtn &&
                     pressed_.index == static_cast<int>(i));
                const bool isRowChkHover =
                    (!modalOpen && !restoreBusy_ && !isBaseline && hover_.kind == HitKind::TableRowCheck &&
                     hover_.index == static_cast<int>(i));
                const bool isRowHovered = isRowBtnHover || isRowChkHover;

                if (isChecked) {
                    draw::FillRoundRect(scrollUi, rowR, 0.0f, Theme::VSS45_RADIO_SEL_BG);
                } else if (isRowHovered) {
                    draw::FillRoundRect(scrollUi, rowR, 0.0f, Theme::ROW_HOVER);
                }

                // Row separator line
                if (i + 1u < filteredHybridIndices_.size()) {
                    draw::DrawLine(
                        scrollUi,
                        rowR.left + 12.0f,
                        rowR.bottom - 0.5f,
                        rowR.right - 12.0f,
                        rowR.bottom - 0.5f,
                        Theme::ROW_DIVIDER,
                        1.0f
                    );
                }

                const float rowCy = (rowR.top + rowR.bottom) * 0.5f;

                // Col 1: Checkbox (or lock icon for immutable Factory Baseline)
                const D2D1_RECT_F chkR = ComputeTableRowCheckRect(m, rowR);
                if (isBaseline) {
                    const D2D1_RECT_F lockR = D2D1::RectF(
                        chkR.left + 1.0f, chkR.top + 1.0f, chkR.right - 1.0f, chkR.bottom - 1.0f);
                    icons::DrawLockMini(scrollUi, lockR, Theme::TEXT_MUTED);
                } else {
                    DrawCheckboxControl(scrollUi, chkR, isChecked ? 1 : 0, isRowChkHover, !restoreBusy_, strokeRound_);
                }

                // Col 2: Tên bản sao lưu + optional "Mốc gốc" badge
                float nameRight = m.colNameRight - 10.0f;
                if (isBaseline && (m.colNameRight - m.colCheckRight) > 150.0f) {
                    constexpr float kBaseBadgeW = 62.0f;
                    constexpr float kBaseBadgeH = 20.0f;
                    const D2D1_RECT_F baseR = D2D1::RectF(
                        m.colNameRight - 10.0f - kBaseBadgeW,
                        rowCy - kBaseBadgeH * 0.5f,
                        m.colNameRight - 10.0f,
                        rowCy + kBaseBadgeH * 0.5f
                    );
                    draw::FillRoundRect(scrollUi, baseR, 6.0f, Theme::VSS45_BADGE_BASELINE_BG);
                    draw::DrawTextClipped(
                        scrollUi,
                        L"Mốc gốc",
                        fmtPill11Bold_ ? fmtPill11Bold_ : scrollUi.fontBadge,
                        baseR,
                        Theme::VSS45_BADGE_BASELINE_TXT,
                        DWRITE_TEXT_ALIGNMENT_CENTER,
                        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                    );
                    nameRight = baseR.left - 8.0f;
                }
                const D2D1_RECT_F nameR = D2D1::RectF(m.colCheckRight + 6.0f, rowR.top, nameRight, rowR.bottom);
                const std::wstring_view rowNameView = pt.name.empty()
                    ? std::wstring_view(L"Điểm khôi phục hệ thống")
                    : std::wstring_view(pt.name);
                draw::DrawTextClipped(
                    scrollUi,
                    rowNameView,
                    fmtCardTitle135_ ? fmtCardTitle135_ : scrollUi.fontCardTitle,
                    nameR,
                    Theme::TEXT_PRIMARY,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );

                // Col 3: Thời gian tạo (dd/MM/yyyy HH:mm)
                const D2D1_RECT_F dateR = D2D1::RectF(m.colNameRight + 6.0f, rowR.top, m.colDateRight - 8.0f, rowR.bottom);
                const std::wstring_view dateView = pt.createdFormatted.empty()
                    ? std::wstring_view(L"—")
                    : std::wstring_view(pt.createdFormatted);
                draw::DrawTextEllipsis(
                    scrollUi,
                    dateView,
                    scrollUi.fontSmall,
                    dateR,
                    Theme::TEXT_SECONDARY,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );

                // Col 4: Loại bảo vệ (centered crisp pill r=8, bold white text)
                const float kindCx = (m.colDateRight + m.colKindRight) * 0.5f;
                const D2D1_RECT_F pillR = D2D1::RectF(
                    kindCx - kKindPillW * 0.5f,
                    rowCy - kKindPillH * 0.5f,
                    kindCx + kKindPillW * 0.5f,
                    rowCy + kKindPillH * 0.5f
                );
                draw::FillRoundRect(scrollUi, pillR, kKindPillRadius, ProtectionPillBg(pt.protection));
                draw::DrawTextClipped(
                    scrollUi,
                    ProtectionLabel(pt.protection),
                    fmtPill11Bold_ ? fmtPill11Bold_ : scrollUi.fontBadge,
                    pillR,
                    Theme::VSS45_PILL_TEXT,
                    DWRITE_TEXT_ALIGNMENT_CENTER,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );

                // Col 5: Thao tác ("Khôi phục" button r=8)
                const D2D1_RECT_F btnR = ComputeTableRowRestoreBtnRect(m, rowR);
                D2D1_COLOR_F btnBg = Theme::VSS45_BTN_RESTORE_BG;
                D2D1_COLOR_F btnBd = Theme::VSS45_BTN_RESTORE_BORDER;
                D2D1_COLOR_F btnFg = Theme::VSS45_BTN_RESTORE_TXT;

                if (restoreBusy_) {
                    btnBg = Theme::BG_SURFACE_SUBTLE;
                    btnBd = Theme::BORDER_DEFAULT;
                    btnFg = Theme::TEXT_MUTED;
                } else if (isRowBtnHover || isRowBtnPress) {
                    btnBg = Theme::VSS45_BTN_RESTORE_HOV_BG;
                    btnBd = Theme::VSS45_BTN_RESTORE_HOV_BG;
                    btnFg = Theme::VSS45_PILL_TEXT;
                }

                draw::FillRoundRect(scrollUi, btnR, kRowRestoreBtnRadius, btnBg);
                draw::DrawRoundRect(scrollUi, btnR, kRowRestoreBtnRadius, btnBd, 1.0f);
                draw::DrawTextClipped(
                    scrollUi,
                    L"Khôi phục",
                    fmtBtn125_ ? fmtBtn125_ : scrollUi.fontSmall,
                    btnR,
                    btnFg,
                    DWRITE_TEXT_ALIGNMENT_CENTER,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
            }
        }
    }

    ui.rt->PopAxisAlignedClip();
}

void RepairView::RenderTableBottomFade(const UiResources& ui, const LayoutMetrics& m) const {
    if (!ui.rt || !brBottomFade_ || m.tableMaxScroll <= 0.5f) {
        return;
    }
    const float remaining = m.tableMaxScroll - tableScroll_.SnappedY(ui.dpiScale);
    if (remaining <= 1.0f) {
        return;
    }
    const float fadeStrength = (std::clamp)(remaining / 22.0f, 0.0f, 1.0f);
    const float alphaScale = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f) * fadeStrength * 0.72f;
    if (alphaScale <= 0.005f) {
        return;
    }

    const D2D1_RECT_F fadeRect = D2D1::RectF(
        m.tableBodyViewport.left + 8.0f,
        (std::max)(m.tableBodyViewport.top, m.tableBodyViewport.bottom - kBottomFadeHeight),
        m.tableBodyViewport.right - 2.0f,
        m.tableBodyViewport.bottom - 1.0f
    );
    brBottomFade_->SetStartPoint(D2D1::Point2F(fadeRect.left, fadeRect.top));
    brBottomFade_->SetEndPoint(D2D1::Point2F(fadeRect.left, fadeRect.bottom));
    brBottomFade_->SetOpacity(alphaScale);
    ui.rt->FillRectangle(fadeRect, brBottomFade_);
}

void RepairView::RenderTableScrollbar(const UiResources& ui, const LayoutMetrics& m) const {
    if (m.tableMaxScroll <= 0.5f) {
        return;
    }
    const bool expanded = draggingTableScrollbar_ ||
        (activeModal_ == ActiveModal::None && hover_.kind == HitKind::TableScrollbarThumb);
    const float barW = expanded ? kScrollbarWidthHover : kScrollbarWidth;
    const D2D1_RECT_F thumbR = D2D1::RectF(
        m.tableScrollThumbRect.right - barW,
        m.tableScrollThumbRect.top,
        m.tableScrollThumbRect.right,
        m.tableScrollThumbRect.bottom
    );
    const D2D1_COLOR_F thumbCol = draggingTableScrollbar_
        ? Theme::SCROLL_THUMB_DRAG
        : (expanded ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
    draw::FillRoundRect(ui, thumbR, barW * 0.5f, thumbCol);
}

void RepairView::RenderFilterPillsAndSearch(const UiResources& ui, const LayoutMetrics& m) const {
    const bool modalOpen = (activeModal_ != ActiveModal::None);

    for (int i = 0; i < kFilterCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& r = m.filterPillRects[idx];
        const bool isActive = (activeCategory_ == kFilterTabs[idx].category);
        const bool isHover = (!modalOpen && !isActive && hover_.kind == HitKind::FilterPill && hover_.index == i);

        D2D1_COLOR_F bg = Theme::BG_CARD;
        D2D1_COLOR_F bd = Theme::BORDER_DEFAULT;
        D2D1_COLOR_F fg = Theme::TEXT_SECONDARY;

        if (isActive) {
            bg = Theme::HEADER_PILL_BG;
            bd = Theme::HEADER_PILL_BORDER;
            fg = Theme::HEADER_PILL_TEXT;
        } else if (isHover) {
            bg = Theme::BG_SURFACE_HOVER;
            bd = Theme::BORDER_ACTIVE;
            fg = Theme::TEXT_PRIMARY;
        }

        draw::FillRoundRect(ui, r, kFilterPillRadius, bg);
        draw::DrawRoundRect(ui, r, kFilterPillRadius, bd, 1.0f);
        draw::DrawTextClipped(
            ui,
            kFilterTabs[idx].label,
            isActive ? (fmtBtn125_ ? fmtBtn125_ : ui.fontSmall) : ui.fontSmall,
            r,
            fg,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // Mode 1 Search Input Box (right-aligned on filter row)
    const bool searchHover =
        !modalOpen && (hover_.kind == HitKind::SearchBox || hover_.kind == HitKind::SearchClear);
    const D2D1_COLOR_F searchBorder = searchFocused_
        ? Theme::ACCENT_PRIMARY
        : (searchHover ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);

    draw::FillRoundRect(ui, m.searchRect, kSearchRadius, Theme::BG_CARD);
    draw::DrawRoundRect(ui, m.searchRect, kSearchRadius, searchBorder, searchFocused_ ? 1.35f : 1.0f);

    const float cy = (m.searchRect.top + m.searchRect.bottom) * 0.5f;
    const D2D1_RECT_F glassR = D2D1::RectF(
        m.searchRect.left + 11.0f, cy - 6.5f, m.searchRect.left + 24.0f, cy + 6.5f);
    icons::DrawSearchGlass(ui, glassR, searchFocused_ ? Theme::ACCENT_TEXT : Theme::TEXT_MUTED);

    const float textLeft = m.searchRect.left + 31.0f;
    const float queryRight = searchQuery_.empty()
        ? (m.searchRect.right - 10.0f)
        : (m.searchClearRect.left - 4.0f);
    const D2D1_RECT_F queryR = D2D1::RectF(textLeft, m.searchRect.top, queryRight, m.searchRect.bottom);

    if (searchQuery_.empty()) {
        draw::DrawTextClipped(
            ui,
            L"Tìm kiếm sửa lỗi...",
            ui.fontSmall,
            queryR,
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        if (searchFocused_ && !modalOpen) {
            draw::DrawLine(ui, textLeft + 1.0f, cy - 7.5f, textLeft + 1.0f, cy + 7.5f, Theme::ACCENT_PRIMARY, 1.4f);
        }
    } else {
        draw::DrawTextEllipsis(
            ui,
            searchQuery_,
            ui.fontSmall,
            queryR,
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        if (searchFocused_ && !modalOpen) {
            const float measuredW = draw::MeasureTextWidth(ui, searchQuery_, ui.fontSmall, queryRight - textLeft);
            const float caretX = (std::min)(queryRight - 1.0f, textLeft + measuredW + 1.5f);
            draw::DrawLine(ui, caretX, cy - 7.5f, caretX, cy + 7.5f, Theme::ACCENT_PRIMARY, 1.4f);
        }

        const bool clearHov = (!modalOpen && hover_.kind == HitKind::SearchClear);
        const float cx = (m.searchClearRect.left + m.searchClearRect.right) * 0.5f;
        const float ccy = (m.searchClearRect.top + m.searchClearRect.bottom) * 0.5f;
        if (clearHov) {
            draw::FillCircle(ui, cx, ccy, 8.5f, Theme::BG_SURFACE_HOVER);
        }
        DrawCloseGlyph(ui, cx, ccy, clearHov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY);
    }
}

void RepairView::RenderCardIcon(const UiResources& ui,
                                const RepairItemDef& item,
                                const D2D1_RECT_F& iconInnerR,
                                const D2D1_COLOR_F& color) const noexcept {
    switch (item.category) {
    case RepairCategory::Network:
        icons::DrawTweakIcon(ui, IconType::Globe, iconInnerR, color, 1.6f);
        break;
    case RepairCategory::SystemUi:
        if (geoLayout4Sq_) {
            DrawNormalizedGeo(ui, geoLayout4Sq_, strokeRound_, iconInnerR, color, 1.6f);
        } else {
            icons::DrawTweakIcon(ui, IconType::Layout, iconInnerR, color, 1.6f);
        }
        break;
    case RepairCategory::ServicesUpdate:
        if (item.id == "repair_firewall") {
            icons::DrawShieldCheckMini(ui, iconInnerR, color);
        } else if (geoRefreshArrows_) {
            DrawNormalizedGeo(ui, geoRefreshArrows_, strokeRound_, iconInnerR, color, 1.6f);
        } else {
            icons::DrawShieldCheckMini(ui, iconInnerR, color);
        }
        break;
    case RepairCategory::DevicesUtils:
    default:
        if (geoGear_) {
            DrawNormalizedGeo(ui, geoGear_, strokeRound_, iconInnerR, color, 1.6f);
        } else {
            icons::DrawTweakIcon(ui, IconType::Sliders, iconInnerR, color, 1.6f);
        }
        break;
    }
}

void RepairView::RenderCards(const UiResources& ui, const LayoutMetrics& m) const {
    const auto& catalog = SystemRepairer::GetCatalog();
    const bool modalOpen = (activeModal_ != ActiveModal::None);
    const float snappedY = scroll_.SnappedY(ui.dpiScale);
    const float dy = scroll_.CurrentY() - snappedY;

    ui.rt->PushAxisAlignedClip(m.gridViewport, D2D1_ANTIALIAS_MODE_ALIASED);
    {
        draw::ScopedScrollTextMode scrollMode(ui, scroll_.IsAnimating());
        const UiResources scrollUi = scrollMode.MakeUi(ui);

        if (m.cards.empty()) {
            const D2D1_RECT_F emptyR = D2D1::RectF(
                m.gridViewport.left,
                m.gridViewport.top + 12.0f,
                m.gridViewport.right,
                m.gridViewport.top + 108.0f
            );
            DrawCardElevationShadow(scrollUi, emptyR, kCardRadius);
            FillRoundRectVertCached(scrollUi, brCardBg_, emptyR, kCardRadius, Theme::BG_CARD);
            draw::DrawRoundRect(scrollUi, emptyR, kCardRadius, Theme::TURBO_CARD20_BORDER, 1.0f);

            draw::DrawTextEllipsis(
                scrollUi,
                L"Không tìm thấy mục sửa lỗi phù hợp với từ khóa hiện tại.",
                scrollUi.fontCardTitle,
                D2D1::RectF(emptyR.left + 20.0f, emptyR.top + 22.0f, emptyR.right - 20.0f, emptyR.top + 48.0f),
                Theme::TITLE_GENZ,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
            const std::wstring emptySub =
                L"Thử xóa từ khóa tìm kiếm hoặc chọn lại danh mục \"Tất cả\" để xem đủ " +
                std::to_wstring(catalog.size()) + L" công cụ sửa lỗi.";
            draw::DrawTextEllipsis(
                scrollUi,
                emptySub,
                scrollUi.fontSmall,
                D2D1::RectF(emptyR.left + 20.0f, emptyR.top + 50.0f, emptyR.right - 20.0f, emptyR.top + 76.0f),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        } else {
            // 1. Group Headings (when viewing All with empty search)
            for (const auto& sec : m.sectionHeaders) {
                const float top = m.gridViewport.top + sec.contentY - snappedY;
                const float bottom = top + kSectionHeaderH;
                if (bottom < m.gridViewport.top || top > m.gridViewport.bottom) {
                    continue;
                }
                const D2D1_RECT_F secR = D2D1::RectF(m.gridViewport.left + 2.0f, top, m.gridViewport.right, bottom);
                draw::DrawTextClipped(
                    scrollUi,
                    CategoryLabel(sec.category),
                    fmtGroup14_ ? fmtGroup14_ : scrollUi.fontHeading,
                    secR,
                    Theme::TITLE_GENZ,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
            }

            // 2. Repair Cards (all 16+ SystemRepairer tools intact, viewport-culled)
            const bool anyBusy = !busyRepairId_.empty();
            for (size_t i = 0; i < m.cards.size(); ++i) {
                const CardSlot& slot = m.cards[i];
                D2D1_RECT_F cardR = ComputeCardScreenRect(m, slot);
                cardR.top += dy;
                cardR.bottom += dy;
                if (cardR.bottom < m.gridViewport.top - 4.0f || cardR.top > m.gridViewport.bottom + 4.0f) {
                    continue;
                }

                const RepairItemDef& item = catalog[slot.catalogIndex];
                const bool isFeaturedWifi = (item.id == "net_wifi_full_restore");
                const bool isThisBusy = (anyBusy && busyRepairId_ == item.id);
                const bool isOtherBusy = (anyBusy && !isThisBusy);
                const bool isBtnHover =
                    (!modalOpen && !anyBusy && hover_.kind == HitKind::CardFixBtn &&
                     hover_.index == static_cast<int>(i));
                const bool isBtnPress =
                    (!modalOpen && !anyBusy && pressed_.kind == HitKind::CardFixBtn &&
                     pressed_.index == static_cast<int>(i));
                const bool isCardHover =
                    !modalOpen &&
                    (hover_.kind == HitKind::CardBody || hover_.kind == HitKind::CardFixBtn) &&
                    hover_.index == static_cast<int>(i);

                DrawCardElevationShadow(scrollUi, cardR, kCardRadius);
                if (isCardHover || isThisBusy) {
                    draw::FillRoundRect(scrollUi, cardR, kCardRadius, Theme::TURBO_FEAT_HOVER_BG);
                } else if (isFeaturedWifi) {
                    draw::FillRoundRect(scrollUi, cardR, kCardRadius, Theme::HEADER_PILL_BG);
                } else {
                    FillRoundRectVertCached(scrollUi, brCardBg_, cardR, kCardRadius, Theme::BG_CARD);
                }
                const D2D1_COLOR_F cardBorder = (isCardHover || isThisBusy)
                    ? Theme::TURBO_CARD20_HOVER_BORDER
                    : (isFeaturedWifi ? Theme::HEADER_PILL_BORDER : Theme::TURBO_CARD20_BORDER);
                draw::DrawRoundRect(scrollUi, cardR, kCardRadius, cardBorder, isFeaturedWifi ? 1.25f : 1.0f);
                draw::DrawLine(
                    scrollUi,
                    cardR.left + kCardRadius,
                    cardR.top + 1.0f,
                    cardR.right - kCardRadius,
                    cardR.top + 1.0f,
                    Theme::TURBO_CARD_TOP_HIGHLIGHT,
                    1.0f
                );

                const float cy = (cardR.top + cardR.bottom) * 0.5f;
                const D2D1_RECT_F iconBoxR = D2D1::RectF(
                    cardR.left + 14.0f,
                    cy - kIconBoxSize * 0.5f,
                    cardR.left + 14.0f + kIconBoxSize,
                    cy + kIconBoxSize * 0.5f
                );
                draw::FillRoundRect(
                    scrollUi,
                    iconBoxR,
                    kIconBoxRadius,
                    isFeaturedWifi ? Theme::ACCENT_SOFT_BG : Theme::TURBO_FEAT_ICON_BG);
                draw::DrawRoundRect(
                    scrollUi,
                    iconBoxR,
                    kIconBoxRadius,
                    isFeaturedWifi ? Theme::HEADER_PILL_BORDER : Theme::BORDER_DEFAULT,
                    1.0f);

                const D2D1_RECT_F iconInnerR = D2D1::RectF(
                    iconBoxR.left + 9.0f,
                    iconBoxR.top + 9.0f,
                    iconBoxR.right - 9.0f,
                    iconBoxR.bottom - 9.0f
                );
                const D2D1_COLOR_F iconCol = (isCardHover || isThisBusy || isFeaturedWifi)
                    ? Theme::TURBO_PURGE_ICE_ICON
                    : Theme::ICON_STROKE;
                RenderCardIcon(scrollUi, item, iconInnerR, iconCol);

                const D2D1_RECT_F btnR = ComputeFixBtnRect(cardR);
                D2D1_COLOR_F btnTextCol = Theme::TURBO_PURGE_ICE_TEXT;
                std::wstring_view btnLabel = L"Khắc phục";

                if (isThisBusy) {
                    btnLabel = L"Đang sửa...";
                    FillRoundRectVertCached(scrollUi, brBtnIce_, btnR, kFixBtnRadius, Theme::TURBO_PURGE_ICE_TOP);
                    draw::DrawRoundRect(scrollUi, btnR, kFixBtnRadius, Theme::TURBO_PURGE_ICE_BORDER, 1.2f);
                    draw::DrawLine(
                        scrollUi,
                        btnR.left + kFixBtnRadius,
                        btnR.top + 1.0f,
                        btnR.right - kFixBtnRadius,
                        btnR.top + 1.0f,
                        Theme::TURBO_PURGE_ICE_SHEEN,
                        1.0f
                    );
                    btnTextCol = Theme::WithAlpha(Theme::TURBO_PURGE_ICE_TEXT, 0.70f);
                } else if (isOtherBusy) {
                    draw::FillRoundRect(scrollUi, btnR, kFixBtnRadius, Theme::BG_SURFACE_SUBTLE);
                    draw::DrawRoundRect(scrollUi, btnR, kFixBtnRadius, Theme::BORDER_DEFAULT, 1.0f);
                    btnTextCol = Theme::TEXT_MUTED;
                } else if (isFeaturedWifi) {
                    const D2D1_COLOR_F primaryBg = isBtnPress
                        ? Theme::ACCENT_PRESSED
                        : (isBtnHover ? Theme::ACCENT_HOVER : Theme::ACCENT_PRIMARY);
                    draw::FillRoundRect(scrollUi, btnR, kFixBtnRadius, primaryBg);
                    btnTextCol = Theme::TEXT_ON_ACCENT;
                } else if (isBtnPress) {
                    draw::FillRoundRect(scrollUi, btnR, kFixBtnRadius, Theme::TURBO_PURGE_ICE_PRESSED_BG);
                    draw::DrawRoundRect(scrollUi, btnR, kFixBtnRadius, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.2f);
                    btnTextCol = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
                } else if (isBtnHover) {
                    FillRoundRectVertCached(scrollUi, brBtnIceHover_, btnR, kFixBtnRadius, Theme::TURBO_PURGE_ICE_HOVER_TOP);
                    draw::DrawRoundRect(scrollUi, btnR, kFixBtnRadius, Theme::TURBO_PURGE_ICE_HOVER_BORDER, 1.2f);
                    draw::DrawLine(
                        scrollUi,
                        btnR.left + kFixBtnRadius,
                        btnR.top + 1.0f,
                        btnR.right - kFixBtnRadius,
                        btnR.top + 1.0f,
                        Theme::TURBO_PURGE_ICE_SHEEN,
                        1.0f
                    );
                    btnTextCol = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
                } else {
                    FillRoundRectVertCached(scrollUi, brBtnIce_, btnR, kFixBtnRadius, Theme::TURBO_PURGE_ICE_TOP);
                    draw::DrawRoundRect(scrollUi, btnR, kFixBtnRadius, Theme::TURBO_PURGE_ICE_BORDER, 1.2f);
                    draw::DrawLine(
                        scrollUi,
                        btnR.left + kFixBtnRadius,
                        btnR.top + 1.0f,
                        btnR.right - kFixBtnRadius,
                        btnR.top + 1.0f,
                        Theme::TURBO_PURGE_ICE_SHEEN,
                        1.0f
                    );
                }

                draw::DrawTextClipped(
                    scrollUi,
                    btnLabel,
                    fmtBtn125_ ? fmtBtn125_ : scrollUi.fontSmall,
                    btnR,
                    btnTextCol,
                    DWRITE_TEXT_ALIGNMENT_CENTER,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );

                const float textLeft = iconBoxR.right + 12.0f;
                const float textRight = (std::max)(textLeft + 40.0f, btnR.left - 12.0f);

                float titleRight = textRight;
                if (isFeaturedWifi && textRight - textLeft > 140.0f) {
                    constexpr float kTagW = 58.0f;
                    const D2D1_RECT_F tagR = D2D1::RectF(textRight - kTagW, cardR.top + 16.0f, textRight, cardR.top + 35.0f);
                    draw::DrawPastelBadge(
                        scrollUi,
                        tagR,
                        L"1-CLICK",
                        Theme::ACCENT_SOFT_BG,
                        Theme::HEADER_PILL_BORDER,
                        Theme::HEADER_PILL_TEXT,
                        6.0f
                    );
                    titleRight = tagR.left - 8.0f;
                }

                const D2D1_RECT_F titleR = D2D1::RectF(textLeft, cardR.top + 15.0f, titleRight, cardR.top + 36.0f);
                draw::DrawTextClipped(
                    scrollUi,
                    item.title,
                    fmtCardTitle135_ ? fmtCardTitle135_ : scrollUi.fontCardTitle,
                    titleR,
                    Theme::CARD_BENTO_TITLE,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );

                const D2D1_RECT_F descR = D2D1::RectF(textLeft, cardR.top + 38.0f, textRight, cardR.top + 58.0f);
                draw::DrawTextClipped(
                    scrollUi,
                    item.description,
                    fmtCardDesc115_ ? fmtCardDesc115_ : scrollUi.fontSmall,
                    descR,
                    Theme::CARD_BENTO_DESC,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
            }
        }
    }

    ui.rt->PopAxisAlignedClip();
}

void RepairView::RenderBottomFade(const UiResources& ui, const LayoutMetrics& m) const {
    if (!ui.rt || !brBottomFade_ || m.maxScroll <= 0.5f) {
        return;
    }
    const float remaining = m.maxScroll - scroll_.SnappedY(ui.dpiScale);
    if (remaining <= 1.0f) {
        return;
    }
    const float fadeStrength = (std::clamp)(remaining / 24.0f, 0.0f, 1.0f);
    const float alphaScale = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f) * fadeStrength;
    if (alphaScale <= 0.005f) {
        return;
    }

    const D2D1_RECT_F fadeRect = D2D1::RectF(
        m.gridViewport.left,
        (std::max)(m.gridViewport.top, m.gridViewport.bottom - kBottomFadeHeight),
        m.gridViewport.right,
        m.gridViewport.bottom
    );
    brBottomFade_->SetStartPoint(D2D1::Point2F(fadeRect.left, fadeRect.top));
    brBottomFade_->SetEndPoint(D2D1::Point2F(fadeRect.left, fadeRect.bottom));
    brBottomFade_->SetOpacity(alphaScale);
    ui.rt->FillRectangle(fadeRect, brBottomFade_);
}

void RepairView::RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const {
    if (m.maxScroll <= 0.5f) {
        return;
    }
    const bool expanded = draggingScrollbar_ ||
        (activeModal_ == ActiveModal::None && hover_.kind == HitKind::ScrollbarThumb);
    const float barW = expanded ? kScrollbarWidthHover : kScrollbarWidth;
    const D2D1_RECT_F thumbR = D2D1::RectF(
        m.scrollThumbRect.right - barW,
        m.scrollThumbRect.top,
        m.scrollThumbRect.right,
        m.scrollThumbRect.bottom
    );
    const D2D1_COLOR_F thumbCol = draggingScrollbar_
        ? Theme::SCROLL_THUMB_DRAG
        : (expanded ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
    draw::FillRoundRect(ui, thumbR, barW * 0.5f, thumbCol);
}

void RepairView::RenderActiveModal(const UiResources& ui, const D2D1_RECT_F& bounds) const {
    if (!ui.rt || !ui.brush || activeModal_ == ActiveModal::None) {
        return;
    }

    // Dimmed Scrim (ZERO PushLayer)
    const D2D1_COLOR_F scrimCol = draw::ApplyContentAlpha(ui, Theme::VSS45_MODAL_SCRIM);
    if (scrimCol.a > 0.001f) {
        ui.brush->SetColor(scrimCol);
        ui.rt->FillRectangle(bounds, ui.brush);
    }

    const ModalMetrics mm = ComputeModalLayout(bounds);

    // Modal Card Container (r=18)
    DrawCardElevationShadow(ui, mm.cardRect, kModalRadius);
    FillRoundRectVertCached(ui, brCardBg_, mm.cardRect, kModalRadius, Theme::BG_CARD);
    draw::DrawRoundRect(ui, mm.cardRect, kModalRadius, Theme::BORDER_DEFAULT, 1.2f);
    draw::DrawLine(
        ui,
        mm.cardRect.left + kModalRadius,
        mm.cardRect.top + 1.0f,
        mm.cardRect.right - kModalRadius,
        mm.cardRect.top + 1.0f,
        Theme::TURBO_CARD_TOP_HIGHLIGHT,
        1.0f
    );

    // Top-right Close X button
    const bool closeEnabled = !restoreBusy_;
    const bool closeHov = (closeEnabled && hover_.kind == HitKind::ModalCloseBtn);
    if (closeHov) {
        draw::FillRoundRect(ui, mm.closeBtnRect, 8.0f, Theme::BG_SURFACE_HOVER);
    }
    const float clCx = (mm.closeBtnRect.left + mm.closeBtnRect.right) * 0.5f;
    const float clCy = (mm.closeBtnRect.top + mm.closeBtnRect.bottom) * 0.5f;
    DrawCloseGlyph(
        ui, clCx, clCy,
        !closeEnabled ? Theme::TEXT_MUTED : (closeHov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY),
        4.6f, 1.6f);

    if (activeModal_ == ActiveModal::RestoreMethod) {
        RenderRestoreMethodModal(ui, mm);
    } else if (activeModal_ == ActiveModal::CreateBackup) {
        RenderCreateBackupModal(ui, mm);
    }
}

void RepairView::RenderRestoreMethodModal(const UiResources& ui, const ModalMetrics& mm) const {
    const float contentL = mm.cardRect.left + kModalPad;
    const float contentR = mm.cardRect.right - kModalPad;

    // Title
    const D2D1_RECT_F titleR = D2D1::RectF(
        contentL, mm.cardRect.top + kModalPad - 2.0f, mm.closeBtnRect.left - 10.0f, mm.cardRect.top + kModalPad + 24.0f);
    draw::DrawTextClipped(
        ui,
        L"Phương thức khôi phục",
        fmtModalTitle18_ ? fmtModalTitle18_ : ui.fontTitle,
        titleR,
        Theme::TEXT_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // Subtitle: selected point name + colored protection badge
    const float subTop = titleR.bottom + 6.0f;
    const float subBot = subTop + 24.0f;
    const D2D1_RECT_F badgeR = D2D1::RectF(
        contentR - kKindPillW, subTop + 1.0f, contentR, subBot - 1.0f);
    draw::FillRoundRect(ui, badgeR, 7.0f, ProtectionPillBg(modalTarget_.protection));
    draw::DrawTextClipped(
        ui,
        ProtectionLabel(modalTarget_.protection),
        fmtPill11Bold_ ? fmtPill11Bold_ : ui.fontBadge,
        badgeR,
        Theme::VSS45_PILL_TEXT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    float subNameRight = badgeR.left - 10.0f;
    if (modalTarget_.isFactoryBaseline) {
        constexpr float kBasePillW = 62.0f;
        const D2D1_RECT_F basePillR = D2D1::RectF(
            badgeR.left - 8.0f - kBasePillW, subTop + 2.0f, badgeR.left - 8.0f, subBot - 2.0f);
        draw::FillRoundRect(ui, basePillR, 6.0f, Theme::VSS45_BADGE_BASELINE_BG);
        draw::DrawTextClipped(
            ui,
            L"Mốc gốc",
            fmtPill11Bold_ ? fmtPill11Bold_ : ui.fontBadge,
            basePillR,
            Theme::VSS45_BADGE_BASELINE_TXT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        subNameRight = basePillR.left - 10.0f;
    }

    const std::wstring targetLabel = modalTarget_.name.empty()
        ? std::wstring(L"Điểm khôi phục đã chọn")
        : (modalTarget_.createdFormatted.empty()
               ? modalTarget_.name
               : (modalTarget_.name + L"  •  " + modalTarget_.createdFormatted));
    const D2D1_RECT_F subNameR = D2D1::RectF(contentL, subTop, subNameRight, subBot);
    draw::DrawTextClipped(
        ui,
        targetLabel,
        fmtCardTitle135_ ? fmtCardTitle135_ : ui.fontSmall,
        subNameR,
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // 3 Vertical Radio-Cards (h=74, r=12, gap=10)
    const bool isWinVssOnly = (modalTarget_.protection == HybridProtectionKind::WindowsVss);
    for (int i = 0; i < kRestoreRadioCount; ++i) {
        const auto& meta = kRestoreRadioCards[static_cast<size_t>(i)];
        const D2D1_RECT_F& r = mm.radioRects[static_cast<size_t>(i)];
        const bool enabled = IsRadioModeEnabled(i) && !restoreBusy_;
        const bool isDisabledByType = !IsRadioModeEnabled(i);
        const bool isSelected = (selectedRestoreMode_ == meta.mode);
        const bool isHover = (enabled && hover_.kind == HitKind::ModalRadioCard && hover_.index == i);

        D2D1_COLOR_F cardBg = Theme::VSS45_RADIO_IDLE_BG;
        D2D1_COLOR_F cardBd = Theme::VSS45_RADIO_IDLE_BORDER;
        float borderW = 1.0f;

        if (isDisabledByType) {
            cardBg = Theme::VSS45_RADIO_DISABLED_BG;
            cardBd = Theme::BORDER_DEFAULT;
        } else if (isSelected) {
            cardBg = Theme::VSS45_RADIO_SEL_BG;
            cardBd = Theme::VSS45_RADIO_SEL_BORDER;
            borderW = 1.5f;
        } else if (isHover) {
            cardBg = Theme::ROW_HOVER;
            cardBd = Theme::BORDER_ACTIVE;
        }

        draw::FillRoundRect(ui, r, kRadioCardRadius, cardBg);
        draw::DrawRoundRect(ui, r, kRadioCardRadius, cardBd, borderW);

        // Left check circle indicator (20x20)
        const float indCx = r.left + 24.0f;
        const float indCy = (r.top + r.bottom) * 0.5f;
        constexpr float indRad = 10.0f;
        if (isSelected && !isDisabledByType) {
            draw::FillCircle(ui, indCx, indCy, indRad, Theme::VSS45_RADIO_SEL_BORDER);
            DrawCheckmarkGlyph(ui, indCx, indCy, 4.8f, Theme::VSS45_PILL_TEXT, strokeRound_, 1.9f);
        } else if (isDisabledByType) {
            draw::FillCircle(ui, indCx, indCy, indRad, Theme::VSS45_RADIO_DISABLED_BG);
            draw::DrawCircle(ui, indCx, indCy, indRad, Theme::BORDER_DEFAULT, 1.2f);
        } else {
            draw::FillCircle(ui, indCx, indCy, indRad, Theme::BG_CARD);
            draw::DrawCircle(
                ui, indCx, indCy, indRad,
                isHover ? Theme::VSS45_RADIO_SEL_BORDER : Theme::CHECKBOX_BORDER, 1.4f);
        }

        const float textL = r.left + 46.0f;
        float titleRight = r.right - 14.0f;

        // Right Badge ("Nhanh" green / "Đầy đủ" orange)
        if (meta.hasBadge) {
            constexpr float kBadgeW = 58.0f;
            constexpr float kBadgeH = 20.0f;
            const D2D1_RECT_F pillR = D2D1::RectF(
                r.right - 14.0f - kBadgeW,
                r.top + 11.0f,
                r.right - 14.0f,
                r.top + 11.0f + kBadgeH
            );
            const D2D1_COLOR_F badgeBg = isDisabledByType
                ? Theme::BADGE_DISABLED_BG
                : (meta.isFullBadge ? Theme::VSS45_BADGE_FULL_BG : Theme::VSS45_BADGE_FAST_BG);
            const D2D1_COLOR_F badgeFg = isDisabledByType
                ? Theme::BADGE_DISABLED_TEXT
                : Theme::VSS45_PILL_TEXT;
            draw::FillRoundRect(ui, pillR, 6.0f, badgeBg);
            draw::DrawTextClipped(
                ui,
                meta.badgeLabel,
                fmtPill11Bold_ ? fmtPill11Bold_ : ui.fontBadge,
                pillR,
                badgeFg,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
            titleRight = pillR.left - 8.0f;
        }

        const D2D1_RECT_F cardTitleR = D2D1::RectF(textL, r.top + 10.0f, titleRight, r.top + 30.0f);
        draw::DrawTextClipped(
            ui,
            meta.title,
            fmtCardTitle135_ ? fmtCardTitle135_ : ui.fontCardTitle,
            cardTitleR,
            isDisabledByType ? Theme::TEXT_MUTED : Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        if (isDisabledByType && isWinVssOnly) {
            const D2D1_RECT_F cardDescR = D2D1::RectF(textL, r.top + 31.0f, r.right - 14.0f, r.top + 49.0f);
            draw::DrawTextClipped(
                ui,
                meta.desc,
                fmtCardDesc115_ ? fmtCardDesc115_ : ui.fontSmall,
                cardDescR,
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
            const D2D1_RECT_F helperR = D2D1::RectF(textL, r.top + 50.0f, r.right - 14.0f, r.bottom - 6.0f);
            draw::DrawTextClipped(
                ui,
                L"Chỉ khả dụng với bản sao lưu Sora + VSS / Sora App",
                ui.fontBadge,
                helperR,
                Theme::STATUS_WARN,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        } else {
            const D2D1_RECT_F cardDescR = D2D1::RectF(textL, r.top + 31.0f, r.right - 14.0f, r.bottom - 6.0f);
            draw::DrawTextClipped(
                ui,
                meta.desc,
                fmtRadioDesc12Wrap_ ? fmtRadioDesc12Wrap_ : ui.fontSmall,
                cardDescR,
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
                true
            );
        }
    }

    // Live Progress Bar & Step Label when restoreBusy_ == true
    if (restoreBusy_) {
        const int pct = (std::clamp)(restoreProgress_.percent, 0, 100);
        const std::wstring_view stepText = restoreProgress_.stepLabel.empty()
            ? std::wstring_view(L"Đang thực hiện khôi phục hệ thống...")
            : std::wstring_view(restoreProgress_.stepLabel);
        const std::wstring pctText = std::to_wstring(pct) + L"%";

        draw::DrawTextClipped(
            ui,
            stepText,
            fmtBtn125_ ? fmtBtn125_ : ui.fontSmall,
            D2D1::RectF(mm.progressAreaRect.left, mm.progressAreaRect.top,
                        mm.progressAreaRect.right - 56.0f, mm.progressAreaRect.top + 20.0f),
            Theme::VSS45_REBOOT_BAR_TXT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        draw::DrawTextClipped(
            ui,
            pctText,
            fmtBtn125_ ? fmtBtn125_ : ui.fontSmall,
            D2D1::RectF(mm.progressAreaRect.right - 54.0f, mm.progressAreaRect.top,
                        mm.progressAreaRect.right, mm.progressAreaRect.top + 20.0f),
            Theme::VSS45_PILL_VOLT_APP_BG,
            DWRITE_TEXT_ALIGNMENT_TRAILING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        const D2D1_RECT_F barTrack = D2D1::RectF(
            mm.progressAreaRect.left,
            mm.progressAreaRect.top + 27.0f,
            mm.progressAreaRect.right,
            mm.progressAreaRect.top + 35.0f
        );
        draw::FillRoundRect(ui, barTrack, 4.0f, Theme::ST32_PROG_TRACK);
        const float fillW = (barTrack.right - barTrack.left) * (static_cast<float>(pct) / 100.0f);
        if (fillW > 2.0f) {
            const D2D1_RECT_F barFill = D2D1::RectF(
                barTrack.left, barTrack.top, (std::min)(barTrack.right, barTrack.left + fillW), barTrack.bottom);
            FillRoundRectVertCached(ui, brPrimary45_, barFill, 4.0f, Theme::VSS45_BTN_PRIMARY_TOP);
        }
    }

    // Footer Buttons: Hủy + Bắt đầu khôi phục
    const bool cancelEnabled = !restoreBusy_;
    const bool cancelHov = (cancelEnabled && hover_.kind == HitKind::ModalCancelBtn);
    const bool cancelPress = (cancelEnabled && pressed_.kind == HitKind::ModalCancelBtn);
    draw::FillRoundRect(
        ui, mm.cancelBtnRect, kModalBtnRadius,
        !cancelEnabled ? Theme::BG_SURFACE_SUBTLE
                       : (cancelPress ? Theme::ACCENT_SOFT_BG : (cancelHov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD)));
    draw::DrawRoundRect(
        ui, mm.cancelBtnRect, kModalBtnRadius,
        (cancelHov || cancelPress) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT, 1.0f);
    draw::DrawTextClipped(
        ui,
        L"Hủy",
        fmtBtn125_ ? fmtBtn125_ : ui.fontBody,
        mm.cancelBtnRect,
        cancelEnabled ? Theme::TEXT_PRIMARY : Theme::TEXT_MUTED,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    const bool confirmEnabled = !restoreBusy_;
    const bool confirmHov = (confirmEnabled && hover_.kind == HitKind::ModalConfirmBtn);
    const bool confirmPress = (confirmEnabled && pressed_.kind == HitKind::ModalConfirmBtn);
    if (!confirmEnabled) {
        draw::FillRoundRect(ui, mm.confirmBtnRect, kModalBtnRadius, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, mm.confirmBtnRect, kModalBtnRadius, Theme::BORDER_DEFAULT, 1.0f);
    } else if (confirmHov || confirmPress) {
        FillRoundRectVertCached(
            ui, brPrimary45Hover_, mm.confirmBtnRect, kModalBtnRadius, Theme::VSS45_BTN_PRIMARY_HOV_TOP);
        draw::DrawLine(
            ui,
            mm.confirmBtnRect.left + kModalBtnRadius,
            mm.confirmBtnRect.top + 1.0f,
            mm.confirmBtnRect.right - kModalBtnRadius,
            mm.confirmBtnRect.top + 1.0f,
            Theme::TURBO_BTN_TOP_SHEEN,
            1.0f
        );
    } else {
        FillRoundRectVertCached(
            ui, brPrimary45_, mm.confirmBtnRect, kModalBtnRadius, Theme::VSS45_BTN_PRIMARY_TOP);
        draw::DrawLine(
            ui,
            mm.confirmBtnRect.left + kModalBtnRadius,
            mm.confirmBtnRect.top + 1.0f,
            mm.confirmBtnRect.right - kModalBtnRadius,
            mm.confirmBtnRect.top + 1.0f,
            Theme::TURBO_BTN_TOP_SHEEN,
            1.0f
        );
    }
    draw::DrawTextClipped(
        ui,
        restoreBusy_ ? L"Đang khôi phục..." : L"Bắt đầu khôi phục",
        fmtBtn125_ ? fmtBtn125_ : ui.fontBody,
        mm.confirmBtnRect,
        confirmEnabled ? Theme::VSS45_PILL_TEXT : Theme::TEXT_MUTED,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
}

void RepairView::RenderCreateBackupModal(const UiResources& ui, const ModalMetrics& mm) const {
    const float contentL = mm.cardRect.left + kModalPad;
    const float contentR = mm.cardRect.right - kModalPad;

    // Title + Subtitle
    const D2D1_RECT_F titleR = D2D1::RectF(
        contentL, mm.cardRect.top + kModalPad - 2.0f, mm.closeBtnRect.left - 10.0f, mm.cardRect.top + kModalPad + 24.0f);
    draw::DrawTextClipped(
        ui,
        L"Tạo điểm khôi phục mới",
        fmtModalTitle18_ ? fmtModalTitle18_ : ui.fontTitle,
        titleR,
        Theme::TEXT_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    const D2D1_RECT_F subR = D2D1::RectF(contentL, titleR.bottom + 6.0f, contentR, titleR.bottom + 26.0f);
    draw::DrawTextClipped(
        ui,
        L"Sao lưu đồng thời 8 phân hệ Sora (SHA-256) và Windows VSS.",
        ui.fontSmall,
        subR,
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // Input Label
    const D2D1_RECT_F lblR = D2D1::RectF(contentL, mm.inputRect.top - 24.0f, contentR, mm.inputRect.top - 4.0f);
    draw::DrawTextClipped(
        ui,
        L"Tên điểm khôi phục",
        fmtTableHead12_ ? fmtTableHead12_ : ui.fontSmall,
        lblR,
        Theme::TEXT_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // Input Box
    const bool inputHover = (hover_.kind == HitKind::ModalCreateInput || hover_.kind == HitKind::ModalCreateInputClear);
    const D2D1_COLOR_F inputBorder = createInputFocused_
        ? Theme::VSS45_RADIO_SEL_BORDER
        : (inputHover ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);

    draw::FillRoundRect(ui, mm.inputRect, 10.0f, Theme::BG_CARD);
    draw::DrawRoundRect(ui, mm.inputRect, 10.0f, inputBorder, createInputFocused_ ? 1.5f : 1.0f);

    const float textL = mm.inputRect.left + 12.0f;
    const float textR = createNameInput_.empty()
        ? (mm.inputRect.right - 12.0f)
        : (mm.inputClearRect.left - 4.0f);
    const float cy = (mm.inputRect.top + mm.inputRect.bottom) * 0.5f;
    const D2D1_RECT_F txtBoxR = D2D1::RectF(textL, mm.inputRect.top, textR, mm.inputRect.bottom);

    if (createNameInput_.empty()) {
        draw::DrawTextClipped(
            ui,
            L"Nhập tên điểm khôi phục...",
            ui.fontBody,
            txtBoxR,
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        if (createInputFocused_) {
            draw::DrawLine(ui, textL + 1.0f, cy - 8.5f, textL + 1.0f, cy + 8.5f, Theme::ACCENT_PRIMARY, 1.5f);
        }
    } else {
        draw::DrawTextClipped(
            ui,
            createNameInput_,
            ui.fontBody,
            txtBoxR,
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        if (createInputFocused_) {
            const float measuredW = draw::MeasureTextWidth(ui, createNameInput_, ui.fontBody, textR - textL);
            const float caretX = (std::min)(textR - 1.0f, textL + measuredW + 1.5f);
            draw::DrawLine(ui, caretX, cy - 8.5f, caretX, cy + 8.5f, Theme::ACCENT_PRIMARY, 1.5f);
        }

        const bool clrHov = (hover_.kind == HitKind::ModalCreateInputClear);
        const float cx = (mm.inputClearRect.left + mm.inputClearRect.right) * 0.5f;
        const float ccy = (mm.inputClearRect.top + mm.inputClearRect.bottom) * 0.5f;
        if (clrHov) {
            draw::FillCircle(ui, cx, ccy, 9.0f, Theme::BG_SURFACE_HOVER);
        }
        DrawCloseGlyph(ui, cx, ccy, clrHov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY, 3.6f, 1.4f);
    }

    // Footer Buttons: Hủy + Tạo ngay
    const bool cancelHov = (hover_.kind == HitKind::ModalCancelBtn);
    const bool cancelPress = (pressed_.kind == HitKind::ModalCancelBtn);
    draw::FillRoundRect(
        ui, mm.cancelBtnRect, kModalBtnRadius,
        cancelPress ? Theme::ACCENT_SOFT_BG : (cancelHov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD));
    draw::DrawRoundRect(
        ui, mm.cancelBtnRect, kModalBtnRadius,
        (cancelHov || cancelPress) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT, 1.0f);
    draw::DrawTextClipped(
        ui,
        L"Hủy",
        fmtBtn125_ ? fmtBtn125_ : ui.fontBody,
        mm.cancelBtnRect,
        Theme::TEXT_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    const bool confirmHov = (hover_.kind == HitKind::ModalConfirmBtn);
    const bool confirmPress = (pressed_.kind == HitKind::ModalConfirmBtn);
    if (confirmHov || confirmPress) {
        FillRoundRectVertCached(
            ui, brPrimary45Hover_, mm.confirmBtnRect, kModalBtnRadius, Theme::VSS45_BTN_PRIMARY_HOV_TOP);
    } else {
        FillRoundRectVertCached(
            ui, brPrimary45_, mm.confirmBtnRect, kModalBtnRadius, Theme::VSS45_BTN_PRIMARY_TOP);
    }
    draw::DrawLine(
        ui,
        mm.confirmBtnRect.left + kModalBtnRadius,
        mm.confirmBtnRect.top + 1.0f,
        mm.confirmBtnRect.right - kModalBtnRadius,
        mm.confirmBtnRect.top + 1.0f,
        Theme::TURBO_BTN_TOP_SHEEN,
        1.0f
    );
    draw::DrawTextClipped(
        ui,
        L"Tạo ngay",
        fmtBtn125_ ? fmtBtn125_ : ui.fontBody,
        mm.confirmBtnRect,
        Theme::VSS45_PILL_TEXT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
}

bool RepairView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    if (activeModal_ != ActiveModal::None) {
        const HitTarget nextHover = HitTestModal(x, y, bounds);
        if (nextHover != hover_) {
            hover_ = nextHover;
            return true;
        }
        return false;
    }

    const LayoutMetrics m = ComputeLayout(bounds);
    if (activeMode_ == 0) {
        tableScroll_.SetMaxScroll(m.tableMaxScroll);
        if (draggingTableScrollbar_) {
            if (m.tableMaxScroll <= 0.5f) {
                draggingTableScrollbar_ = false;
                return true;
            }
            const float trackH = m.tableScrollTrackRect.bottom - m.tableScrollTrackRect.top;
            const float thumbH = m.tableScrollThumbRect.bottom - m.tableScrollThumbRect.top;
            const float avail = (std::max)(1.0f, trackH - thumbH);
            const float desiredTop = (std::clamp)(
                y - tableDragGrabOffsetY_, m.tableScrollTrackRect.top, m.tableScrollTrackRect.bottom - thumbH);
            const float ratio = (desiredTop - m.tableScrollTrackRect.top) / avail;
            tableScroll_.SetDragTarget(ratio * m.tableMaxScroll);
            return true;
        }
    } else {
        scroll_.SetMaxScroll(m.maxScroll);
        if (draggingScrollbar_) {
            if (m.maxScroll <= 0.5f) {
                draggingScrollbar_ = false;
                return true;
            }
            const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
            const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
            const float avail = (std::max)(1.0f, trackH - thumbH);
            const float desiredTop = (std::clamp)(
                y - dragGrabOffsetY_, m.scrollTrackRect.top, m.scrollTrackRect.bottom - thumbH);
            const float ratio = (desiredTop - m.scrollTrackRect.top) / avail;
            scroll_.SetDragTarget(ratio * m.maxScroll);
            return true;
        }
    }

    const HitTarget nextHover = HitTest(x, y, m, bounds);
    if (nextHover != hover_) {
        hover_ = nextHover;
        return true;
    }
    return false;
}

bool RepairView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    if (activeModal_ != ActiveModal::None) {
        const HitTarget hit = HitTestModal(x, y, bounds);
        hover_ = hit;
        pressed_ = hit;
        if (activeModal_ == ActiveModal::CreateBackup) {
            createInputFocused_ = (hit.kind == HitKind::ModalCreateInput || hit.kind == HitKind::ModalCreateInputClear);
        }
        return true;
    }

    const LayoutMetrics m = ComputeLayout(bounds);
    if (activeMode_ == 0) {
        tableScroll_.SetMaxScroll(m.tableMaxScroll);
    } else {
        scroll_.SetMaxScroll(m.maxScroll);
    }

    const HitTarget hit = HitTest(x, y, m, bounds);
    hover_ = hit;
    pressed_ = hit;

    const bool prevSearchFocus = searchFocused_;
    const bool prevTableFocus = tableSearchFocused_;
    searchFocused_ = (activeMode_ == 1 && (hit.kind == HitKind::SearchBox || hit.kind == HitKind::SearchClear));
    tableSearchFocused_ = (activeMode_ == 0 && (hit.kind == HitKind::TableSearchBox || hit.kind == HitKind::TableSearchClear));

    if (activeMode_ == 0) {
        if (hit.kind == HitKind::TableScrollbarThumb && m.tableMaxScroll > 0.5f) {
            draggingTableScrollbar_ = true;
            tableDragGrabOffsetY_ = y - m.tableScrollThumbRect.top;
            return true;
        }
        if (hit.kind == HitKind::TableScrollbarTrack && m.tableMaxScroll > 0.5f) {
            const float trackH = m.tableScrollTrackRect.bottom - m.tableScrollTrackRect.top;
            const float thumbH = m.tableScrollThumbRect.bottom - m.tableScrollThumbRect.top;
            const float avail = (std::max)(1.0f, trackH - thumbH);
            const float desiredTop = (std::clamp)(
                y - thumbH * 0.5f, m.tableScrollTrackRect.top, m.tableScrollTrackRect.bottom - thumbH);
            const float ratio = (desiredTop - m.tableScrollTrackRect.top) / avail;
            tableScroll_.SetDragTarget(ratio * m.tableMaxScroll);
            draggingTableScrollbar_ = true;
            tableDragGrabOffsetY_ = thumbH * 0.5f;
            return true;
        }
    } else {
        if (hit.kind == HitKind::ScrollbarThumb && m.maxScroll > 0.5f) {
            draggingScrollbar_ = true;
            dragGrabOffsetY_ = y - m.scrollThumbRect.top;
            return true;
        }
        if (hit.kind == HitKind::ScrollbarTrack && m.maxScroll > 0.5f) {
            const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
            const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
            const float avail = (std::max)(1.0f, trackH - thumbH);
            const float desiredTop = (std::clamp)(
                y - thumbH * 0.5f, m.scrollTrackRect.top, m.scrollTrackRect.bottom - thumbH);
            const float ratio = (desiredTop - m.scrollTrackRect.top) / avail;
            scroll_.SetDragTarget(ratio * m.maxScroll);
            draggingScrollbar_ = true;
            dragGrabOffsetY_ = thumbH * 0.5f;
            return true;
        }
    }

    return (hit.kind != HitKind::None) ||
           (searchFocused_ != prevSearchFocus) ||
           (tableSearchFocused_ != prevTableFocus);
}

bool RepairView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const bool wasDragging = draggingScrollbar_ || draggingTableScrollbar_;
    draggingScrollbar_ = false;
    draggingTableScrollbar_ = false;

    if (activeModal_ != ActiveModal::None) {
        const HitTarget upHit = HitTestModal(x, y, bounds);
        const HitTarget downHit = pressed_;
        pressed_ = {};
        hover_ = upHit;

        if (downHit.kind == HitKind::None || downHit != upHit) {
            return true;
        }

        switch (upHit.kind) {
        case HitKind::ModalScrim:
        case HitKind::ModalCloseBtn:
        case HitKind::ModalCancelBtn:
            if (!restoreBusy_) {
                CloseModal();
            }
            break;

        case HitKind::ModalRadioCard:
            if (activeModal_ == ActiveModal::RestoreMethod &&
                !restoreBusy_ &&
                IsRadioModeEnabled(upHit.index)) {
                selectedRestoreMode_ = kRestoreRadioCards[static_cast<size_t>(upHit.index)].mode;
            }
            break;

        case HitKind::ModalCreateInputClear:
            if (activeModal_ == ActiveModal::CreateBackup) {
                createNameInput_.clear();
                createInputFocused_ = true;
            }
            break;

        case HitKind::ModalConfirmBtn:
            if (activeModal_ == ActiveModal::RestoreMethod) {
                SubmitRestoreModal();
            } else if (activeModal_ == ActiveModal::CreateBackup) {
                SubmitCreateBackupModal();
            }
            break;

        default:
            break;
        }
        return true;
    }

    const LayoutMetrics m = ComputeLayout(bounds);
    if (activeMode_ == 0) {
        tableScroll_.SetMaxScroll(m.tableMaxScroll);
    } else {
        scroll_.SetMaxScroll(m.maxScroll);
    }

    const HitTarget upHit = HitTest(x, y, m, bounds);
    const HitTarget downHit = pressed_;
    pressed_ = {};
    hover_ = upHit;

    if (wasDragging) {
        return true;
    }
    if (downHit.kind == HitKind::None || downHit != upHit) {
        return true;
    }

    switch (upHit.kind) {
    case HitKind::ModeTab:
        if (upHit.index == 0 || upHit.index == 1) {
            SetActiveMode(upHit.index);
        }
        break;

    // Mode 0 Actions
    case HitKind::RebootCancelBtn:
        if (pendingRebootActive_ && restoreCb_.onCancelPendingReboot) {
            restoreCb_.onCancelPendingReboot();
        }
        break;

    case HitKind::TableSearchClear:
        if (!tableSearchQuery_.empty()) {
            tableSearchQuery_.clear();
            tableScroll_.ResetToTop();
            RebuildHybridFilter();
        }
        tableSearchFocused_ = true;
        break;

    case HitKind::RefreshPointsBtn:
        if (!restoreBusy_ && restoreCb_.onRefreshPoints) {
            restoreCb_.onRefreshPoints();
        }
        break;

    case HitKind::QuickNetWifiBtn:
        if (!restoreBusy_ && busyRepairId_.empty()) {
            if (restoreCb_.onQuickNetworkWifiFix) {
                restoreCb_.onQuickNetworkWifiFix();
            } else if (onRunRepair_) {
                onRunRepair_("net_wifi_full_restore", L"Khôi phục Mạng & Wi-Fi");
            }
        }
        break;

    case HitKind::DeleteSelectedBtn:
        if (!restoreBusy_ && restoreCb_.onDeleteSelected) {
            std::vector<HybridRestorePoint> targets;
            for (const auto& pt : hybridPoints_) {
                if (!pt.isFactoryBaseline &&
                    selectedPointKeys_.find(PointSelectionKey(pt)) != selectedPointKeys_.end()) {
                    targets.push_back(pt);
                }
            }
            if (!targets.empty()) {
                restoreCb_.onDeleteSelected(targets);
            }
        }
        break;

    case HitKind::CreateBackupBtn:
        if (!restoreBusy_) {
            OpenCreateBackupModal();
        }
        break;

    case HitKind::TableMasterCheck:
        if (!restoreBusy_) {
            size_t visibleDeletable = 0u;
            size_t visibleSelected = 0u;
            for (size_t idx : filteredHybridIndices_) {
                if (idx < hybridPoints_.size() && !hybridPoints_[idx].isFactoryBaseline) {
                    ++visibleDeletable;
                    if (selectedPointKeys_.find(PointSelectionKey(hybridPoints_[idx])) != selectedPointKeys_.end()) {
                        ++visibleSelected;
                    }
                }
            }
            if (visibleDeletable > 0u) {
                const bool selectAll = (visibleSelected < visibleDeletable);
                for (size_t idx : filteredHybridIndices_) {
                    if (idx < hybridPoints_.size() && !hybridPoints_[idx].isFactoryBaseline) {
                        const std::string key = PointSelectionKey(hybridPoints_[idx]);
                        if (selectAll) {
                            selectedPointKeys_.insert(key);
                        } else {
                            selectedPointKeys_.erase(key);
                        }
                    }
                }
                RecomputeSelectedCount();
            }
        }
        break;

    case HitKind::TableRowCheck:
        if (!restoreBusy_ &&
            upHit.index >= 0 &&
            static_cast<size_t>(upHit.index) < filteredHybridIndices_.size()) {
            const size_t ptIdx = filteredHybridIndices_[static_cast<size_t>(upHit.index)];
            if (ptIdx < hybridPoints_.size() && !hybridPoints_[ptIdx].isFactoryBaseline) {
                const std::string key = PointSelectionKey(hybridPoints_[ptIdx]);
                auto it = selectedPointKeys_.find(key);
                if (it != selectedPointKeys_.end()) {
                    selectedPointKeys_.erase(it);
                } else {
                    selectedPointKeys_.insert(key);
                }
                RecomputeSelectedCount();
            }
        }
        break;

    case HitKind::TableRowRestoreBtn:
        if (!restoreBusy_ &&
            upHit.index >= 0 &&
            static_cast<size_t>(upHit.index) < filteredHybridIndices_.size()) {
            const size_t ptIdx = filteredHybridIndices_[static_cast<size_t>(upHit.index)];
            if (ptIdx < hybridPoints_.size()) {
                OpenRestoreModalForPoint(hybridPoints_[ptIdx]);
            }
        }
        break;

    // Mode 1 Actions (100% preserved)
    case HitKind::SearchClear:
        if (!searchQuery_.empty()) {
            searchQuery_.clear();
            scroll_.ResetToTop();
            RebuildFilter();
        }
        searchFocused_ = true;
        break;

    case HitKind::FilterPill:
        if (upHit.index >= 0 && upHit.index < kFilterCount) {
            const RepairCategory nextCat = kFilterTabs[static_cast<size_t>(upHit.index)].category;
            if (nextCat != activeCategory_) {
                activeCategory_ = nextCat;
                scroll_.ResetToTop();
                RebuildFilter();
            }
        }
        break;

    case HitKind::CardFixBtn:
        if (busyRepairId_.empty() &&
            upHit.index >= 0 &&
            static_cast<size_t>(upHit.index) < m.cards.size() &&
            onRunRepair_) {
            const auto& catalog = SystemRepairer::GetCatalog();
            const RepairItemDef& item = catalog[m.cards[static_cast<size_t>(upHit.index)].catalogIndex];
            onRunRepair_(item.id, item.title);
        }
        break;

    default:
        break;
    }

    return true;
}

bool RepairView::OnMouseWheel(float delta, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;

    if (activeModal_ != ActiveModal::None) {
        return true; // Consume scroll while modal is open
    }

    const LayoutMetrics m = ComputeLayout(bounds);

    if (activeMode_ == 0) {
        tableScroll_.SetMaxScroll(m.tableMaxScroll);
        if (m.tableMaxScroll <= 0.5f) {
            if (tableScroll_.CurrentY() > 0.0f || tableScroll_.IsAnimating()) {
                tableScroll_.ResetToTop();
                return true;
            }
            return false;
        }
        const float prevTarget = tableScroll_.TargetY();
        const float prevCur = tableScroll_.CurrentY();
        tableScroll_.OnWheelDelta(delta);
        return tableScroll_.IsAnimating() ||
               (std::fabs(tableScroll_.TargetY() - prevTarget) >= 0.05f) ||
               (std::fabs(tableScroll_.CurrentY() - prevCur) >= 0.05f);
    }

    scroll_.SetMaxScroll(m.maxScroll);
    if (m.maxScroll <= 0.5f) {
        if (scroll_.CurrentY() > 0.0f || scroll_.IsAnimating()) {
            scroll_.ResetToTop();
            return true;
        }
        return false;
    }

    const float prevTarget = scroll_.TargetY();
    const float prevCur = scroll_.CurrentY();
    scroll_.OnWheelDelta(delta);
    return scroll_.IsAnimating() ||
           (std::fabs(scroll_.TargetY() - prevTarget) >= 0.05f) ||
           (std::fabs(scroll_.CurrentY() - prevCur) >= 0.05f);
}

bool RepairView::OnChar(wchar_t ch) {
    if (ch < 0x20 || ch == 0x7F) {
        return false;
    }

    if (activeModal_ == ActiveModal::CreateBackup) {
        if (!createInputFocused_) {
            return false;
        }
        if (createNameInput_.size() >= kMaxBackupNameLen) {
            return false;
        }
        createNameInput_.push_back(ch);
        return true;
    }
    if (activeModal_ != ActiveModal::None) {
        return false;
    }

    if (activeMode_ == 0) {
        if (!tableSearchFocused_ || tableSearchQuery_.size() >= kMaxSearchLen) {
            return false;
        }
        tableSearchQuery_.push_back(ch);
        tableScroll_.ResetToTop();
        RebuildHybridFilter();
        return true;
    }

    if (!searchFocused_ || searchQuery_.size() >= kMaxSearchLen) {
        return false;
    }
    searchQuery_.push_back(ch);
    scroll_.ResetToTop();
    RebuildFilter();
    return true;
}

bool RepairView::OnKeyDown(WPARAM vk) {
    if (activeModal_ == ActiveModal::RestoreMethod) {
        if (vk == VK_ESCAPE) {
            if (!restoreBusy_) {
                CloseModal();
            }
            return true;
        }
        if (vk == VK_RETURN) {
            if (!restoreBusy_) {
                SubmitRestoreModal();
            }
            return true;
        }
        if (!restoreBusy_ && (vk == VK_UP || vk == VK_DOWN)) {
            int curIdx = 0;
            for (int i = 0; i < kRestoreRadioCount; ++i) {
                if (kRestoreRadioCards[static_cast<size_t>(i)].mode == selectedRestoreMode_) {
                    curIdx = i;
                    break;
                }
            }
            const int step = (vk == VK_DOWN) ? 1 : -1;
            for (int tries = 0; tries < kRestoreRadioCount; ++tries) {
                curIdx = (curIdx + step + kRestoreRadioCount) % kRestoreRadioCount;
                if (IsRadioModeEnabled(curIdx)) {
                    selectedRestoreMode_ = kRestoreRadioCards[static_cast<size_t>(curIdx)].mode;
                    break;
                }
            }
            return true;
        }
        return false;
    }

    if (activeModal_ == ActiveModal::CreateBackup) {
        if (vk == VK_ESCAPE) {
            CloseModal();
            return true;
        }
        if (vk == VK_RETURN) {
            SubmitCreateBackupModal();
            return true;
        }
        if (!createInputFocused_) {
            return false;
        }
        if (vk == VK_BACK) {
            if (!createNameInput_.empty()) {
                createNameInput_.pop_back();
                return true;
            }
            return false;
        }
        const bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (ctrl && vk == 'V') {
            PasteClipboardIntoText(createNameInput_, kMaxBackupNameLen);
            return true;
        }
        return false;
    }

    if (activeMode_ == 0) {
        if (!tableSearchFocused_) {
            return false;
        }
        if (vk == VK_ESCAPE) {
            if (!tableSearchQuery_.empty()) {
                tableSearchQuery_.clear();
                tableScroll_.ResetToTop();
                RebuildHybridFilter();
            } else {
                tableSearchFocused_ = false;
            }
            return true;
        }
        if (vk == VK_BACK) {
            if (!tableSearchQuery_.empty()) {
                tableSearchQuery_.pop_back();
                tableScroll_.ResetToTop();
                RebuildHybridFilter();
                return true;
            }
            return false;
        }
        const bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (ctrl && vk == 'V') {
            PasteClipboardIntoText(tableSearchQuery_, kMaxSearchLen);
            tableScroll_.ResetToTop();
            RebuildHybridFilter();
            return true;
        }
        return false;
    }

    if (!searchFocused_) {
        return false;
    }
    if (vk == VK_ESCAPE) {
        if (!searchQuery_.empty()) {
            searchQuery_.clear();
            scroll_.ResetToTop();
            RebuildFilter();
        } else {
            searchFocused_ = false;
        }
        return true;
    }
    if (vk == VK_BACK) {
        if (!searchQuery_.empty()) {
            searchQuery_.pop_back();
            scroll_.ResetToTop();
            RebuildFilter();
            return true;
        }
        return false;
    }
    const bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (ctrl && vk == 'V') {
        PasteClipboardIntoText(searchQuery_, kMaxSearchLen);
        scroll_.ResetToTop();
        RebuildFilter();
        return true;
    }
    return false;
}

void RepairView::OnDeactivate() {
    if (activeModal_ != ActiveModal::None && !restoreBusy_) {
        CloseModal();
    }
    searchFocused_ = false;
    tableSearchFocused_ = false;
    createInputFocused_ = false;
    draggingScrollbar_ = false;
    draggingTableScrollbar_ = false;
    scroll_.JumpTo(scroll_.CurrentY());
    tableScroll_.JumpTo(tableScroll_.CurrentY());
    lastMouseX_ = -1.0f;
    lastMouseY_ = -1.0f;
    hover_ = {};
    pressed_ = {};
}

void RepairView::OnDiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
}

bool RepairView::WantsHandCursor() const noexcept {
    if (draggingScrollbar_ || draggingTableScrollbar_) {
        return true;
    }
    switch (hover_.kind) {
    case HitKind::ModeTab:
    case HitKind::SearchClear:
    case HitKind::FilterPill:
    case HitKind::ScrollbarThumb:
    case HitKind::ScrollbarTrack:
    case HitKind::RebootCancelBtn:
    case HitKind::TableSearchClear:
    case HitKind::TableScrollbarThumb:
    case HitKind::TableScrollbarTrack:
    case HitKind::ModalCreateInputClear:
        return true;

    case HitKind::CardFixBtn:
        return busyRepairId_.empty();

    case HitKind::RefreshPointsBtn:
    case HitKind::CreateBackupBtn:
    case HitKind::TableRowRestoreBtn:
        return !restoreBusy_;

    case HitKind::QuickNetWifiBtn:
        return !restoreBusy_ && busyRepairId_.empty();

    case HitKind::DeleteSelectedBtn:
        return !restoreBusy_ && CountSelectedDeletablePoints() > 0u;

    case HitKind::TableMasterCheck:
        return !restoreBusy_ && CountVisibleDeletablePoints() > 0u;

    case HitKind::TableRowCheck:
        if (restoreBusy_ || hover_.index < 0 ||
            static_cast<size_t>(hover_.index) >= filteredHybridIndices_.size()) {
            return false;
        }
        {
            const size_t ptIdx = filteredHybridIndices_[static_cast<size_t>(hover_.index)];
            return ptIdx < hybridPoints_.size() && !hybridPoints_[ptIdx].isFactoryBaseline;
        }

    case HitKind::ModalCloseBtn:
    case HitKind::ModalCancelBtn:
    case HitKind::ModalConfirmBtn:
        return !restoreBusy_;

    case HitKind::ModalRadioCard:
        return !restoreBusy_ && IsRadioModeEnabled(hover_.index);

    default:
        return false;
    }
}

UiCursor RepairView::GetDesiredCursor() const noexcept {
    if (hover_.kind == HitKind::SearchBox ||
        hover_.kind == HitKind::TableSearchBox ||
        hover_.kind == HitKind::ModalCreateInput) {
        return UiCursor::IBeam;
    }
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

bool RepairView::UpdateAnimation(float dtSeconds) {
    bool updated = false;
    if (scroll_.IsAnimating()) {
        updated = scroll_.Update(dtSeconds) || updated;
    }
    if (tableScroll_.IsAnimating()) {
        updated = tableScroll_.Update(dtSeconds) || updated;
    }
    if (updated && hasLastBounds_ && lastMouseX_ >= 0.0f && lastMouseY_ >= 0.0f) {
        const LayoutMetrics m = ComputeLayout(lastBounds_);
        hover_ = HitTest(lastMouseX_, lastMouseY_, m, lastBounds_);
    }
    return updated;
}

bool RepairView::NeedsAnimation() const noexcept {
    return scroll_.IsAnimating() || tableScroll_.IsAnimating();
}

void RepairView::PasteClipboardIntoText(std::wstring& target, size_t maxLen) {
    ScopedClipboard clip(nullptr);
    if (!clip) {
        return;
    }
    HANDLE hData = ::GetClipboardData(CF_UNICODETEXT);
    if (!hData) {
        return;
    }
    ScopedGlobalLock lock(hData);
    if (!lock) {
        return;
    }
    const auto* raw = static_cast<const wchar_t*>(lock.Get());
    for (const wchar_t* p = raw; *p != L'\0' && target.size() < maxLen; ++p) {
        if (*p >= 0x20 && *p != 0x7F) {
            target.push_back(*p);
        }
    }
}

} // namespace volt
