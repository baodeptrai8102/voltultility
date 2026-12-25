#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "views/PartitionView.h"

#include "ui/IconRenderer.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <string_view>
#include <utility>

namespace volt {
namespace {

constexpr float kCardRadius = 15.0f;
constexpr float kMarginX = 22.0f;
constexpr float kViewportBottomMargin = 100.0f; // >= 100px clearance above raised 8-tab Floating Bottom Dock
constexpr float kMinSegmentWidth = 86.0f;
constexpr float kSegmentGap = 5.0f;
constexpr float kTableRowHeight = 46.0f;

constexpr std::array<std::wstring_view, 3> kQuickLabelChips = {
    L"Data", L"Games", L"Backup"
};

constexpr std::array<std::wstring_view, 3> kFormatFsChips = {
    L"NTFS", L"exFAT", L"FAT32"
};

struct CtxMenuEntry {
    std::wstring label;
    std::wstring reason;
    bool enabled = false;
    bool danger = false;
    bool sepBefore = false;
    bool isHeader = false;
};

std::array<CtxMenuEntry, 15> BuildCtxMenuEntries(const PhysicalDiskInfo& disk,
                                                 const PartitionSegment& seg,
                                                 const PartitionAdvancedCaps& caps) {
    const bool isUnalloc = (seg.role == PartitionRole::Unallocated);
    const bool isSsd = (::_wcsicmp(disk.mediaType.c_str(), L"SSD") == 0 ||
                        ::_wcsicmp(disk.busType.c_str(), L"NVMe") == 0);
    const bool hasLetter = (!isUnalloc && !seg.isPendingPreview && seg.driveLetter != 0);
    std::wstring renameReason;
    const bool canRename = PartitionSafetyGuard::CanRename(seg, renameReason);
    const bool canCleanOrTrim = hasLetter && (isSsd ? caps.canTrimSsd.supported : caps.canDefragHdd.supported);

    return {{
        {L"Mở trong Explorer", hasLetter ? L"" : L"Chưa gắn ký tự", hasLetter, false, false, false},
        {L"Xem chi tiết / S.M.A.R.T.", !isUnalloc ? L"" : L"Vùng trống", !isUnalloc, false, false, false},
        {L"Kiểm tra căn chỉnh 4K", caps.canCheck4k.reason, caps.canCheck4k.supported, false, false, false},
        {L"Sao chép thông tin ổ", L"", true, false, false, false},
        {L"BẢO TRÌ & KIỂM TRA", L"", false, false, true, true},
        {isSsd ? L"Dọn rác & TRIM SSD (/L)" : L"Dọn rác & Chống phân mảnh HDD", L"", canCleanOrTrim, false, false, false},
        {L"Kiểm tra lỗi (/scan)", caps.canChkdskScan.reason, caps.canChkdskScan.supported, false, false, false},
        {L"Sửa lỗi ổ (/f)", caps.canChkdskFix.reason, caps.canChkdskFix.supported, false, false, false},
        {L"QUẢN LÝ PHÂN VÙNG", L"", false, false, true, true},
        {isUnalloc ? L"Tạo phân vùng mới…" : L"Chia ổ đĩa…", caps.canSplit.reason, caps.canSplit.supported, false, false, false},
        {L"Gộp / Mở rộng ổ đĩa…", caps.canMerge.reason, caps.canMerge.supported, false, false, false},
        {L"Đổi nhãn ổ đĩa…", renameReason, canRename, false, false, false},
        {L"Đổi ký tự ổ (D–Z)…", caps.canChangeLetter.reason, caps.canChangeLetter.supported, false, false, false},
        {L"Định dạng an toàn…", caps.canFormat.reason, caps.canFormat.supported, true, false, false},
        {L"Thuộc tính phân vùng", !isUnalloc && !seg.isPendingPreview ? L"" : L"Không khả dụng", !isUnalloc && !seg.isPendingPreview, false, false, false},
    }};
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

ID2D1LinearGradientBrush* CreateVertBrush(ID2D1RenderTarget* rt,
                                          const D2D1_COLOR_F& c0,
                                          const D2D1_COLOR_F& c1) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {{0.0f, c0}, {1.0f, c1}};
    ComScoped<ID2D1GradientStopCollection> sc;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &sc.ptr)) || !sc.ptr) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const auto props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, 1.0f));
    if (FAILED(rt->CreateLinearGradientBrush(props, sc.ptr, &br))) {
        return nullptr;
    }
    return br;
}

void FillRoundRectCached(const UiResources& ui,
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

// Soft 2-layer elevation stroke + gradient card surface (pure Direct2D, ZERO PushLayer!)
void DrawCardShadowAndSurface(const UiResources& ui,
                              ID2D1LinearGradientBrush* brCardBg,
                              const D2D1_RECT_F& rect,
                              float radius = kCardRadius) noexcept {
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
    FillRoundRectCached(ui, brCardBg, rect, radius, Theme::TURBO_PRO_CARD_TOP);
    draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
    if (rect.right - rect.left > radius * 2.0f) {
        draw::DrawLine(ui, rect.left + radius, rect.top + 1.0f, rect.right - radius, rect.top + 1.0f,
                       Theme::TURBO_CARD_TOP_HIGHLIGHT, 1.0f);
    }
}

// ============================================================================
// Crisp Zero-Allocation Direct2D Vector Icons (1.6f stroke, ZERO lightning!)
// ============================================================================

void DrawDiskDriveIcon(const UiResources& ui,
                       const D2D1_RECT_F& r,
                       const D2D1_COLOR_F& col,
                       ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    ui.brush->SetColor(c);
    const D2D1_RECT_F body = D2D1::RectF(cx - 7.0f, cy - 5.2f, cx + 7.0f, cy + 5.2f);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(body, 2.2f, 2.2f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 6.4f, cy + 1.4f), D2D1::Point2F(cx + 6.4f, cy + 1.4f),
                    ui.brush, 1.3f, ss);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 3.8f, cy + 3.3f), 1.1f, 1.1f), ui.brush);
    ui.rt->DrawLine(D2D1::Point2F(cx - 4.2f, cy + 3.3f), D2D1::Point2F(cx - 0.8f, cy + 3.3f),
                    ui.brush, 1.3f, ss);
}

void DrawUndoIcon(const UiResources& ui,
                  const D2D1_RECT_F& r,
                  const D2D1_COLOR_F& col,
                  ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    ui.brush->SetColor(c);
    ui.rt->DrawLine(D2D1::Point2F(cx - 5.2f, cy - 1.5f), D2D1::Point2F(cx + 2.4f, cy - 1.5f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + 2.4f, cy - 1.5f), D2D1::Point2F(cx + 4.8f, cy + 0.8f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + 4.8f, cy + 0.8f), D2D1::Point2F(cx + 2.4f, cy + 3.4f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + 2.4f, cy + 3.4f), D2D1::Point2F(cx - 2.0f, cy + 3.4f), ui.brush, 1.5f, ss);
    // Arrowhead left
    ui.rt->DrawLine(D2D1::Point2F(cx - 5.2f, cy - 1.5f), D2D1::Point2F(cx - 2.2f, cy - 4.3f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 5.2f, cy - 1.5f), D2D1::Point2F(cx - 2.2f, cy + 1.3f), ui.brush, 1.5f, ss);
}

void DrawRedoIcon(const UiResources& ui,
                  const D2D1_RECT_F& r,
                  const D2D1_COLOR_F& col,
                  ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    ui.brush->SetColor(c);
    ui.rt->DrawLine(D2D1::Point2F(cx + 5.2f, cy - 1.5f), D2D1::Point2F(cx - 2.4f, cy - 1.5f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 2.4f, cy - 1.5f), D2D1::Point2F(cx - 4.8f, cy + 0.8f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 4.8f, cy + 0.8f), D2D1::Point2F(cx - 2.4f, cy + 3.4f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 2.4f, cy + 3.4f), D2D1::Point2F(cx + 2.0f, cy + 3.4f), ui.brush, 1.5f, ss);
    // Arrowhead right
    ui.rt->DrawLine(D2D1::Point2F(cx + 5.2f, cy - 1.5f), D2D1::Point2F(cx + 2.2f, cy - 4.3f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + 5.2f, cy - 1.5f), D2D1::Point2F(cx + 2.2f, cy + 1.3f), ui.brush, 1.5f, ss);
}

void DrawCloseXIcon(const UiResources& ui,
                    const D2D1_RECT_F& r,
                    const D2D1_COLOR_F& col,
                    ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    constexpr float d = 4.2f;
    ui.brush->SetColor(c);
    ui.rt->DrawLine(D2D1::Point2F(cx - d, cy - d), D2D1::Point2F(cx + d, cy + d), ui.brush, 1.6f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + d, cy - d), D2D1::Point2F(cx - d, cy + d), ui.brush, 1.6f, ss);
}

void DrawCheckIcon(const UiResources& ui,
                   const D2D1_RECT_F& r,
                   const D2D1_COLOR_F& col,
                   ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    ui.brush->SetColor(c);
    ui.rt->DrawLine(D2D1::Point2F(cx - 4.6f, cy + 0.4f), D2D1::Point2F(cx - 1.2f, cy + 3.8f), ui.brush, 1.8f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 1.2f, cy + 3.8f), D2D1::Point2F(cx + 5.0f, cy - 3.6f), ui.brush, 1.8f, ss);
}

void DrawSplitIcon(const UiResources& ui,
                   const D2D1_RECT_F& r,
                   const D2D1_COLOR_F& col,
                   ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    ui.brush->SetColor(c);
    ui.rt->DrawRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(cx - 6.4f, cy - 4.4f, cx + 6.4f, cy + 4.4f), 1.8f, 1.8f),
        ui.brush, 1.4f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx, cy - 6.0f), D2D1::Point2F(cx, cy + 6.0f), ui.brush, 1.5f, ss);
}

void DrawPlusIcon(const UiResources& ui,
                  const D2D1_RECT_F& r,
                  const D2D1_COLOR_F& col,
                  ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    ui.brush->SetColor(c);
    ui.rt->DrawLine(D2D1::Point2F(cx - 4.8f, cy), D2D1::Point2F(cx + 4.8f, cy), ui.brush, 1.6f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx, cy - 4.8f), D2D1::Point2F(cx, cy + 4.8f), ui.brush, 1.6f, ss);
}

void DrawMergeIcon(const UiResources& ui,
                   const D2D1_RECT_F& r,
                   const D2D1_COLOR_F& col,
                   ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    ui.brush->SetColor(c);
    // Horizontal expand arrows <->
    ui.rt->DrawLine(D2D1::Point2F(cx - 5.6f, cy), D2D1::Point2F(cx + 5.6f, cy), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 5.6f, cy), D2D1::Point2F(cx - 2.6f, cy - 3.0f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 5.6f, cy), D2D1::Point2F(cx - 2.6f, cy + 3.0f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + 5.6f, cy), D2D1::Point2F(cx + 2.6f, cy - 3.0f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + 5.6f, cy), D2D1::Point2F(cx + 2.6f, cy + 3.0f), ui.brush, 1.5f, ss);
}

void DrawTagIcon(const UiResources& ui,
                 const D2D1_RECT_F& r,
                 const D2D1_COLOR_F& col,
                 ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    ui.brush->SetColor(c);
    // Pencil/edit bar glyph
    ui.rt->DrawLine(D2D1::Point2F(cx - 4.4f, cy + 4.4f), D2D1::Point2F(cx + 3.6f, cy - 3.6f), ui.brush, 1.6f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + 1.8f, cy - 5.2f), D2D1::Point2F(cx + 5.2f, cy - 1.8f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 5.2f, cy + 5.2f), D2D1::Point2F(cx - 1.8f, cy + 4.6f), ui.brush, 1.4f, ss);
}

void DrawRefreshIcon(const UiResources& ui,
                     const D2D1_RECT_F& r,
                     const D2D1_COLOR_F& col,
                     ID2D1StrokeStyle* ss) noexcept {
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    if (!ui.rt || !ui.brush || c.a <= 0.001f) {
        return;
    }
    const float cx = (r.left + r.right) * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    ui.brush->SetColor(c);
    ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 4.8f, 4.8f), ui.brush, 1.4f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + 2.4f, cy - 5.2f), D2D1::Point2F(cx + 5.4f, cy - 2.6f), ui.brush, 1.5f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + 5.4f, cy - 2.6f), D2D1::Point2F(cx + 2.0f, cy - 1.6f), ui.brush, 1.5f, ss);
}

struct SegmentPalette {
    D2D1_COLOR_F bg;
    D2D1_COLOR_F border;
    D2D1_COLOR_F fill;
    D2D1_COLOR_F badgeBg;
    D2D1_COLOR_F badgeText;
    bool dashed = false;
};

SegmentPalette GetSegmentPalette(const PartitionSegment& seg) noexcept {
    if (seg.isPendingPreview) {
        return {
            Theme::PART_PENDING_BG,
            Theme::PART_PENDING_BORDER,
            Theme::PART_PENDING_BORDER,
            Theme::STATUS_OK_BG,
            Theme::STATUS_OK,
            false
        };
    }
    switch (seg.role) {
        case PartitionRole::OS:
            return {
                Theme::PART_OS_BG,
                Theme::PART_OS_BORDER,
                Theme::PART_OS_FILL,
                Theme::ACCENT_SOFT_BG,
                Theme::ACCENT_TEXT,
                false
            };
        case PartitionRole::Data:
            return {
                Theme::PART_DATA_BG,
                Theme::PART_DATA_BORDER,
                Theme::PART_DATA_FILL,
                Theme::PART_DATA_BG,
                Theme::ACCENT_TEXT,
                false
            };
        case PartitionRole::Unallocated:
            return {
                Theme::PART_UNALLOC_BG,
                Theme::PART_UNALLOC_BORDER,
                Theme::PART_EFI_FILL,
                Theme::BADGE_DISABLED_BG,
                Theme::BADGE_DISABLED_TEXT,
                true
            };
        case PartitionRole::Efi:
        case PartitionRole::Recovery:
        case PartitionRole::Msr:
        default:
            return {
                Theme::PART_EFI_BG,
                Theme::PART_EFI_BORDER,
                Theme::PART_EFI_FILL,
                Theme::BADGE_SYS_BG,
                Theme::BADGE_SYS_TEXT,
                false
            };
    }
}

std::wstring SegmentShortBadge(const PartitionSegment& seg) {
    if (seg.driveLetter != 0) {
        return std::wstring(1, seg.driveLetter) + L":";
    }
    switch (seg.role) {
        case PartitionRole::Efi:
            return L"EFI";
        case PartitionRole::Msr:
            return L"MSR";
        case PartitionRole::Recovery:
            return L"RE";
        case PartitionRole::Unallocated:
            return L"—";
        default:
            return L"D" + std::to_wstring(seg.diskIndex);
    }
}

std::wstring SegmentDisplayName(const PartitionSegment& seg) {
    if (seg.role == PartitionRole::Unallocated) {
        return L"Chưa phân bổ";
    }
    if (!seg.label.empty()) {
        if (seg.driveLetter != 0) {
            return std::wstring(1, seg.driveLetter) + L": " + seg.label;
        }
        return seg.label;
    }
    if (seg.driveLetter != 0) {
        return std::wstring(1, seg.driveLetter) + L": Local Disk";
    }
    if (seg.role == PartitionRole::Efi) {
        return L"EFI System";
    }
    if (seg.role == PartitionRole::Msr) {
        return L"MSR";
    }
    if (seg.role == PartitionRole::Recovery) {
        return L"Recovery";
    }
    return L"Phân vùng #" + std::to_wstring(seg.partitionNumber);
}

std::wstring SegmentStatusColumnText(const PartitionSegment& seg) {
    if (seg.isPendingPreview) {
        return L"Chờ áp dụng";
    }
    switch (seg.role) {
        case PartitionRole::Efi:
            return L"EFI Hệ thống (Khóa)";
        case PartitionRole::Msr:
            return L"Dự trữ MSR (Khóa)";
        case PartitionRole::Recovery:
            return L"Khôi phục (Khóa)";
        case PartitionRole::OS:
            return L"Hệ điều hành (Khóa xóa)";
        case PartitionRole::Unallocated:
            return L"Chưa phân bổ";
        case PartitionRole::Data:
        default:
            return seg.isLocked ? L"Khóa bảo vệ (Dynamic)" : L"Phân vùng dữ liệu";
    }
}

// Compute proportional segment rects guaranteeing minWidth per segment without overflow
std::vector<D2D1_RECT_F> ComputeProportionalSegmentRects(
    const D2D1_RECT_F& barRect,
    const std::vector<PartitionSegment>& segments) {
    std::vector<D2D1_RECT_F> rects;
    const size_t n = segments.size();
    if (n == 0 || barRect.right <= barRect.left) {
        return rects;
    }

    const float totalW = barRect.right - barRect.left;
    const float gapTotal = (n > 1) ? (kSegmentGap * static_cast<float>(n - 1)) : 0.0f;
    const float usableW = (std::max)(24.0f, totalW - gapTotal);
    const float effMinW = (static_cast<float>(n) * kMinSegmentWidth <= usableW)
                              ? kMinSegmentWidth
                              : (std::max)(20.0f, usableW / static_cast<float>(n));

    uint64_t totalBytes = 0;
    for (const auto& s : segments) {
        totalBytes += (std::max)(s.sizeBytes, 1ULL);
    }
    if (totalBytes == 0) {
        totalBytes = 1;
    }

    std::vector<float> widths(n, effMinW);
    std::vector<bool> pinned(n, false);

    // Iterative water-filling distribution: pin segments below effMinW, redistribute surplus
    for (size_t iter = 0; iter <= n; ++iter) {
        float pinnedSum = 0.0f;
        double freeWeightSum = 0.0;
        for (size_t i = 0; i < n; ++i) {
            if (pinned[i]) {
                pinnedSum += widths[i];
            } else {
                freeWeightSum += static_cast<double>((std::max)(segments[i].sizeBytes, 1ULL));
            }
        }

        const float remainW = (std::max)(0.0f, usableW - pinnedSum);
        bool pinnedAny = false;
        for (size_t i = 0; i < n; ++i) {
            if (pinned[i]) {
                continue;
            }
            const double weight = static_cast<double>((std::max)(segments[i].sizeBytes, 1ULL));
            const float w = (freeWeightSum > 0.0)
                                ? static_cast<float>(static_cast<double>(remainW) * (weight / freeWeightSum))
                                : effMinW;
            if (w < effMinW) {
                widths[i] = effMinW;
                pinned[i] = true;
                pinnedAny = true;
            } else {
                widths[i] = w;
            }
        }
        if (!pinnedAny) {
            break;
        }
    }

    rects.reserve(n);
    float x = barRect.left;
    for (size_t i = 0; i < n; ++i) {
        const float right = (i + 1 == n)
                                ? barRect.right
                                : (std::min)(barRect.right, x + std::round(widths[i]));
        rects.push_back(D2D1::RectF(x, barRect.top, (std::max)(x + 8.0f, right), barRect.bottom));
        x = right + kSegmentGap;
    }
    return rects;
}

bool IsSsdDisk(const PhysicalDiskInfo& disk) noexcept {
    return ::_wcsicmp(disk.mediaType.c_str(), L"SSD") == 0 ||
           ::_wcsicmp(disk.busType.c_str(), L"NVMe") == 0;
}

} // namespace

// ============================================================================
// Construction / Destruction / Public State Updaters
// ============================================================================

PartitionView::PartitionView() = default;

PartitionView::~PartitionView() {
    ReleaseCachedResources();
}

void PartitionView::SetCallbacks(PartitionViewCallbacks cbs) {
    cbs_ = std::move(cbs);
}

void PartitionView::SetDisks(const std::vector<PhysicalDiskInfo>& disks) {
    disks_ = disks;
    if (selectedDiskIdx_ >= disks_.size()) {
        selectedDiskIdx_ = 0;
    }
    RebuildPreviewDisk();
    ClampSelection();
}

void PartitionView::SetBusy(bool busy, const std::wstring& statusText) {
    busy_ = busy;
    busyText_ = statusText;
    if (busy_) {
        sliderDragging_ = false;
    }
}

void PartitionView::ClearQueueAfterApply() {
    queue_.Clear();
    CloseModal();
    RebuildPreviewDisk();
    ClampSelection();
}

bool PartitionView::IsModalOpen() const noexcept {
    return modalKind_ != ModalKind::None || ctxMenuOpen_;
}

void PartitionView::OpenSplitModalForSelected() {
    if (busy_ || !hasDisk_ || previewDisk_.segments.empty()) {
        return;
    }

    ClampSelection();
    const PartitionSegment& cur = previewDisk_.segments[selectedSegIdx_];

    uint64_t maxShrink = 0;
    std::wstring reason;
    if (PartitionSafetyGuard::CanSplit(cur, maxShrink, reason)) {
        OpenSplitModal();
        return;
    }
    if (cur.role == PartitionRole::Unallocated &&
        PartitionSafetyGuard::CanCreateFromUnallocated(cur, reason)) {
        OpenCreateModal();
        return;
    }

    // Fallback: select the first splittable segment on current disk and open Split modal
    for (size_t i = 0; i < previewDisk_.segments.size(); ++i) {
        if (PartitionSafetyGuard::CanSplit(previewDisk_.segments[i], maxShrink, reason)) {
            selectedSegIdx_ = i;
            OpenSplitModal();
            return;
        }
    }
}

void PartitionView::RebuildPreviewDisk() {
    if (disks_.empty()) {
        hasDisk_ = false;
        previewDisk_ = PhysicalDiskInfo{};
        return;
    }
    if (selectedDiskIdx_ >= disks_.size()) {
        selectedDiskIdx_ = 0;
    }
    hasDisk_ = true;
    previewDisk_ = PartitionEngine::BuildPreviewDisk(disks_[selectedDiskIdx_], queue_.Items());
}

void PartitionView::ClampSelection() {
    if (!hasDisk_ || previewDisk_.segments.empty()) {
        selectedSegIdx_ = 0;
        tableScrollY_ = 0.0f;
        return;
    }
    if (selectedSegIdx_ >= previewDisk_.segments.size()) {
        selectedSegIdx_ = 0;
    }
}

PartitionView::ToolbarEnableState PartitionView::EvaluateToolbarState() const noexcept {
    ToolbarEnableState en{};
    en.canRescan = !busy_;
    if (busy_) {
        return en;
    }

    en.canUndo = queue_.CanUndo();
    en.canRedo = queue_.CanRedo();
    en.canClear = !queue_.Empty();
    en.canApply = !queue_.Empty();

    if (!hasDisk_ || selectedSegIdx_ >= previewDisk_.segments.size()) {
        return en;
    }

    const PartitionSegment& seg = previewDisk_.segments[selectedSegIdx_];
    std::wstring reason;
    uint64_t maxVal = 0;

    if (seg.role == PartitionRole::Unallocated) {
        en.isCreateMode = true;
        en.canSplitOrCreate = PartitionSafetyGuard::CanCreateFromUnallocated(seg, reason);
    } else {
        en.isCreateMode = false;
        en.canSplitOrCreate = PartitionSafetyGuard::CanSplit(seg, maxVal, reason);
    }

    en.canMerge = PartitionSafetyGuard::CanExtendMerge(previewDisk_, selectedSegIdx_, maxVal, reason);
    en.canRename = PartitionSafetyGuard::CanRename(seg, reason);

    // Clean & TRIM applies to mounted real OS/Data partitions (not unsaved preview-only partitions)
    en.canCleanTrim =
        !seg.isPendingPreview &&
        (seg.role == PartitionRole::OS || seg.role == PartitionRole::Data) &&
        seg.driveLetter != 0;

    return en;
}

// ============================================================================
// Cached Device Resources
// ============================================================================

void PartitionView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (!ui.rt || !ui.factory) {
        return;
    }

    if (!roundStrokeStyle_) {
        const auto props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
        ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStrokeStyle_);
    }

    if (!dashedStrokeStyle_) {
        const float dashes[2] = {4.0f, 3.0f};
        const auto props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND,
            10.0f, D2D1_DASH_STYLE_CUSTOM, 0.0f);
        ui.factory->CreateStrokeStyle(props, dashes, 2, &dashedStrokeStyle_);
    }

    if (ui.dw) {
        if (!fontHeader20Bold_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_BOLD,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    20.5f, L"vi-VN", &fontHeader20Bold_);
        }
        if (!fontCardHead14Bold_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_BOLD,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    14.0f, L"vi-VN", &fontCardHead14Bold_);
        }
        if (!fontBtn12Semi_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    12.0f, L"vi-VN", &fontBtn12Semi_);
        }
        if (!fontRow125Med_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_MEDIUM,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    12.5f, L"vi-VN", &fontRow125Med_);
        }
        if (!fontMicro105_) {
            ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_MEDIUM,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    10.5f, L"vi-VN", &fontMicro105_);
        }
    }

    if (cachedRt_ != ui.rt) {
        SafeRelease(brCardBg_);
        SafeRelease(brPrimaryBtn_);
        SafeRelease(brPrimaryBtnHover_);
        SafeRelease(brPrimaryBtnPress_);
        SafeRelease(brIceBtn_);
        SafeRelease(brIceBtnHover_);
        brushesReady_ = false;
        cachedRt_ = ui.rt;
    }

    if (!brushesReady_) {
        brCardBg_ = CreateVertBrush(ui.rt, Theme::TURBO_PRO_CARD_TOP, Theme::TURBO_PRO_CARD_BOT);
        brPrimaryBtn_ = CreateVertBrush(ui.rt, Theme::BTN_PRIMARY_TOP, Theme::BTN_PRIMARY_BOTTOM);
        brPrimaryBtnHover_ = CreateVertBrush(ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
        brPrimaryBtnPress_ = CreateVertBrush(ui.rt, Theme::BTN_PRIMARY_PRESSED_TOP, Theme::BTN_PRIMARY_PRESSED_BOTTOM);
        brIceBtn_ = CreateVertBrush(ui.rt, Theme::TURBO_PURGE_ICE_TOP, Theme::TURBO_PURGE_ICE_BOT);
        brIceBtnHover_ = CreateVertBrush(ui.rt, Theme::TURBO_PURGE_ICE_HOVER_TOP, Theme::TURBO_PURGE_ICE_HOVER_BOT);
        brushesReady_ = true;
    }
}

void PartitionView::ReleaseCachedResources() noexcept {
    cachedRt_ = nullptr;
    SafeRelease(roundStrokeStyle_);
    SafeRelease(dashedStrokeStyle_);
    SafeRelease(fontHeader20Bold_);
    SafeRelease(fontCardHead14Bold_);
    SafeRelease(fontBtn12Semi_);
    SafeRelease(fontRow125Med_);
    SafeRelease(fontMicro105_);
    SafeRelease(brCardBg_);
    SafeRelease(brPrimaryBtn_);
    SafeRelease(brPrimaryBtnHover_);
    SafeRelease(brPrimaryBtnPress_);
    SafeRelease(brIceBtn_);
    SafeRelease(brIceBtnHover_);
    brushesReady_ = false;
}

void PartitionView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

void PartitionView::OnDeactivate() {
    hover_ = {};
    pressed_ = {};
    sliderDragging_ = false;
    ctxMenuOpen_ = false;
}

// ============================================================================
// Layout Computation (100% Dynamic from bounds — 1260x780 & clamped screens)
// ============================================================================

PartitionView::LayoutMetrics PartitionView::ComputeLayout(const D2D1_RECT_F& bounds) const {
    LayoutMetrics m{};
    const float extraInsetX = (bounds.left < 10.0f) ? kMarginX : (std::max)(0.0f, kMarginX - bounds.left);
    const float x0 = bounds.left + extraInsetX;
    const float x1 = (std::max)(x0 + 560.0f, bounds.right - extraInsetX);
    const float innerW = x1 - x0;
    const float y0 = bounds.top;
    const float bodyBottom = (std::max)(y0 + 380.0f, bounds.bottom - kViewportBottomMargin);
    const float availH = (std::max)(320.0f, bodyBottom - y0);

    // 1. Header (h = 34px)
    m.headerRect = D2D1::RectF(x0, y0, x1, y0 + 34.0f);
    {
        const float pillH = 26.0f;
        const float pTop = y0 + (34.0f - pillH) * 0.5f;
        float rightCursor = x1;

        if (disks_.size() > 1) {
            m.diskPillCount = static_cast<int>(
                (std::min)(disks_.size(), static_cast<size_t>(kMaxDiskSwitchPills)));
            const float diskPillW = 64.0f;
            for (int i = m.diskPillCount - 1; i >= 0; --i) {
                m.diskPillRects[static_cast<size_t>(i)] =
                    D2D1::RectF(rightCursor - diskPillW, pTop, rightCursor, pTop + pillH);
                rightCursor -= (diskPillW + 6.0f);
            }
            rightCursor -= 4.0f;
        }

        const float countPillW = 152.0f;
        m.countPillRect = D2D1::RectF(rightCursor - countPillW, pTop, rightCursor, pTop + pillH);
    }

    // 2. Action Toolbar Card (h = 46px, dynamically scaled so buttons fit cleanly at any width)
    const float toolbarTop = m.headerRect.bottom + 6.0f;
    m.toolbarCard = D2D1::RectF(x0, toolbarTop, x1, toolbarTop + 46.0f);
    {
        const float btnH = 30.0f;
        const float bTop = m.toolbarCard.top + (46.0f - btnH) * 0.5f;
        const float bBot = bTop + btnH;

        // Base combined button widths = 844px + 7*6 gaps + 24 pad + 28 divider = 938px
        const float gap = (innerW >= 1040.0f) ? 7.0f : 5.0f;
        const float padX = 12.0f;
        constexpr float kBaseSum = 86.0f + 78.0f + 82.0f + 114.0f + 106.0f + 98.0f + 88.0f + 108.0f + 86.0f;
        const float availBtnW = (std::max)(480.0f, innerW - padX * 2.0f - gap * 7.0f - 28.0f);
        const float scale = (std::clamp)(availBtnW / kBaseSum, 0.72f, 1.08f);
        auto sw = [scale](float base) noexcept { return std::floor(base * scale); };

        float lx = m.toolbarCard.left + padX;
        m.btnUndo = D2D1::RectF(lx, bTop, lx + sw(86.0f), bBot);
        lx = m.btnUndo.right + gap;
        m.btnRedo = D2D1::RectF(lx, bTop, lx + sw(78.0f), bBot);
        lx = m.btnRedo.right + gap;
        m.btnClear = D2D1::RectF(lx, bTop, lx + sw(82.0f), bBot);
        lx = m.btnClear.right + gap;
        m.btnApply = D2D1::RectF(lx, bTop, lx + sw(114.0f), bBot);

        // Right-aligned: only 1 clean "Làm mới" button (all partition ops live cleanly in right-click menu)
        const float rx = m.toolbarCard.right - padX;
        m.btnRescan = D2D1::RectF(rx - 96.0f, bTop, rx, bBot);
        m.btnCleanTrim = D2D1::RectF(0, 0, 0, 0);
        m.btnRename = D2D1::RectF(0, 0, 0, 0);
        m.btnMerge = D2D1::RectF(0, 0, 0, 0);
        m.btnSplitOrCreate = D2D1::RectF(0, 0, 0, 0);
        m.toolbarDividerX = m.btnRescan.left - 12.0f;
    }

    // 3. Visual Disk Map Card (scales gently with availH)
    const float mapTop = m.toolbarCard.bottom + 8.0f;
    const float mapCardH = (availH >= 590.0f) ? 124.0f : ((availH >= 510.0f) ? 116.0f : 110.0f);
    m.mapCard = D2D1::RectF(x0, mapTop, x1, mapTop + mapCardH);
    m.mapBarRect = D2D1::RectF(
        m.mapCard.left + 14.0f,
        m.mapCard.top + 46.0f,
        m.mapCard.right - 14.0f,
        m.mapCard.bottom - 10.0f);
    if (hasDisk_ && !previewDisk_.segments.empty()) {
        m.mapSegRects = ComputeProportionalSegmentRects(m.mapBarRect, previewDisk_.segments);
    }

    // 4. Partition Details Table Card (fills cleanly down to bodyBottom with >= 100px clearance above BottomDock)
    const float tableTop = m.mapCard.bottom + 8.0f;
    const float tableBottom = (std::max)(tableTop + 160.0f, bodyBottom);
    m.tableCard = D2D1::RectF(x0, tableTop, x1, tableBottom);
    m.tableHeaderRect = D2D1::RectF(
        m.tableCard.left + 1.0f,
        m.tableCard.top + 36.0f,
        m.tableCard.right - 1.0f,
        m.tableCard.top + 64.0f);
    m.tableBodyRect = D2D1::RectF(
        m.tableCard.left + 1.0f,
        m.tableHeaderRect.bottom,
        m.tableCard.right - 1.0f,
        (std::max)(m.tableHeaderRect.bottom + 46.0f, m.tableCard.bottom - 6.0f));
    m.tableRowHeight = kTableRowHeight;

    const float contentH = hasDisk_
                               ? (static_cast<float>(previewDisk_.segments.size()) * m.tableRowHeight)
                               : 0.0f;
    const float viewH = m.tableBodyRect.bottom - m.tableBodyRect.top;
    m.tableMaxScroll = (std::max)(0.0f, contentH - viewH);

    // 4c. Right-click Context Menu (clamped cleanly inside viewport bounds, grouped cleanly)
    if (ctxMenuOpen_) {
        constexpr float kCtxW = 312.0f;
        constexpr float kCtxItemH = 28.0f;
        constexpr float kCtxHeaderH = 22.0f;
        constexpr float kCtxPad = 6.0f;
        float kCtxH = kCtxPad * 2.0f;
        for (int i = 0; i < kContextMenuItemCount; ++i) {
            kCtxH += (i == 4 || i == 8) ? kCtxHeaderH : kCtxItemH;
        }
        float left = ctxMenuX_;
        float top = ctxMenuY_;
        if (left + kCtxW > x1) {
            left = (std::max)(x0, x1 - kCtxW);
        }
        if (top + kCtxH > bodyBottom) {
            top = (std::max)(y0, bodyBottom - kCtxH);
        }
        m.ctxMenuRect = D2D1::RectF(left, top, left + kCtxW, top + kCtxH);
        float iy = top + kCtxPad;
        for (int i = 0; i < kContextMenuItemCount; ++i) {
            const float ih = (i == 4 || i == 8) ? kCtxHeaderH : kCtxItemH;
            m.ctxItemRects[static_cast<size_t>(i)] =
                D2D1::RectF(left + kCtxPad, iy, left + kCtxW - kCtxPad, iy + ih);
            iy += ih;
        }
    }

    // 5. Active Modal Card Layout (100% dynamically centered & clamped inside bounds)
    if (modalKind_ != ModalKind::None) {
        float baseW = 520.0f;
        float baseH = 356.0f;
        switch (modalKind_) {
            case ModalKind::Split:
                baseW = 540.0f;
                baseH = 372.0f;
                break;
            case ModalKind::Create:
                baseW = 540.0f;
                baseH = 360.0f;
                break;
            case ModalKind::Merge:
                baseW = 500.0f;
                baseH = 268.0f;
                break;
            case ModalKind::Rename:
                baseW = 480.0f;
                baseH = 252.0f;
                break;
            case ModalKind::ConfirmApply:
                baseW = 564.0f;
                baseH = 356.0f;
                break;
            case ModalKind::Format:
                baseW = 524.0f;
                baseH = 352.0f;
                break;
            case ModalKind::ChangeLetter:
                baseW = 488.0f;
                baseH = 266.0f;
                break;
            case ModalKind::Properties:
                baseW = 510.0f;
                baseH = 326.0f;
                break;
            case ModalKind::None:
                break;
        }

        const float mw = (std::min)(baseW, (std::max)(420.0f, innerW - 40.0f));
        const float mh = (std::min)(baseH, (std::max)(230.0f, availH - 20.0f));
        const float cx = (x0 + x1) * 0.5f;
        const float cy = (y0 + bodyBottom) * 0.5f;
        m.modalCard = D2D1::RectF(
            std::round(cx - mw * 0.5f),
            std::round(cy - mh * 0.5f),
            std::round(cx + mw * 0.5f),
            std::round(cy + mh * 0.5f));

        m.modalCloseBtn = D2D1::RectF(
            m.modalCard.right - 40.0f,
            m.modalCard.top + 14.0f,
            m.modalCard.right - 14.0f,
            m.modalCard.top + 40.0f);

        const float footTop = m.modalCard.bottom - 52.0f;
        const float footBot = m.modalCard.bottom - 16.0f;
        const float confirmW = (modalKind_ == ModalKind::ConfirmApply) ? 168.0f : 176.0f;
        m.modalConfirmBtn = D2D1::RectF(
            m.modalCard.right - 18.0f - confirmW, footTop, m.modalCard.right - 18.0f, footBot);
        m.modalCancelBtn = D2D1::RectF(
            m.modalConfirmBtn.left - 10.0f - 88.0f, footTop, m.modalConfirmBtn.left - 10.0f, footBot);

        if (modalKind_ == ModalKind::Split || modalKind_ == ModalKind::Create) {
            const float sliderY = (modalKind_ == ModalKind::Split)
                                      ? (m.modalCard.top + 114.0f)
                                      : (m.modalCard.top + 104.0f);
            m.modalSliderTrack = D2D1::RectF(
                m.modalCard.left + 22.0f, sliderY, m.modalCard.right - 22.0f, sliderY + 8.0f);
            m.modalSliderHitRect = D2D1::RectF(
                m.modalSliderTrack.left - 8.0f, sliderY - 12.0f,
                m.modalSliderTrack.right + 8.0f, sliderY + 20.0f);

            const float cardInnerW = (m.modalCard.right - m.modalCard.left) - 44.0f;
            const int maxFitLetters = (std::max)(1, static_cast<int>((cardInnerW + 5.0f) / 40.0f));
            const float letterY = (modalKind_ == ModalKind::Split)
                                      ? (m.modalCard.top + 206.0f)
                                      : (m.modalCard.top + 194.0f);
            m.modalLetterCount = static_cast<int>(
                (std::min)(modalAvailLetters_.size(),
                           static_cast<size_t>((std::min)(kMaxLetterPills, maxFitLetters))));
            float lx = m.modalCard.left + 22.0f;
            for (int i = 0; i < m.modalLetterCount; ++i) {
                m.modalLetterRects[static_cast<size_t>(i)] =
                    D2D1::RectF(lx, letterY, lx + 35.0f, letterY + 26.0f);
                lx += 40.0f;
            }

            const float inputY = letterY + 52.0f;
            constexpr float kChipW = 58.0f;
            constexpr float kChipGap = 5.0f;
            const float chipsTotalW = kChipW * static_cast<float>(kQuickChipCount) +
                                      kChipGap * static_cast<float>(kQuickChipCount - 1);
            float chipX = m.modalCard.right - 22.0f - chipsTotalW;
            for (int i = 0; i < kQuickChipCount; ++i) {
                m.modalQuickChipRects[static_cast<size_t>(i)] =
                    D2D1::RectF(chipX, inputY + 3.0f, chipX + kChipW, inputY + 31.0f);
                chipX += kChipW + kChipGap;
            }
            m.modalInputRect = D2D1::RectF(
                m.modalCard.left + 22.0f,
                inputY,
                (std::max)(m.modalCard.left + 140.0f, m.modalQuickChipRects[0].left - 10.0f),
                inputY + 34.0f);
        } else if (modalKind_ == ModalKind::Rename) {
            const float inputY = m.modalCard.top + 106.0f;
            m.modalInputRect = D2D1::RectF(
                m.modalCard.left + 22.0f, inputY, m.modalCard.right - 22.0f, inputY + 36.0f);

            float chipX = m.modalCard.left + 22.0f;
            const float chipY = inputY + 46.0f;
            for (int i = 0; i < kQuickChipCount; ++i) {
                m.modalQuickChipRects[static_cast<size_t>(i)] =
                    D2D1::RectF(chipX, chipY, chipX + 68.0f, chipY + 26.0f);
                chipX += 76.0f;
            }
        } else if (modalKind_ == ModalKind::ConfirmApply) {
            m.modalListRect = D2D1::RectF(
                m.modalCard.left + 20.0f,
                m.modalCard.top + 66.0f,
                m.modalCard.right - 20.0f,
                m.modalCard.bottom - 118.0f);
        } else if (modalKind_ == ModalKind::Format) {
            const float fsY = m.modalCard.top + 148.0f;
            float fx = m.modalCard.left + 22.0f;
            for (int i = 0; i < kQuickChipCount; ++i) {
                m.modalFsChipRects[static_cast<size_t>(i)] =
                    D2D1::RectF(fx, fsY, fx + 82.0f, fsY + 28.0f);
                fx += 90.0f;
            }
            const float inputY = fsY + 56.0f;
            m.modalInputRect = D2D1::RectF(
                m.modalCard.left + 22.0f, inputY, m.modalCard.right - 22.0f, inputY + 34.0f);
            float chipX = m.modalCard.left + 22.0f;
            const float chipY = inputY + 42.0f;
            for (int i = 0; i < kQuickChipCount; ++i) {
                m.modalQuickChipRects[static_cast<size_t>(i)] =
                    D2D1::RectF(chipX, chipY, chipX + 68.0f, chipY + 25.0f);
                chipX += 76.0f;
            }
        } else if (modalKind_ == ModalKind::ChangeLetter) {
            const float cardInnerW = (m.modalCard.right - m.modalCard.left) - 44.0f;
            const int maxFitLetters = (std::max)(1, static_cast<int>((cardInnerW + 5.0f) / 40.0f));
            const float letterY = m.modalCard.top + 126.0f;
            m.modalLetterCount = static_cast<int>(
                (std::min)(modalAvailLetters_.size(),
                           static_cast<size_t>((std::min)(kMaxLetterPills, maxFitLetters))));
            float lx = m.modalCard.left + 22.0f;
            for (int i = 0; i < m.modalLetterCount; ++i) {
                m.modalLetterRects[static_cast<size_t>(i)] =
                    D2D1::RectF(lx, letterY, lx + 35.0f, letterY + 28.0f);
                lx += 40.0f;
            }
        }
    }

    return m;
}

// ============================================================================
// Hit Testing
// ============================================================================

PartitionView::HitResult PartitionView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    // Modal strictly intercepts all pointer events when open
    if (modalKind_ != ModalKind::None) {
        if (!busy_) {
            if (draw::PointInRect(x, y, m.modalCloseBtn)) {
                return {HitKind::ModalClose, 0};
            }
            if (!busy_ && draw::PointInRect(x, y, m.modalCancelBtn) &&
                modalKind_ != ModalKind::Properties) {
                return {HitKind::ModalCancel, 0};
            }
            if ((modalKind_ != ModalKind::Rename || IsRenameLabelValid()) &&
                (modalKind_ != ModalKind::ChangeLetter || modalDriveLetter_ != 0) &&
                draw::PointInRect(x, y, m.modalConfirmBtn)) {
                return {HitKind::ModalConfirm, 0};
            }
        }

        if (!busy_ && (modalKind_ == ModalKind::Split || modalKind_ == ModalKind::Create)) {
            if (draw::PointInRect(x, y, m.modalSliderHitRect)) {
                return {HitKind::ModalSlider, 0};
            }
            for (int i = 0; i < m.modalLetterCount; ++i) {
                if (draw::PointInRect(x, y, m.modalLetterRects[static_cast<size_t>(i)])) {
                    return {HitKind::ModalLetterPill, i};
                }
            }
            for (int i = 0; i < kQuickChipCount; ++i) {
                if (draw::PointInRect(x, y, m.modalQuickChipRects[static_cast<size_t>(i)])) {
                    return {HitKind::ModalQuickChip, i};
                }
            }
            if (draw::PointInRect(x, y, m.modalInputRect)) {
                return {HitKind::ModalInputBox, 0};
            }
        } else if (!busy_ && modalKind_ == ModalKind::Rename) {
            for (int i = 0; i < kQuickChipCount; ++i) {
                if (draw::PointInRect(x, y, m.modalQuickChipRects[static_cast<size_t>(i)])) {
                    return {HitKind::ModalQuickChip, i};
                }
            }
            if (draw::PointInRect(x, y, m.modalInputRect)) {
                return {HitKind::ModalInputBox, 0};
            }
        } else if (!busy_ && modalKind_ == ModalKind::Format) {
            for (int i = 0; i < kQuickChipCount; ++i) {
                if (draw::PointInRect(x, y, m.modalFsChipRects[static_cast<size_t>(i)])) {
                    return {HitKind::ModalFsChip, i};
                }
            }
            for (int i = 0; i < kQuickChipCount; ++i) {
                if (draw::PointInRect(x, y, m.modalQuickChipRects[static_cast<size_t>(i)])) {
                    return {HitKind::ModalQuickChip, i};
                }
            }
            if (draw::PointInRect(x, y, m.modalInputRect)) {
                return {HitKind::ModalInputBox, 0};
            }
        } else if (!busy_ && modalKind_ == ModalKind::ChangeLetter) {
            for (int i = 0; i < m.modalLetterCount; ++i) {
                if (draw::PointInRect(x, y, m.modalLetterRects[static_cast<size_t>(i)])) {
                    return {HitKind::ModalLetterPill, i};
                }
            }
        }

        if (!busy_ && !draw::PointInRect(x, y, m.modalCard)) {
            return {HitKind::ModalScrim, 0};
        }
        return {HitKind::None, -1};
    }

    if (ctxMenuOpen_) {
        if (draw::PointInRect(x, y, m.ctxMenuRect) && hasDisk_ && selectedSegIdx_ < previewDisk_.segments.size()) {
            const auto caps = PartitionEngine::QueryPartitionAdvancedCaps(previewDisk_, previewDisk_.segments[selectedSegIdx_]);
            const auto items = BuildCtxMenuEntries(previewDisk_, previewDisk_.segments[selectedSegIdx_], caps);
            for (int i = 0; i < kContextMenuItemCount; ++i) {
                if (!items[static_cast<size_t>(i)].isHeader &&
                    items[static_cast<size_t>(i)].enabled &&
                    draw::PointInRect(x, y, m.ctxItemRects[static_cast<size_t>(i)])) {
                    return {HitKind::CtxMenuItem, i};
                }
            }
        }
        return {HitKind::None, -1};
    }

    for (int i = 0; i < m.diskPillCount; ++i) {
        if (draw::PointInRect(x, y, m.diskPillRects[static_cast<size_t>(i)])) {
            return {HitKind::DiskPill, i};
        }
    }

    const ToolbarEnableState en = EvaluateToolbarState();
    if (en.canUndo && draw::PointInRect(x, y, m.btnUndo)) {
        return {HitKind::BtnUndo, 0};
    }
    if (en.canRedo && draw::PointInRect(x, y, m.btnRedo)) {
        return {HitKind::BtnRedo, 0};
    }
    if (en.canClear && draw::PointInRect(x, y, m.btnClear)) {
        return {HitKind::BtnClearQueue, 0};
    }
    if (en.canApply && draw::PointInRect(x, y, m.btnApply)) {
        return {HitKind::BtnApplyQueue, 0};
    }
    if (en.canSplitOrCreate && draw::PointInRect(x, y, m.btnSplitOrCreate)) {
        return {HitKind::BtnSplitOrCreate, 0};
    }
    if (en.canMerge && draw::PointInRect(x, y, m.btnMerge)) {
        return {HitKind::BtnMerge, 0};
    }
    if (en.canRename && draw::PointInRect(x, y, m.btnRename)) {
        return {HitKind::BtnRename, 0};
    }
    if (en.canCleanTrim && draw::PointInRect(x, y, m.btnCleanTrim)) {
        return {HitKind::BtnCleanTrim, 0};
    }
    if (en.canRescan && draw::PointInRect(x, y, m.btnRescan)) {
        return {HitKind::BtnRescan, 0};
    }

    for (size_t i = 0; i < m.mapSegRects.size(); ++i) {
        if (draw::PointInRect(x, y, m.mapSegRects[i])) {
            return {HitKind::MapSegment, static_cast<int>(i)};
        }
    }

    if (hasDisk_ && !previewDisk_.segments.empty() && draw::PointInRect(x, y, m.tableBodyRect)) {
        const float relY = (y - m.tableBodyRect.top) + tableScrollY_;
        if (relY >= 0.0f) {
            const size_t row = static_cast<size_t>(relY / m.tableRowHeight);
            if (row < previewDisk_.segments.size()) {
                return {HitKind::TableRow, static_cast<int>(row)};
            }
        }
    }

    return {HitKind::None, -1};
}

// ============================================================================
// Modal Open / Submit / Slider Helpers
// ============================================================================

void PartitionView::OpenSplitModal() {
    if (!hasDisk_ || selectedSegIdx_ >= previewDisk_.segments.size()) {
        return;
    }
    const PartitionSegment& seg = previewDisk_.segments[selectedSegIdx_];
    uint64_t maxShrinkMB = 0;
    std::wstring reason;
    if (!PartitionSafetyGuard::CanSplit(seg, maxShrinkMB, reason)) {
        return;
    }

    modalKind_ = ModalKind::Split;
    sliderDragging_ = false;
    modalMinMB_ = PartitionSafetyGuard::kMinNewPartitionMB;
    modalMaxMB_ = maxShrinkMB;
    // Sensible default: 40% of max shrinkable capacity, rounded to nearest 512 MB if large
    uint64_t defMB = (std::max)(modalMinMB_, (modalMaxMB_ * 40ULL) / 100ULL);
    if (modalMaxMB_ >= 4096ULL) {
        defMB = (std::clamp)((defMB / 512ULL) * 512ULL, modalMinMB_, modalMaxMB_);
    }
    modalSizeMB_ = defMB;
    modalSourceOrigBytes_ = seg.sizeBytes;
    modalTargetDrive_ = seg.driveLetter;
    modalTargetPartNum_ = seg.partitionNumber;
    modalTargetOffset_ = seg.offsetBytes;
    modalTargetFs_ = seg.fileSystem;
    modalLabel_ = L"Data";
    modalGuardHint_ = reason;
    modalAvailLetters_ = PartitionSafetyGuard::GetAvailableDriveLetters(queue_.Items());
    modalDriveLetter_ = modalAvailLetters_.empty() ? 0 : modalAvailLetters_.front();
}

void PartitionView::OpenCreateModal() {
    if (!hasDisk_ || selectedSegIdx_ >= previewDisk_.segments.size()) {
        return;
    }
    const PartitionSegment& seg = previewDisk_.segments[selectedSegIdx_];
    std::wstring reason;
    if (!PartitionSafetyGuard::CanCreateFromUnallocated(seg, reason)) {
        return;
    }

    modalKind_ = ModalKind::Create;
    sliderDragging_ = false;
    modalMinMB_ = PartitionSafetyGuard::kMinNewPartitionMB;
    modalMaxMB_ = (std::max)(modalMinMB_, seg.sizeBytes / PartitionSafetyGuard::kBytesPerMB);
    modalSizeMB_ = modalMaxMB_; // Default 100% of unallocated region
    modalSourceOrigBytes_ = seg.sizeBytes;
    modalTargetDrive_ = 0;
    modalTargetPartNum_ = 0;
    modalTargetOffset_ = seg.offsetBytes;
    modalTargetFs_ = L"NTFS";
    modalLabel_ = L"Data";
    modalGuardHint_ = reason;
    modalAvailLetters_ = PartitionSafetyGuard::GetAvailableDriveLetters(queue_.Items());
    modalDriveLetter_ = modalAvailLetters_.empty() ? 0 : modalAvailLetters_.front();
}

void PartitionView::OpenMergeModal() {
    if (!hasDisk_ || selectedSegIdx_ >= previewDisk_.segments.size()) {
        return;
    }
    uint64_t availMB = 0;
    std::wstring reason;
    if (!PartitionSafetyGuard::CanExtendMerge(previewDisk_, selectedSegIdx_, availMB, reason)) {
        return;
    }

    const PartitionSegment& seg = previewDisk_.segments[selectedSegIdx_];
    modalKind_ = ModalKind::Merge;
    sliderDragging_ = false;
    modalSourceOrigBytes_ = seg.sizeBytes;
    modalMergeAvailMB_ = availMB;
    modalTargetDrive_ = seg.driveLetter;
    modalTargetPartNum_ = seg.partitionNumber;
    modalTargetOffset_ = seg.offsetBytes;
    modalTargetFs_ = seg.fileSystem;
    modalGuardHint_ = reason;
}

void PartitionView::OpenRenameModal() {
    if (!hasDisk_ || selectedSegIdx_ >= previewDisk_.segments.size()) {
        return;
    }
    const PartitionSegment& seg = previewDisk_.segments[selectedSegIdx_];
    std::wstring reason;
    if (!PartitionSafetyGuard::CanRename(seg, reason)) {
        return;
    }

    modalKind_ = ModalKind::Rename;
    sliderDragging_ = false;
    modalTargetDrive_ = seg.driveLetter;
    modalTargetPartNum_ = seg.partitionNumber;
    modalTargetOffset_ = seg.offsetBytes;
    modalTargetFs_ = seg.fileSystem;
    modalOrigLabel_ = seg.label;
    modalLabel_ = seg.label;
    modalGuardHint_ = reason;
}

void PartitionView::OpenConfirmApplyModal() {
    if (queue_.Empty() || busy_) {
        return;
    }
    CloseContextMenu();
    modalKind_ = ModalKind::ConfirmApply;
    sliderDragging_ = false;
    modalListScrollY_ = 0.0f;
}

void PartitionView::OpenFormatModal() {
    if (busy_ || !hasDisk_ || selectedSegIdx_ >= previewDisk_.segments.size()) {
        return;
    }
    const PartitionSegment& seg = previewDisk_.segments[selectedSegIdx_];
    const auto caps = PartitionEngine::QueryPartitionAdvancedCaps(previewDisk_, seg);
    if (!caps.canFormat.supported) {
        return;
    }
    CloseContextMenu();
    modalKind_ = ModalKind::Format;
    sliderDragging_ = false;
    modalTargetDrive_ = seg.driveLetter;
    modalTargetPartNum_ = seg.partitionNumber;
    modalTargetOffset_ = seg.offsetBytes;
    modalTargetFs_ = seg.fileSystem;
    modalFormatFs_ = L"NTFS";
    modalLabel_ = seg.label.empty() ? L"Data" : seg.label;
    modalGuardHint_ = caps.canFormat.reason;
}

void PartitionView::OpenChangeLetterModal() {
    if (busy_ || !hasDisk_ || selectedSegIdx_ >= previewDisk_.segments.size()) {
        return;
    }
    const PartitionSegment& seg = previewDisk_.segments[selectedSegIdx_];
    const auto caps = PartitionEngine::QueryPartitionAdvancedCaps(previewDisk_, seg);
    if (!caps.canChangeLetter.supported) {
        return;
    }
    CloseContextMenu();
    modalKind_ = ModalKind::ChangeLetter;
    sliderDragging_ = false;
    modalTargetDrive_ = seg.driveLetter;
    modalTargetPartNum_ = seg.partitionNumber;
    modalTargetOffset_ = seg.offsetBytes;
    modalAvailLetters_ = PartitionSafetyGuard::GetAvailableDriveLetters();
    modalDriveLetter_ = modalAvailLetters_.empty() ? 0 : modalAvailLetters_.front();
    modalGuardHint_ = caps.canChangeLetter.reason;
}

void PartitionView::OpenPropertiesModal() {
    if (!hasDisk_ || selectedSegIdx_ >= previewDisk_.segments.size()) {
        return;
    }
    CloseContextMenu();
    modalKind_ = ModalKind::Properties;
    sliderDragging_ = false;
    modalPropsSeg_ = previewDisk_.segments[selectedSegIdx_];
}

void PartitionView::CloseModal() {
    modalKind_ = ModalKind::None;
    sliderDragging_ = false;
    hover_ = {};
    pressed_ = {};
}

void PartitionView::CloseContextMenu() noexcept {
    ctxMenuOpen_ = false;
}

void PartitionView::ExecuteAdvAction(int idx) {
    if (busy_ || !hasDisk_ || selectedSegIdx_ >= previewDisk_.segments.size()) {
        return;
    }
    const PartitionSegment& seg = previewDisk_.segments[selectedSegIdx_];
    const auto caps = PartitionEngine::QueryPartitionAdvancedCaps(previewDisk_, seg);
    switch (idx) {
        case 0:
            if (caps.canFormat.supported) OpenFormatModal();
            break;
        case 1:
            if (caps.canChangeLetter.supported) OpenChangeLetterModal();
            break;
        case 2:
            if (caps.canChkdskScan.supported && cbs_.onRunChkdsk && seg.driveLetter != 0) {
                cbs_.onRunChkdsk(seg.driveLetter, false);
            }
            break;
        case 3:
            if (caps.canChkdskFix.supported && cbs_.onRunChkdsk && seg.driveLetter != 0) {
                cbs_.onRunChkdsk(seg.driveLetter, true);
            }
            break;
        case 4:
            if (caps.canTrimSsd.supported && cbs_.onCleanAndTrim && seg.driveLetter != 0) {
                cbs_.onCleanAndTrim(seg.driveLetter, true);
            }
            break;
        case 5:
            if (caps.canDefragHdd.supported && cbs_.onCleanAndTrim && seg.driveLetter != 0) {
                cbs_.onCleanAndTrim(seg.driveLetter, false);
            }
            break;
        case 6:
            if (caps.canCheck4k.supported) OpenPropertiesModal();
            break;
        default:
            break;
    }
}

void PartitionView::ExecuteContextMenuItem(int idx) {
    CloseContextMenu();
    if (!hasDisk_ || selectedSegIdx_ >= previewDisk_.segments.size()) {
        return;
    }
    const PartitionSegment& seg = previewDisk_.segments[selectedSegIdx_];
    const bool isSsd = IsSsdDisk(previewDisk_);
    switch (idx) {
        case 0: // Mở trong Explorer
            if (seg.driveLetter != 0) {
                const std::wstring root = std::wstring(1, seg.driveLetter) + L":\\";
                ::ShellExecuteW(nullptr, L"explore", root.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
            break;
        case 1: // Xem chi tiết / S.M.A.R.T.
        case 2: // Kiểm tra căn chỉnh 4K
        case 14: // Thuộc tính phân vùng
            OpenPropertiesModal();
            break;
        case 3: { // Sao chép thông tin ổ
            std::wstring info = L"Disk " + std::to_wstring(previewDisk_.diskIndex) + L" - " + previewDisk_.model +
                                L"\r\nLoại: " + previewDisk_.mediaType + L" (" + previewDisk_.busType + L") " + previewDisk_.partitionStyle +
                                L"\r\nPhân vùng: " + SegmentDisplayName(seg) + L" | " + (seg.fileSystem.empty() ? L"RAW" : seg.fileSystem) +
                                L" | " + PartitionEngine::FormatBytesHuman(seg.sizeBytes) +
                                L" | 4K: " + (seg.is4kAligned ? L"Chuẩn" : L"Lệch");
            if (::OpenClipboard(nullptr)) {
                ::EmptyClipboard();
                const size_t bytes = (info.size() + 1) * sizeof(wchar_t);
                if (HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                    if (void* ptr = ::GlobalLock(hMem)) {
                        std::memcpy(ptr, info.c_str(), bytes);
                        ::GlobalUnlock(hMem);
                        ::SetClipboardData(CF_UNICODETEXT, hMem);
                    }
                }
                ::CloseClipboard();
            }
            break;
        }
        case 5: // Dọn rác & TRIM SSD / Chống phân mảnh HDD
            if (!busy_ && seg.driveLetter != 0 && !seg.isPendingPreview && cbs_.onCleanAndTrim) {
                cbs_.onCleanAndTrim(seg.driveLetter, isSsd);
            }
            break;
        case 6: ExecuteAdvAction(2); break; // Kiểm tra lỗi (/scan)
        case 7: ExecuteAdvAction(3); break; // Sửa lỗi ổ (/f)
        case 9:
            if (seg.role == PartitionRole::Unallocated) OpenCreateModal();
            else OpenSplitModal();
            break;
        case 10: OpenMergeModal(); break;
        case 11: OpenRenameModal(); break;
        case 12: ExecuteAdvAction(1); break; // Đổi ký tự ổ (D–Z)
        case 13: ExecuteAdvAction(0); break; // Định dạng an toàn
        default:
            break;
    }
}

bool PartitionView::IsRenameLabelValid() const noexcept {
    if (modalKind_ != ModalKind::Rename) {
        return true;
    }
    try {
        return !PartitionSafetyGuard::SanitizeVolumeLabel(modalLabel_, modalTargetFs_).empty();
    } catch (...) {
        return false;
    }
}

void PartitionView::SubmitActiveModal() {
    if (busy_) {
        return;
    }
    if (!hasDisk_ && modalKind_ != ModalKind::ConfirmApply) {
        CloseModal();
        return;
    }

    switch (modalKind_) {
        case ModalKind::Split: {
            PendingPartitionOp op{};
            op.kind = PartitionOpKind::Split;
            op.diskIndex = previewDisk_.diskIndex;
            op.targetPartNumber = modalTargetPartNum_;
            op.targetOffsetBytes = modalTargetOffset_;
            op.targetDriveLetter = modalTargetDrive_;
            op.newSizeMB = (std::clamp)(modalSizeMB_, modalMinMB_, modalMaxMB_);
            op.newLabel = PartitionSafetyGuard::SanitizeVolumeLabel(modalLabel_, L"NTFS");
            op.newDriveLetter = modalDriveLetter_;
            op.summaryText = PartitionEngine::BuildOperationSummary(op);
            queue_.Push(std::move(op));
            CloseModal();
            RebuildPreviewDisk();
            ClampSelection();
            break;
        }
        case ModalKind::Create: {
            PendingPartitionOp op{};
            op.kind = PartitionOpKind::CreateFromUnallocated;
            op.diskIndex = previewDisk_.diskIndex;
            op.targetPartNumber = 0;
            op.targetOffsetBytes = modalTargetOffset_;
            op.targetDriveLetter = 0;
            op.newSizeMB = (modalSizeMB_ >= modalMaxMB_)
                               ? 0ULL
                               : (std::clamp)(modalSizeMB_, modalMinMB_, modalMaxMB_);
            op.newLabel = PartitionSafetyGuard::SanitizeVolumeLabel(modalLabel_, L"NTFS");
            op.newDriveLetter = modalDriveLetter_;
            op.summaryText = PartitionEngine::BuildOperationSummary(op);
            queue_.Push(std::move(op));
            CloseModal();
            RebuildPreviewDisk();
            ClampSelection();
            break;
        }
        case ModalKind::Merge: {
            PendingPartitionOp op{};
            op.kind = PartitionOpKind::ExtendMerge;
            op.diskIndex = previewDisk_.diskIndex;
            op.targetPartNumber = modalTargetPartNum_;
            op.targetOffsetBytes = modalTargetOffset_;
            op.targetDriveLetter = modalTargetDrive_;
            op.newSizeMB = modalMergeAvailMB_;
            op.summaryText = PartitionEngine::BuildOperationSummary(op);
            queue_.Push(std::move(op));
            CloseModal();
            RebuildPreviewDisk();
            ClampSelection();
            break;
        }
        case ModalKind::Rename: {
            const std::wstring cleanLabel =
                PartitionSafetyGuard::SanitizeVolumeLabel(modalLabel_, modalTargetFs_);
            if (cleanLabel.empty()) {
                return;
            }
            PendingPartitionOp op{};
            op.kind = PartitionOpKind::RenameLabel;
            op.diskIndex = previewDisk_.diskIndex;
            op.targetPartNumber = modalTargetPartNum_;
            op.targetOffsetBytes = modalTargetOffset_;
            op.targetDriveLetter = modalTargetDrive_;
            op.newLabel = cleanLabel;
            op.summaryText = PartitionEngine::BuildOperationSummary(op);
            queue_.Push(std::move(op));
            CloseModal();
            RebuildPreviewDisk();
            ClampSelection();
            break;
        }
        case ModalKind::ConfirmApply: {
            std::vector<PendingPartitionOp> snapshot = queue_.Items();
            CloseModal();
            if (!snapshot.empty() && cbs_.onExecuteQueue) {
                cbs_.onExecuteQueue(std::move(snapshot));
            }
            break;
        }
        case ModalKind::Format: {
            const int diskIdx = static_cast<int>(previewDisk_.diskIndex);
            const int partNum = static_cast<int>(modalTargetPartNum_);
            const wchar_t drv = modalTargetDrive_;
            const std::wstring fs = modalFormatFs_;
            const std::wstring lbl = PartitionSafetyGuard::SanitizeVolumeLabel(modalLabel_, fs);
            CloseModal();
            if (cbs_.onFormatPartition) {
                cbs_.onFormatPartition(diskIdx, partNum, drv, fs, lbl);
            }
            break;
        }
        case ModalKind::ChangeLetter: {
            const int diskIdx = static_cast<int>(previewDisk_.diskIndex);
            const int partNum = static_cast<int>(modalTargetPartNum_);
            const wchar_t oldL = modalTargetDrive_;
            const wchar_t newL = modalDriveLetter_;
            CloseModal();
            if (newL != 0 && cbs_.onChangeDriveLetter) {
                cbs_.onChangeDriveLetter(diskIdx, partNum, oldL, newL);
            }
            break;
        }
        case ModalKind::Properties:
            CloseModal();
            break;
        case ModalKind::None:
            break;
    }
}

void PartitionView::UpdateSliderFromMouseX(float x, const D2D1_RECT_F& trackRect) {
    const float w = trackRect.right - trackRect.left;
    if (w <= 1.0f || modalMaxMB_ <= modalMinMB_) {
        modalSizeMB_ = modalMinMB_;
        return;
    }

    const float t = (std::clamp)((x - trackRect.left) / w, 0.0f, 1.0f);
    if (t <= 0.005f) {
        modalSizeMB_ = modalMinMB_;
        return;
    }
    if (t >= 0.995f) {
        modalSizeMB_ = modalMaxMB_;
        return;
    }

    const double span = static_cast<double>(modalMaxMB_ - modalMinMB_);
    uint64_t rawMB = modalMinMB_ + static_cast<uint64_t>(std::llround(span * static_cast<double>(t)));

    // Snap cleanly for large partitions so GB numbers feel crisp
    uint64_t step = 16ULL;
    if (modalMaxMB_ >= 102400ULL) {
        step = 1024ULL;
    } else if (modalMaxMB_ >= 20480ULL) {
        step = 512ULL;
    } else if (modalMaxMB_ >= 4096ULL) {
        step = 256ULL;
    } else if (modalMaxMB_ >= 1024ULL) {
        step = 64ULL;
    }

    if (step > 1ULL) {
        rawMB = ((rawMB + step / 2ULL) / step) * step;
    }
    modalSizeMB_ = (std::clamp)(rawMB, modalMinMB_, modalMaxMB_);
}

// ============================================================================
// Mouse & Keyboard Event Handlers
// ============================================================================

bool PartitionView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);

    if (sliderDragging_ && (modalKind_ == ModalKind::Split || modalKind_ == ModalKind::Create)) {
        const uint64_t prevMB = modalSizeMB_;
        UpdateSliderFromMouseX(x, m.modalSliderTrack);
        return modalSizeMB_ != prevMB;
    }

    const HitResult next = HitTest(x, y, m);
    if (next.kind != hover_.kind || next.index != hover_.index) {
        hover_ = next;
        return true;
    }
    return false;
}

bool PartitionView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);
    const HitResult hit = HitTest(x, y, m);
    hover_ = hit;
    pressed_ = hit;

    if (modalKind_ != ModalKind::None) {
        if (hit.kind == HitKind::ModalSlider) {
            sliderDragging_ = true;
            UpdateSliderFromMouseX(x, m.modalSliderTrack);
            return true;
        }
        return true; // Modal absorbs all clicks
    }

    if (ctxMenuOpen_) {
        if (hit.kind != HitKind::CtxMenuItem) {
            CloseContextMenu();
            return true;
        }
        return true;
    }

    if (hit.kind == HitKind::MapSegment || hit.kind == HitKind::TableRow) {
        if (hit.index >= 0 && static_cast<size_t>(hit.index) < previewDisk_.segments.size()) {
            selectedSegIdx_ = static_cast<size_t>(hit.index);
            return true;
        }
    }

    return hit.kind != HitKind::None;
}

bool PartitionView::OnRightClick(float x, float y, const D2D1_RECT_F& bounds) {
    if (busy_ || modalKind_ != ModalKind::None || !hasDisk_ || previewDisk_.segments.empty()) {
        CloseContextMenu();
        return false;
    }
    const LayoutMetrics m = ComputeLayout(bounds);

    for (size_t i = 0; i < m.mapSegRects.size() && i < previewDisk_.segments.size(); ++i) {
        if (draw::PointInRect(x, y, m.mapSegRects[i])) {
            selectedSegIdx_ = i;
            ctxMenuOpen_ = true;
            ctxMenuX_ = x;
            ctxMenuY_ = y;
            hover_ = {};
            return true;
        }
    }

    if (draw::PointInRect(x, y, m.tableBodyRect)) {
        const float relY = (y - m.tableBodyRect.top) + tableScrollY_;
        if (relY >= 0.0f) {
            const size_t row = static_cast<size_t>(relY / m.tableRowHeight);
            if (row < previewDisk_.segments.size()) {
                selectedSegIdx_ = row;
                ctxMenuOpen_ = true;
                ctxMenuX_ = x;
                ctxMenuY_ = y;
                hover_ = {};
                return true;
            }
        }
    }

    if (ctxMenuOpen_) {
        CloseContextMenu();
        return true;
    }
    return false;
}

bool PartitionView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);

    if (sliderDragging_) {
        sliderDragging_ = false;
        pressed_ = {};
        return true;
    }

    const HitResult hit = HitTest(x, y, m);
    const HitResult down = pressed_;
    pressed_ = {};
    hover_ = hit;

    if (modalKind_ != ModalKind::None) {
        if (hit.kind != down.kind || hit.index != down.index) {
            return true;
        }
        switch (hit.kind) {
            case HitKind::ModalClose:
            case HitKind::ModalCancel:
            case HitKind::ModalScrim:
                if (!busy_) {
                    CloseModal();
                }
                return true;
            case HitKind::ModalConfirm:
                if (!busy_) {
                    SubmitActiveModal();
                }
                return true;
            case HitKind::ModalLetterPill:
                if (hit.index >= 0 && static_cast<size_t>(hit.index) < modalAvailLetters_.size()) {
                    modalDriveLetter_ = modalAvailLetters_[static_cast<size_t>(hit.index)];
                }
                return true;
            case HitKind::ModalQuickChip:
                if (hit.index >= 0 && hit.index < kQuickChipCount) {
                    modalLabel_ = std::wstring(kQuickLabelChips[static_cast<size_t>(hit.index)]);
                }
                return true;
            case HitKind::ModalFsChip:
                if (hit.index >= 0 && hit.index < kQuickChipCount) {
                    modalFormatFs_ = std::wstring(kFormatFsChips[static_cast<size_t>(hit.index)]);
                    modalTargetFs_ = modalFormatFs_;
                }
                return true;
            default:
                return true;
        }
    }

    if (ctxMenuOpen_) {
        if (hit.kind == HitKind::CtxMenuItem && hit.kind == down.kind && hit.index == down.index) {
            ExecuteContextMenuItem(hit.index);
            return true;
        }
        CloseContextMenu();
        return true;
    }

    if (hit.kind == HitKind::None || hit.kind != down.kind || hit.index != down.index) {
        return down.kind != HitKind::None;
    }

    switch (hit.kind) {
        case HitKind::DiskPill:
            if (hit.index >= 0 && static_cast<size_t>(hit.index) < disks_.size()) {
                selectedDiskIdx_ = static_cast<size_t>(hit.index);
                selectedSegIdx_ = 0;
                tableScrollY_ = 0.0f;
                RebuildPreviewDisk();
                ClampSelection();
                return true;
            }
            break;

        case HitKind::BtnUndo:
            if (queue_.Undo()) {
                RebuildPreviewDisk();
                ClampSelection();
                return true;
            }
            break;

        case HitKind::BtnRedo:
            if (queue_.Redo()) {
                RebuildPreviewDisk();
                ClampSelection();
                return true;
            }
            break;

        case HitKind::BtnClearQueue:
            if (!queue_.Empty()) {
                queue_.Clear();
                RebuildPreviewDisk();
                ClampSelection();
                return true;
            }
            break;

        case HitKind::BtnApplyQueue:
            OpenConfirmApplyModal();
            return true;

        case HitKind::BtnSplitOrCreate:
            if (hasDisk_ && selectedSegIdx_ < previewDisk_.segments.size()) {
                if (previewDisk_.segments[selectedSegIdx_].role == PartitionRole::Unallocated) {
                    OpenCreateModal();
                } else {
                    OpenSplitModal();
                }
                return true;
            }
            break;

        case HitKind::BtnMerge:
            OpenMergeModal();
            return true;

        case HitKind::BtnRename:
            OpenRenameModal();
            return true;

        case HitKind::BtnCleanTrim:
            if (hasDisk_ && selectedSegIdx_ < previewDisk_.segments.size() && cbs_.onCleanAndTrim) {
                const PartitionSegment& seg = previewDisk_.segments[selectedSegIdx_];
                if (seg.driveLetter != 0 && !seg.isPendingPreview) {
                    cbs_.onCleanAndTrim(seg.driveLetter, IsSsdDisk(previewDisk_));
                    return true;
                }
            }
            break;

        case HitKind::BtnRescan:
            if (cbs_.onRescanDisks) {
                cbs_.onRescanDisks();
                return true;
            }
            break;

        default:
            break;
    }

    return false;
}

bool PartitionView::OnMouseWheel(float delta, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);

    if (modalKind_ != ModalKind::None) {
        if (modalKind_ == ModalKind::ConfirmApply) {
            const float listH = m.modalListRect.bottom - m.modalListRect.top;
            const float totalH = static_cast<float>(queue_.Size()) * 34.0f + 12.0f;
            const float maxScroll = (std::max)(0.0f, totalH - listH);
            const float next = (std::clamp)(modalListScrollY_ - delta * 36.0f, 0.0f, maxScroll);
            if (std::fabs(next - modalListScrollY_) > 0.1f) {
                modalListScrollY_ = next;
                return true;
            }
        }
        return true;
    }

    if (m.tableMaxScroll <= 0.5f) {
        return false;
    }
    const float next = (std::clamp)(tableScrollY_ - delta * 42.0f, 0.0f, m.tableMaxScroll);
    if (std::fabs(next - tableScrollY_) > 0.1f) {
        tableScrollY_ = next;
        return true;
    }
    return false;
}

bool PartitionView::OnChar(wchar_t ch) {
    if (modalKind_ != ModalKind::Split &&
        modalKind_ != ModalKind::Create &&
        modalKind_ != ModalKind::Rename &&
        modalKind_ != ModalKind::Format) {
        return false;
    }

    // Control characters (Backspace/Enter/Esc) are handled in OnKeyDown to avoid double-processing
    if (ch < 0x20 || ch == 0x7F) {
        return true;
    }

    if (ch == L'"' || ch == L'\\' || ch == L'/' || ch == L':' ||
        ch == L'*' || ch == L'?' || ch == L'<' || ch == L'>' || ch == L'|') {
        return true;
    }

    const size_t maxLen =
        (modalTargetFs_.empty() || ::_wcsicmp(modalTargetFs_.c_str(), L"NTFS") == 0) ? 32u : 11u;
    if (modalLabel_.size() < maxLen) {
        modalLabel_.push_back(ch);
    }
    return true;
}

bool PartitionView::OnKeyDown(WPARAM vk) {
    if (modalKind_ == ModalKind::None) {
        if (ctxMenuOpen_ && vk == VK_ESCAPE) {
            CloseContextMenu();
            return true;
        }
        return false;
    }

    if (vk == VK_ESCAPE) {
        if (!busy_) {
            CloseModal();
        }
        return true;
    }
    if (vk == VK_RETURN) {
        if (!busy_ && (modalKind_ != ModalKind::Rename || IsRenameLabelValid())) {
            SubmitActiveModal();
        }
        return true;
    }
    if (busy_) {
        return true;
    }
    if (vk == VK_BACK) {
        if (modalKind_ == ModalKind::Split ||
            modalKind_ == ModalKind::Create ||
            modalKind_ == ModalKind::Rename ||
            modalKind_ == ModalKind::Format) {
            if (!modalLabel_.empty()) {
                modalLabel_.pop_back();
            }
        }
        return true;
    }
    if ((vk == VK_LEFT || vk == VK_RIGHT) &&
        (modalKind_ == ModalKind::Split || modalKind_ == ModalKind::Create)) {
        const uint64_t nudge = (modalMaxMB_ >= 4096ULL) ? 1024ULL : 128ULL;
        if (vk == VK_LEFT) {
            modalSizeMB_ = (modalSizeMB_ > modalMinMB_ + nudge) ? (modalSizeMB_ - nudge) : modalMinMB_;
        } else {
            modalSizeMB_ = (std::min)(modalMaxMB_, modalSizeMB_ + nudge);
        }
        return true;
    }
    return false;
}

bool PartitionView::WantsHandCursor() const noexcept {
    if (sliderDragging_) {
        return true;
    }
    return hover_.kind != HitKind::None &&
           hover_.kind != HitKind::ModalScrim &&
           hover_.kind != HitKind::ModalInputBox;
}

UiCursor PartitionView::GetDesiredCursor() const noexcept {
    if (!busy_ &&
        (modalKind_ == ModalKind::Split ||
         modalKind_ == ModalKind::Create ||
         modalKind_ == ModalKind::Rename ||
         modalKind_ == ModalKind::Format) &&
        hover_.kind == HitKind::ModalInputBox) {
        return UiCursor::IBeam;
    }
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

// ============================================================================
// Rendering
// ============================================================================

void PartitionView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    EnsureCachedResources(ui);
    const LayoutMetrics m = ComputeLayout(bounds);
    tableScrollY_ = (std::clamp)(tableScrollY_, 0.0f, m.tableMaxScroll);

    const ToolbarEnableState en = EvaluateToolbarState();

    RenderHeader(ui, m);
    RenderToolbar(ui, m, en);
    RenderDiskMap(ui, m);
    RenderDetailsTable(ui, m);

    if (ctxMenuOpen_) {
        RenderContextMenu(ui, m);
    }

    if (modalKind_ != ModalKind::None) {
        RenderModal(ui, m, bounds);
    }
}

void PartitionView::RenderHeader(const UiResources& ui, const LayoutMetrics& m) const {
    const float textRight = m.countPillRect.left - 14.0f;

    draw::DrawTextClipped(
        ui,
        L"Phân vùng dữ liệu",
        fontHeader20Bold_ ? fontHeader20Bold_ : ui.fontTitle,
        D2D1::RectF(m.headerRect.left, m.headerRect.top - 2.0f, textRight, m.headerRect.top + 22.0f),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR);

    draw::DrawTextEllipsis(
        ui,
        busy_ && !busyText_.empty()
            ? busyText_
            : L"Quản lý phân vùng trực quan, xem trước hàng đợi chia/gộp an toàn & TRIM ổ cứng.",
        ui.fontSmall,
        D2D1::RectF(m.headerRect.left, m.headerRect.top + 22.0f, textRight, m.headerRect.bottom + 2.0f),
        busy_ ? Theme::ACCENT_TEXT : Theme::HEADER_SUBTITLE,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR);

    // Real disk / partition count pill
    size_t realPartCount = 0;
    if (hasDisk_) {
        for (const auto& seg : previewDisk_.segments) {
            if (seg.role != PartitionRole::Unallocated) {
                ++realPartCount;
            }
        }
    }
    const std::wstring countText =
        std::to_wstring(disks_.size()) + L" ổ đĩa • " +
        std::to_wstring(realPartCount) + L" phân vùng";
    draw::DrawPastelBadge(
        ui,
        m.countPillRect,
        countText,
        Theme::HEADER_PILL_BG,
        Theme::HEADER_PILL_BORDER,
        Theme::HEADER_PILL_TEXT,
        13.0f);

    // Optional multi-disk switcher pills
    for (int i = 0; i < m.diskPillCount; ++i) {
        const auto idx = static_cast<size_t>(i);
        const bool active = (idx == selectedDiskIdx_);
        const bool hov = (hover_.kind == HitKind::DiskPill && hover_.index == i);
        const D2D1_RECT_F& r = m.diskPillRects[idx];

        const D2D1_COLOR_F bg = active
                                    ? Theme::ACCENT_SOFT_BG
                                    : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD_TOP);
        const D2D1_COLOR_F bd = active
                                    ? Theme::ACCENT_PRIMARY
                                    : (hov ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);
        const D2D1_COLOR_F fg = active ? Theme::ACCENT_TEXT : Theme::TEXT_SECONDARY;

        draw::FillRoundRect(ui, r, 13.0f, bg);
        draw::DrawRoundRect(ui, r, 13.0f, bd, active ? 1.4f : 1.0f);
        draw::DrawTextClipped(
            ui,
            L"Disk " + std::to_wstring(disks_[idx].diskIndex),
            fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontBadge,
            r,
            fg,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

void PartitionView::RenderToolbar(const UiResources& ui,
                                  const LayoutMetrics& m,
                                  const ToolbarEnableState& en) const {
    DrawCardShadowAndSurface(ui, brCardBg_, m.toolbarCard, 13.0f);

    auto drawToolBtn = [&](const D2D1_RECT_F& rect,
                           std::wstring_view label,
                           HitKind kind,
                           bool enabled,
                           bool primary,
                           auto&& drawIconFn) {
        const bool hov = enabled && hover_.kind == kind;
        const bool prs = enabled && pressed_.kind == kind;

        if (primary) {
            if (enabled) {
                ID2D1LinearGradientBrush* br = prs ? brPrimaryBtnPress_
                                                   : (hov ? brPrimaryBtnHover_ : brPrimaryBtn_);
                FillRoundRectCached(ui, br, rect, 8.0f, Theme::BTN_PRIMARY_BG);
            } else {
                draw::FillRoundRect(ui, rect, 8.0f, Theme::BADGE_DISABLED_BG);
                draw::DrawRoundRect(ui, rect, 8.0f, Theme::BORDER_DEFAULT, 1.0f);
            }
        } else {
            if (enabled) {
                if (hov) {
                    FillRoundRectCached(ui, brIceBtnHover_, rect, 8.0f, Theme::BTN_SEC_HOVER_BG);
                } else {
                    FillRoundRectCached(ui, brIceBtn_, rect, 8.0f, Theme::BTN_SEC_BG);
                }
                draw::DrawRoundRect(
                    ui, rect, 8.0f,
                    prs ? Theme::TURBO_PURGE_ICE_PRESSED_BORDER
                        : (hov ? Theme::TURBO_PURGE_ICE_HOVER_BORDER : Theme::TURBO_PURGE_ICE_BORDER),
                    1.0f);
            } else {
                draw::FillRoundRect(ui, rect, 8.0f, Theme::BG_SURFACE_SUBTLE);
                draw::DrawRoundRect(ui, rect, 8.0f, Theme::DIVIDER_SOFT, 1.0f);
            }
        }

        const D2D1_COLOR_F fg = primary
                                    ? (enabled ? Theme::TEXT_ON_ACCENT : Theme::TEXT_MUTED)
                                    : (enabled ? (hov ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT)
                                               : Theme::TEXT_MUTED);

        const D2D1_RECT_F iconR = D2D1::RectF(rect.left + 8.0f, rect.top + 8.0f,
                                              rect.left + 24.0f, rect.bottom - 8.0f);
        drawIconFn(iconR, fg);

        const D2D1_RECT_F textR = D2D1::RectF(rect.left + 25.0f, rect.top, rect.right - 6.0f, rect.bottom);
        draw::DrawTextClipped(
            ui,
            label,
            fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall,
            textR,
            fg,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    };

    // Left Queue Group
    drawToolBtn(m.btnUndo, L"Hoàn tác", HitKind::BtnUndo, en.canUndo, false,
                [&](const D2D1_RECT_F& r, const D2D1_COLOR_F& c) {
                    DrawUndoIcon(ui, r, c, roundStrokeStyle_);
                });
    drawToolBtn(m.btnRedo, L"Làm lại", HitKind::BtnRedo, en.canRedo, false,
                [&](const D2D1_RECT_F& r, const D2D1_COLOR_F& c) {
                    DrawRedoIcon(ui, r, c, roundStrokeStyle_);
                });
    drawToolBtn(m.btnClear, L"Hủy tất cả", HitKind::BtnClearQueue, en.canClear, false,
                [&](const D2D1_RECT_F& r, const D2D1_COLOR_F& c) {
                    DrawCloseXIcon(ui, r, c, roundStrokeStyle_);
                });

    const std::wstring applyLabel = L"Áp dụng (" + std::to_wstring(queue_.Size()) + L")";
    drawToolBtn(m.btnApply, applyLabel, HitKind::BtnApplyQueue, en.canApply, true,
                [&](const D2D1_RECT_F& r, const D2D1_COLOR_F& c) {
                    DrawCheckIcon(ui, r, c, roundStrokeStyle_);
                });

    // Vertical divider
    draw::DrawLine(ui, m.toolbarDividerX, m.toolbarCard.top + 11.0f,
                   m.toolbarDividerX, m.toolbarCard.bottom - 11.0f, Theme::DIVIDER_SOFT, 1.0f);

    // Right: subtle hint text + single clean "Làm mới" button
    draw::DrawTextEllipsis(
        ui,
        L"Nhấp chuột phải vào ổ đĩa / phân vùng để mở đầy đủ chức năng",
        ui.fontSmall,
        D2D1::RectF(m.btnApply.right + 16.0f, m.toolbarCard.top, m.toolbarDividerX - 10.0f, m.toolbarCard.bottom),
        Theme::TEXT_MUTED,
        DWRITE_TEXT_ALIGNMENT_TRAILING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    drawToolBtn(m.btnRescan, L"Làm mới", HitKind::BtnRescan, en.canRescan, false,
                [&](const D2D1_RECT_F& r, const D2D1_COLOR_F& c) {
                    DrawRefreshIcon(ui, r, c, roundStrokeStyle_);
                });
}

void PartitionView::RenderDiskMap(const UiResources& ui, const LayoutMetrics& m) const {
    DrawCardShadowAndSurface(ui, brCardBg_, m.mapCard, kCardRadius);

    const float padX = 14.0f;
    const D2D1_RECT_F iconBox = D2D1::RectF(
        m.mapCard.left + padX, m.mapCard.top + 12.0f,
        m.mapCard.left + padX + 26.0f, m.mapCard.top + 38.0f);
    draw::DrawIconBox(ui, iconBox, 8.0f);
    DrawDiskDriveIcon(ui, iconBox, Theme::ICON_STROKE, roundStrokeStyle_);

    if (!hasDisk_) {
        draw::DrawTextEllipsis(
            ui,
            busy_ ? L"Đang quét danh sách ổ đĩa vật lý..." : L"Chưa có dữ liệu ổ đĩa — nhấn Làm mới để quét.",
            fontCardHead14Bold_ ? fontCardHead14Bold_ : ui.fontCardTitle,
            D2D1::RectF(iconBox.right + 10.0f, m.mapCard.top + 12.0f, m.mapCard.right - 16.0f, m.mapCard.top + 38.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        draw::FillRoundRect(ui, m.mapBarRect, 10.0f, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, m.mapBarRect, 10.0f, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextEllipsis(
            ui,
            busy_ ? L"Đang đọc bảng phân vùng GPT/MBR qua Win32 IOCTL..." : L"Không phát hiện phân vùng nào.",
            ui.fontSmall,
            m.mapBarRect,
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        return;
    }

    // Hardware badge pills right: totalGB, mediaType, partitionStyle, busType (drawn first so title fills remaining width)
    float titleMaxRight = m.mapCard.right - padX;
    {
        float rx = m.mapCard.right - padX;
        const float pTop = m.mapCard.top + 14.0f;
        const float pBot = pTop + 22.0f;

        auto drawRightPill = [&](const std::wstring& txt,
                                 const D2D1_COLOR_F& bg,
                                 const D2D1_COLOR_F& bd,
                                 const D2D1_COLOR_F& fg) {
            if (txt.empty()) {
                return;
            }
            const float w = (std::max)(44.0f, draw::MeasureTextWidth(ui, txt, ui.fontBadge, 180.0f) + 16.0f);
            const D2D1_RECT_F pr = D2D1::RectF(rx - w, pTop, rx, pBot);
            draw::DrawPastelBadge(ui, pr, txt, bg, bd, fg, 11.0f);
            rx = pr.left - 6.0f;
        };

        drawRightPill(PartitionEngine::FormatBytesHuman(previewDisk_.totalBytes),
                      Theme::HEADER_PILL_BG, Theme::HEADER_PILL_BORDER, Theme::HEADER_PILL_TEXT);
        drawRightPill(previewDisk_.mediaType,
                      Theme::STATUS_OK_BG, Theme::BTN_OK_BORDER, Theme::STATUS_OK);
        drawRightPill(previewDisk_.partitionStyle,
                      Theme::BADGE_SYS_BG, Theme::BORDER_DEFAULT, Theme::BADGE_SYS_TEXT);
        drawRightPill(previewDisk_.busType,
                      Theme::ACCENT_SOFT_BG, Theme::BORDER_DEFAULT, Theme::ACCENT_TEXT);
        {
            const std::wstring healthTxt = previewDisk_.healthStatus.empty() ? L"Tốt" : previewDisk_.healthStatus;
            const bool healthOk = (healthTxt.find(L"Tốt") != std::wstring::npos);
            const std::wstring smartLabel = L"S.M.A.R.T.: " + healthTxt;
            drawRightPill(smartLabel,
                          healthOk ? Theme::STATUS_OK_BG : Theme::STATUS_WARN_BG,
                          healthOk ? Theme::BTN_OK_BORDER : Theme::VSS_BADGE_BORDER,
                          healthOk ? Theme::STATUS_OK : Theme::STATUS_WARN);
        }
        titleMaxRight = (std::max)(iconBox.right + 120.0f, rx - 8.0f);
    }

    // Disk model title left (dynamically spans full space up to pills, ellipsis-trimmed at 100%-150% DPI)
    std::wstring diskTitle = L"Disk " + std::to_wstring(previewDisk_.diskIndex) + L"  •  " + previewDisk_.model;
    if (!queue_.Empty()) {
        diskTitle += L"  (Xem trước)";
    }
    draw::DrawTextEllipsis(
        ui,
        diskTitle,
        fontCardHead14Bold_ ? fontCardHead14Bold_ : ui.fontCardTitle,
        D2D1::RectF(iconBox.right + 10.0f, m.mapCard.top + 12.0f, titleMaxRight, m.mapCard.top + 38.0f),
        Theme::TEXT_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Interactive Proportional Partition Bar
    for (size_t i = 0; i < previewDisk_.segments.size() && i < m.mapSegRects.size(); ++i) {
        const PartitionSegment& seg = previewDisk_.segments[i];
        const D2D1_RECT_F& r = m.mapSegRects[i];
        const SegmentPalette pal = GetSegmentPalette(seg);
        const bool selected = (i == selectedSegIdx_);
        const bool hov = (hover_.kind == HitKind::MapSegment && hover_.index == static_cast<int>(i));

        draw::FillRoundRect(ui, r, 10.0f, pal.bg);

        // Border (dashed for Unallocated, thick AccentPrimary when selected)
        if (selected) {
            draw::DrawRoundRect(ui, r, 10.0f, Theme::ACCENT_PRIMARY, 2.2f);
        } else if (pal.dashed && dashedStrokeStyle_) {
            const D2D1_COLOR_F bc = draw::ApplyContentAlpha(
                ui, hov ? Theme::CARD_HOVER_BORDER : pal.border);
            ui.brush->SetColor(bc);
            const D2D1_RECT_F inset = D2D1::RectF(r.left + 0.7f, r.top + 0.7f, r.right - 0.7f, r.bottom - 0.7f);
            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(inset, 9.3f, 9.3f), ui.brush, 1.3f, dashedStrokeStyle_);
        } else {
            draw::DrawRoundRect(ui, r, 10.0f, hov ? Theme::CARD_HOVER_BORDER : pal.border, hov ? 1.5f : 1.1f);
        }

        // Clip text cleanly to segment bounds (PushAxisAlignedClip — ZERO PushLayer!)
        ui.rt->PushAxisAlignedClip(
            D2D1::RectF(r.left + 3.0f, r.top + 2.0f, r.right - 3.0f, r.bottom - 2.0f),
            D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        const float segW = r.right - r.left;
        const bool showLock = seg.isLocked || PartitionSafetyGuard::IsProtectedRole(seg.role);
        const float rightPad = (showLock || seg.isPendingPreview) ? 22.0f : 8.0f;

        // Top line: Drive letter + label
        const std::wstring topTitle = SegmentDisplayName(seg);
        draw::DrawTextEllipsis(
            ui,
            topTitle,
            fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall,
            D2D1::RectF(r.left + 8.0f, r.top + 8.0f, (std::max)(r.left + 20.0f, r.right - rightPad), r.top + 26.0f),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Top-right corner indicator: Lock or Pending dot
        if (seg.isPendingPreview) {
            draw::FillCircle(ui, r.right - 12.0f, r.top + 16.0f, 4.0f, Theme::PART_PENDING_BORDER);
        } else if (showLock) {
            icons::DrawLockMini(ui, D2D1::RectF(r.right - 20.0f, r.top + 9.0f, r.right - 7.0f, r.top + 22.0f),
                                Theme::TEXT_MUTED);
        }

        // Middle line: FS + size (compact if narrow)
        std::wstring midText;
        if (segW < 118.0f) {
            midText = PartitionEngine::FormatBytesHuman(seg.sizeBytes);
        } else {
            const std::wstring fsText = seg.fileSystem.empty() ? L"RAW" : seg.fileSystem;
            midText = fsText + L" • " + PartitionEngine::FormatBytesHuman(seg.sizeBytes);
            if (segW >= 230.0f && seg.role != PartitionRole::Unallocated && seg.freeBytes > 0) {
                midText += L" • Trống " + PartitionEngine::FormatBytesHuman(seg.freeBytes);
            }
        }
        draw::DrawTextEllipsis(
            ui,
            midText,
            fontMicro105_ ? fontMicro105_ : ui.fontBadge,
            D2D1::RectF(r.left + 8.0f, r.top + 28.0f, r.right - 8.0f, r.top + 45.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Bottom thin usage fill bar
        const D2D1_RECT_F trackR = D2D1::RectF(r.left + 8.0f, r.bottom - 14.0f, r.right - 8.0f, r.bottom - 8.0f);
        if (trackR.right > trackR.left + 6.0f) {
            draw::FillRoundRect(ui, trackR, 3.0f, Theme::RING_TRACK_BG);
            if (seg.role != PartitionRole::Unallocated && seg.sizeBytes > 0 && seg.usedBytes > 0) {
                const float ratio = static_cast<float>((std::clamp)(
                    static_cast<double>(seg.usedBytes) / static_cast<double>(seg.sizeBytes), 0.0, 1.0));
                const float fillW = (std::max)(4.0f, (trackR.right - trackR.left) * ratio);
                draw::FillRoundRect(
                    ui,
                    D2D1::RectF(trackR.left, trackR.top, (std::min)(trackR.right, trackR.left + fillW), trackR.bottom),
                    3.0f,
                    pal.fill);
            }
        }

        ui.rt->PopAxisAlignedClip();
    }
}

void PartitionView::RenderDetailsTable(const UiResources& ui, const LayoutMetrics& m) const {
    DrawCardShadowAndSurface(ui, brCardBg_, m.tableCard, kCardRadius);

    // Card header
    draw::DrawTextClipped(
        ui,
        L"Chi tiết phân vùng",
        fontCardHead14Bold_ ? fontCardHead14Bold_ : ui.fontCardTitle,
        D2D1::RectF(m.tableCard.left + 16.0f, m.tableCard.top + 9.0f, m.tableCard.left + 220.0f, m.tableCard.top + 32.0f),
        Theme::TEXT_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Right status pill in table header (clamped so it never overlaps title)
    const float maxHeaderPillW = (std::max)(140.0f, (m.tableCard.right - m.tableCard.left) - 210.0f);
    if (!queue_.Empty()) {
        const std::wstring qText =
            L"Xem trước: " + std::to_wstring(queue_.Size()) + L" thay đổi chờ áp dụng";
        const float w = (std::min)(maxHeaderPillW, (std::max)(190.0f, draw::MeasureTextWidth(ui, qText, ui.fontBadge, 320.0f) + 22.0f));
        draw::DrawPastelBadge(
            ui,
            D2D1::RectF(m.tableCard.right - 16.0f - w, m.tableCard.top + 9.0f, m.tableCard.right - 16.0f, m.tableCard.top + 31.0f),
            qText,
            Theme::PART_PENDING_BG,
            Theme::PART_PENDING_BORDER,
            Theme::STATUS_OK,
            11.0f);
    } else {
        const std::wstring guardTxt = L"Khóa bảo vệ EFI/MSR/Recovery • Giữ tối thiểu 20 GB ổ OS";
        const float w = (std::min)(maxHeaderPillW, (std::max)(280.0f, draw::MeasureTextWidth(ui, guardTxt, ui.fontBadge, 460.0f) + 22.0f));
        draw::DrawPastelBadge(
            ui,
            D2D1::RectF(m.tableCard.right - 16.0f - w, m.tableCard.top + 9.0f, m.tableCard.right - 16.0f, m.tableCard.top + 31.0f),
            guardTxt,
            Theme::HEADER_PILL_BG,
            Theme::HEADER_PILL_BORDER,
            Theme::HEADER_PILL_TEXT,
            11.0f);
    }

    // 5-Column Header Strip
    draw::FillRoundRect(ui, m.tableHeaderRect, 0.0f, Theme::TABLE_HEADER_BG);
    draw::DrawLine(ui, m.tableHeaderRect.left, m.tableHeaderRect.top,
                   m.tableHeaderRect.right, m.tableHeaderRect.top, Theme::DIVIDER_SOFT, 1.0f);
    draw::DrawLine(ui, m.tableHeaderRect.left, m.tableHeaderRect.bottom,
                   m.tableHeaderRect.right, m.tableHeaderRect.bottom, Theme::DIVIDER_SOFT, 1.0f);

    const float tw = m.tableHeaderRect.right - m.tableHeaderRect.left;
    const float c0 = m.tableHeaderRect.left + 16.0f;
    const float c1 = m.tableHeaderRect.left + std::round(tw * 0.28f);
    const float c2 = m.tableHeaderRect.left + std::round(tw * 0.38f);
    const float c3 = m.tableHeaderRect.left + std::round(tw * 0.57f);
    const float c4 = m.tableHeaderRect.left + std::round(tw * 0.74f);
    const float cEnd = m.tableHeaderRect.right - 16.0f;

    auto drawColHead = [&](float l, float r, std::wstring_view txt) {
        draw::DrawTextClipped(
            ui,
            txt,
            ui.fontBadge,
            D2D1::RectF(l, m.tableHeaderRect.top, r, m.tableHeaderRect.bottom),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    };
    drawColHead(c0, c1 - 8.0f, L"Phân vùng");
    drawColHead(c1, c2 - 8.0f, L"Hệ tệp");
    drawColHead(c2, c3 - 8.0f, L"Mức dùng");
    drawColHead(c3, c4 - 8.0f, L"Đã dùng / Tổng");
    drawColHead(c4, cEnd, L"Trạng thái & Vai trò");

    // Scrollable Rows (PushAxisAlignedClip — ZERO PushLayer!)
    ui.rt->PushAxisAlignedClip(m.tableBodyRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    if (!hasDisk_ || previewDisk_.segments.empty()) {
        draw::DrawTextClipped(
            ui,
            busy_ ? L"Đang tải chi tiết phân vùng..." : L"Chưa có dữ liệu phân vùng.",
            ui.fontBody,
            m.tableBodyRect,
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        ui.rt->PopAxisAlignedClip();
        return;
    }

    for (size_t i = 0; i < previewDisk_.segments.size(); ++i) {
        const float rowTop = m.tableBodyRect.top + static_cast<float>(i) * m.tableRowHeight - tableScrollY_;
        const float rowBot = rowTop + m.tableRowHeight;
        if (rowBot < m.tableBodyRect.top || rowTop > m.tableBodyRect.bottom) {
            continue;
        }

        const PartitionSegment& seg = previewDisk_.segments[i];
        const SegmentPalette pal = GetSegmentPalette(seg);
        const bool selected = (i == selectedSegIdx_);
        const bool hov = (hover_.kind == HitKind::TableRow && hover_.index == static_cast<int>(i));

        const D2D1_RECT_F rowR = D2D1::RectF(m.tableBodyRect.left, rowTop, m.tableBodyRect.right, rowBot);
        if (selected) {
            draw::FillRoundRect(ui, rowR, 0.0f, Theme::ACCENT_SOFT_BG);
            draw::FillRoundRect(ui, D2D1::RectF(rowR.left, rowTop + 4.0f, rowR.left + 3.5f, rowBot - 4.0f),
                                2.0f, Theme::ACCENT_PRIMARY);
        } else if (hov) {
            draw::FillRoundRect(ui, rowR, 0.0f, Theme::ROW_HOVER);
        }

        draw::DrawLine(ui, m.tableBodyRect.left + 12.0f, rowBot - 0.5f,
                       m.tableBodyRect.right - 12.0f, rowBot - 0.5f, Theme::ROW_DIVIDER, 1.0f);

        // Col 1: Role/Drive Badge + Label + Disk/Part subtext
        const D2D1_RECT_F badgeR = D2D1::RectF(c0, rowTop + 11.0f, c0 + 36.0f, rowTop + 35.0f);
        draw::DrawPastelBadge(ui, badgeR, SegmentShortBadge(seg), pal.badgeBg, pal.border, pal.badgeText, 7.0f);

        const std::wstring rowName =
            seg.role == PartitionRole::Unallocated
                ? L"Chưa phân bổ"
                : (seg.label.empty()
                       ? (seg.driveLetter != 0 ? L"Local Disk" : SegmentDisplayName(seg))
                       : seg.label);
        draw::DrawTextEllipsis(
            ui,
            rowName,
            fontRow125Med_ ? fontRow125Med_ : ui.fontBody,
            D2D1::RectF(badgeR.right + 10.0f, rowTop + 6.0f, c1 - 8.0f, rowTop + 25.0f),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        std::wstring subLoc = L"D" + std::to_wstring(seg.diskIndex);
        if (seg.role == PartitionRole::Unallocated) {
            subLoc += L" • Vùng trống";
        } else if (seg.isPendingPreview && seg.partitionNumber == 0) {
            subLoc += L" • Phân vùng mới";
        } else {
            subLoc += L" • Phân vùng #" + std::to_wstring(seg.partitionNumber);
        }
        draw::DrawTextEllipsis(
            ui,
            subLoc,
            fontMicro105_ ? fontMicro105_ : ui.fontBadge,
            D2D1::RectF(badgeR.right + 10.0f, rowTop + 24.0f, c1 - 8.0f, rowTop + 40.0f),
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Col 2: File System
        draw::DrawTextEllipsis(
            ui,
            seg.fileSystem.empty() ? L"RAW" : seg.fileSystem,
            fontRow125Med_ ? fontRow125Med_ : ui.fontSmall,
            D2D1::RectF(c1, rowTop, c2 - 8.0f, rowBot),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Col 3: Usage Progress Bar + Percentage
        const bool hasUsage = (seg.role != PartitionRole::Unallocated &&
                               seg.role != PartitionRole::Msr &&
                               seg.sizeBytes > 0 &&
                               (seg.usedBytes > 0 || seg.freeBytes > 0));
        if (hasUsage) {
            const double ratio = (std::clamp)(
                static_cast<double>(seg.usedBytes) / static_cast<double>(seg.sizeBytes), 0.0, 1.0);
            const int pct = static_cast<int>(std::lround(ratio * 100.0));
            const float barW = (std::clamp)((c3 - c2) - 56.0f, 64.0f, 152.0f);
            const D2D1_RECT_F barR = D2D1::RectF(c2, rowTop + 19.0f, c2 + barW, rowTop + 27.0f);
            draw::FillRoundRect(ui, barR, 4.0f, Theme::RING_TRACK_BG);
            const float fw = (std::max)(4.0f, (barR.right - barR.left) * static_cast<float>(ratio));
            draw::FillRoundRect(
                ui,
                D2D1::RectF(barR.left, barR.top, (std::min)(barR.right, barR.left + fw), barR.bottom),
                4.0f,
                pal.fill);

            draw::DrawTextClipped(
                ui,
                std::to_wstring(pct) + L"%",
                fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall,
                D2D1::RectF(barR.right + 8.0f, rowTop, c3 - 6.0f, rowBot),
                Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            draw::DrawTextClipped(
                ui,
                L"—",
                ui.fontSmall,
                D2D1::RectF(c2, rowTop, c3 - 8.0f, rowBot),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        // Col 4: Used / Total
        const std::wstring capText =
            hasUsage
                ? (PartitionEngine::FormatBytesHuman(seg.usedBytes) + L" / " +
                   PartitionEngine::FormatBytesHuman(seg.sizeBytes))
                : (L"— / " + PartitionEngine::FormatBytesHuman(seg.sizeBytes));
        draw::DrawTextEllipsis(
            ui,
            capText,
            fontRow125Med_ ? fontRow125Med_ : ui.fontSmall,
            D2D1::RectF(c3, rowTop, c4 - 8.0f, rowBot),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Col 5: Status & Role badge with lock/shield icon
        const std::wstring statusTxt = SegmentStatusColumnText(seg);
        D2D1_COLOR_F stBg = Theme::BADGE_SYS_BG;
        D2D1_COLOR_F stBd = Theme::BORDER_DEFAULT;
        D2D1_COLOR_F stFg = Theme::BADGE_SYS_TEXT;
        if (seg.isPendingPreview) {
            stBg = Theme::PART_PENDING_BG;
            stBd = Theme::PART_PENDING_BORDER;
            stFg = Theme::STATUS_OK;
        } else if (seg.role == PartitionRole::OS) {
            stBg = Theme::PART_OS_BG;
            stBd = Theme::HEADER_PILL_BORDER;
            stFg = Theme::ACCENT_TEXT;
        } else if (seg.role == PartitionRole::Data && !seg.isLocked) {
            stBg = Theme::PART_DATA_BG;
            stBd = Theme::BORDER_DEFAULT;
            stFg = Theme::ACCENT_TEXT;
        } else if (seg.role == PartitionRole::Unallocated) {
            stBg = Theme::PART_UNALLOC_BG;
            stBd = Theme::PART_UNALLOC_BORDER;
            stFg = Theme::TEXT_SECONDARY;
        }

        const bool show4kBadge = (seg.role != PartitionRole::Unallocated && !seg.isPendingPreview);
        const std::wstring alignTxt = seg.is4kAligned ? L"4K" : L"Lệch 4K";
        const float alignW = show4kBadge ? (seg.is4kAligned ? 32.0f : 58.0f) : 0.0f;
        const float availRoleW = (std::max)(60.0f, (cEnd - c4) - (show4kBadge ? (alignW + 6.0f) : 0.0f));

        const bool hasIcon =
            seg.isLocked || PartitionSafetyGuard::IsProtectedRole(seg.role) || seg.role == PartitionRole::OS;
        const float textW = draw::MeasureTextWidth(ui, statusTxt, ui.fontBadge, 240.0f);
        const float pillW = (std::min)(availRoleW, textW + (hasIcon ? 32.0f : 18.0f));
        const D2D1_RECT_F pillR = D2D1::RectF(c4, rowTop + 11.0f, c4 + pillW, rowTop + 35.0f);
        draw::FillRoundRect(ui, pillR, 12.0f, stBg);
        draw::DrawRoundRect(ui, pillR, 12.0f, stBd, 1.0f);

        float textLeft = pillR.left + 8.0f;
        if (hasIcon) {
            const D2D1_RECT_F ir = D2D1::RectF(pillR.left + 7.0f, pillR.top + 5.0f,
                                               pillR.left + 20.0f, pillR.bottom - 5.0f);
            if (seg.role == PartitionRole::OS) {
                icons::DrawShieldCheckMini(ui, ir, stFg);
            } else {
                icons::DrawLockMini(ui, ir, stFg);
            }
            textLeft = ir.right + 4.0f;
        }
        draw::DrawTextEllipsis(
            ui,
            statusTxt,
            ui.fontBadge,
            D2D1::RectF(textLeft, pillR.top, pillR.right - 6.0f, pillR.bottom),
            stFg,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        if (show4kBadge && pillR.right + 6.0f + alignW <= cEnd + 1.0f) {
            const D2D1_RECT_F aRect = D2D1::RectF(
                pillR.right + 6.0f, rowTop + 12.0f, pillR.right + 6.0f + alignW, rowTop + 34.0f);
            draw::DrawPastelBadge(
                ui,
                aRect,
                alignTxt,
                seg.is4kAligned ? Theme::STATUS_OK_BG : Theme::STATUS_WARN_BG,
                seg.is4kAligned ? Theme::BTN_OK_BORDER : Theme::VSS_BADGE_BORDER,
                seg.is4kAligned ? Theme::STATUS_OK : Theme::STATUS_WARN,
                10.0f);
        }
    }

    // Thin scrollbar thumb if scrollable
    if (m.tableMaxScroll > 0.5f) {
        const float viewH = m.tableBodyRect.bottom - m.tableBodyRect.top;
        const float totalH = viewH + m.tableMaxScroll;
        const float thumbH = (std::max)(26.0f, viewH * (viewH / totalH));
        const float trackSpan = viewH - thumbH - 8.0f;
        const float thumbTop = m.tableBodyRect.top + 4.0f +
                               (trackSpan * (tableScrollY_ / m.tableMaxScroll));
        draw::FillRoundRect(
            ui,
            D2D1::RectF(m.tableBodyRect.right - 7.0f, thumbTop,
                        m.tableBodyRect.right - 3.0f, thumbTop + thumbH),
            2.0f,
            Theme::SCROLL_THUMB);
    }

    ui.rt->PopAxisAlignedClip();
}

void PartitionView::RenderContextMenu(const UiResources& ui, const LayoutMetrics& m) const {
    if (!ctxMenuOpen_ || !hasDisk_ || selectedSegIdx_ >= previewDisk_.segments.size()) {
        return;
    }

    DrawCardShadowAndSurface(ui, brCardBg_, m.ctxMenuRect, 11.0f);
    draw::DrawRoundRect(ui, m.ctxMenuRect, 11.0f, Theme::BORDER_ACTIVE, 1.0f);

    const PartitionSegment& seg = previewDisk_.segments[selectedSegIdx_];
    const auto caps = PartitionEngine::QueryPartitionAdvancedCaps(previewDisk_, seg);
    const auto items = BuildCtxMenuEntries(previewDisk_, seg, caps);

    for (int i = 0; i < kContextMenuItemCount; ++i) {
        const auto idx = static_cast<size_t>(i);
        const CtxMenuEntry& it = items[idx];
        const D2D1_RECT_F& r = m.ctxItemRects[idx];

        if (it.sepBefore) {
            draw::DrawLine(ui, m.ctxMenuRect.left + 10.0f, r.top - 0.5f,
                           m.ctxMenuRect.right - 10.0f, r.top - 0.5f, Theme::DIVIDER_SOFT, 1.0f);
        }

        if (it.isHeader) {
            draw::DrawTextEllipsis(
                ui,
                it.label,
                fontMicro105_ ? fontMicro105_ : ui.fontBadge,
                D2D1::RectF(r.left + 10.0f, r.top + 2.0f, r.right - 10.0f, r.bottom),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            continue;
        }

        const bool hov = it.enabled && (hover_.kind == HitKind::CtxMenuItem && hover_.index == i);
        if (hov) {
            draw::FillRoundRect(ui, r, 7.0f, it.danger ? Theme::RISK_DANGER_BG : Theme::ACCENT_SOFT_BG);
        }

        const D2D1_COLOR_F fg = !it.enabled
                                    ? Theme::TEXT_MUTED
                                    : (it.danger ? Theme::RISK_DANGER_TEXT
                                                 : (hov ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY));
        const bool showDisabledNote = (!it.enabled && !it.reason.empty());
        const float labelRight = showDisabledNote ? (r.right - 118.0f) : (r.right - 10.0f);
        draw::DrawTextEllipsis(
            ui,
            it.label,
            fontRow125Med_ ? fontRow125Med_ : ui.fontSmall,
            D2D1::RectF(r.left + 10.0f, r.top, labelRight, r.bottom),
            fg,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (showDisabledNote) {
            draw::DrawTextEllipsis(
                ui,
                it.reason,
                fontMicro105_ ? fontMicro105_ : ui.fontBadge,
                D2D1::RectF(labelRight + 4.0f, r.top, r.right - 8.0f, r.bottom),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_TRAILING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }
}

void PartitionView::RenderModal(const UiResources& ui,
                                const LayoutMetrics& m,
                                const D2D1_RECT_F& bounds) const {
    // Solid translucent scrim (ZERO PushLayer!)
    const D2D1_RECT_F scrimRect = D2D1::RectF(
        bounds.left - 32.0f, bounds.top - 64.0f,
        bounds.right + 32.0f, bounds.bottom + 32.0f);
    draw::FillRoundRect(ui, scrimRect, 0.0f, Theme::MODAL_SCRIM_LIGHT);

    // Modal Card Surface
    DrawCardShadowAndSurface(ui, brCardBg_, m.modalCard, 16.0f);
    draw::DrawRoundRect(ui, m.modalCard, 16.0f, Theme::BORDER_ACTIVE, 1.2f);

    // Header Title + Close button
    std::wstring title;
    std::wstring confirmText = L"Thêm vào hàng đợi";
    switch (modalKind_) {
        case ModalKind::Split:
            title = L"Chia tách phân vùng " +
                    (modalTargetDrive_ ? (std::wstring(1, modalTargetDrive_) + L":") : L"");
            break;
        case ModalKind::Create:
            title = L"Tạo phân vùng NTFS mới";
            break;
        case ModalKind::Merge:
            title = L"Gộp vùng trống vào ổ " +
                    (modalTargetDrive_ ? (std::wstring(1, modalTargetDrive_) + L":") : L"");
            break;
        case ModalKind::Rename:
            title = L"Đổi nhãn phân vùng " +
                    (modalTargetDrive_ ? (std::wstring(1, modalTargetDrive_) + L":") : L"");
            break;
        case ModalKind::ConfirmApply:
            title = L"Xác nhận áp dụng (" + std::to_wstring(queue_.Size()) + L" thao tác)";
            confirmText = L"Áp dụng ngay (" + std::to_wstring(queue_.Size()) + L")";
            break;
        case ModalKind::Format:
            title = L"Định dạng an toàn ổ " +
                    (modalTargetDrive_ ? (std::wstring(1, modalTargetDrive_) + L":") : (L"#" + std::to_wstring(modalTargetPartNum_)));
            confirmText = L"Xác nhận định dạng";
            break;
        case ModalKind::ChangeLetter:
            title = L"Đổi ký tự ổ đĩa " +
                    (modalTargetDrive_ ? (std::wstring(1, modalTargetDrive_) + L":") : L"");
            confirmText = L"Đổi ký tự ngay";
            break;
        case ModalKind::Properties:
            title = L"Thuộc tính & 4K Alignment";
            confirmText = L"Đóng";
            break;
        case ModalKind::None:
            return;
    }

    const D2D1_RECT_F hIcon = D2D1::RectF(
        m.modalCard.left + 20.0f, m.modalCard.top + 14.0f,
        m.modalCard.left + 48.0f, m.modalCard.top + 42.0f);
    draw::DrawIconBox(ui, hIcon, 9.0f);
    if (modalKind_ == ModalKind::Split) {
        DrawSplitIcon(ui, hIcon, Theme::ICON_STROKE, roundStrokeStyle_);
    } else if (modalKind_ == ModalKind::Create) {
        DrawPlusIcon(ui, hIcon, Theme::ICON_STROKE, roundStrokeStyle_);
    } else if (modalKind_ == ModalKind::Merge) {
        DrawMergeIcon(ui, hIcon, Theme::ICON_STROKE, roundStrokeStyle_);
    } else if (modalKind_ == ModalKind::Rename) {
        DrawTagIcon(ui, hIcon, Theme::ICON_STROKE, roundStrokeStyle_);
    } else if (modalKind_ == ModalKind::Format) {
        icons::DrawWarnTriangleMini(ui, hIcon, Theme::RISK_DANGER_TEXT);
    } else if (modalKind_ == ModalKind::ChangeLetter || modalKind_ == ModalKind::Properties) {
        DrawDiskDriveIcon(ui, hIcon, Theme::ICON_STROKE, roundStrokeStyle_);
    } else {
        icons::DrawWarnTriangleMini(ui, hIcon, Theme::STATUS_WARN);
    }

    draw::DrawTextEllipsis(
        ui,
        title,
        fontCardHead14Bold_ ? fontCardHead14Bold_ : ui.fontHeading,
        D2D1::RectF(hIcon.right + 10.0f, m.modalCard.top + 14.0f, m.modalCloseBtn.left - 8.0f, m.modalCard.top + 42.0f),
        Theme::TEXT_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Close button
    const bool closeHov = (hover_.kind == HitKind::ModalClose);
    if (closeHov) {
        draw::FillRoundRect(ui, m.modalCloseBtn, 8.0f, Theme::BG_SURFACE_HOVER);
    }
    DrawCloseXIcon(ui, m.modalCloseBtn, closeHov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY, roundStrokeStyle_);

    draw::DrawLine(ui, m.modalCard.left + 16.0f, m.modalCard.top + 52.0f,
                   m.modalCard.right - 16.0f, m.modalCard.top + 52.0f, Theme::DIVIDER_SOFT, 1.0f);

    // Helper for editable label input + quick chips
    auto renderLabelInputAndChips = [&](const std::wstring& caption) {
        draw::DrawTextClipped(
            ui,
            caption,
            ui.fontBadge,
            D2D1::RectF(m.modalInputRect.left, m.modalInputRect.top - 18.0f, m.modalCard.right - 20.0f, m.modalInputRect.top - 2.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        draw::FillRoundRect(ui, m.modalInputRect, 8.0f, Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, m.modalInputRect, 8.0f, Theme::ACCENT_PRIMARY, 1.4f);

        const std::wstring displayInput = modalLabel_.empty() ? L"Nhập tên nhãn..." : (modalLabel_ + L"|");
        draw::DrawTextEllipsis(
            ui,
            displayInput,
            ui.fontBody,
            D2D1::RectF(m.modalInputRect.left + 10.0f, m.modalInputRect.top,
                        m.modalInputRect.right - 10.0f, m.modalInputRect.bottom),
            modalLabel_.empty() ? Theme::TEXT_MUTED : Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        for (int i = 0; i < kQuickChipCount; ++i) {
            const D2D1_RECT_F& cr = m.modalQuickChipRects[static_cast<size_t>(i)];
            const bool active = (modalLabel_ == kQuickLabelChips[static_cast<size_t>(i)]);
            const bool hov = (hover_.kind == HitKind::ModalQuickChip && hover_.index == i);
            draw::FillRoundRect(ui, cr, 7.0f,
                                active ? Theme::ACCENT_SOFT_BG : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_SURFACE_SUBTLE));
            draw::DrawRoundRect(ui, cr, 7.0f, active ? Theme::ACCENT_PRIMARY : Theme::BORDER_DEFAULT, 1.0f);
            draw::DrawTextClipped(
                ui,
                kQuickLabelChips[static_cast<size_t>(i)],
                ui.fontBadge,
                cr,
                active ? Theme::ACCENT_TEXT : Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    };

    // Modal Body by Kind
    if (modalKind_ == ModalKind::Split || modalKind_ == ModalKind::Create) {
        // Safety hint + slider value readout
        const float hintY = m.modalCard.top + 60.0f;
        draw::DrawTextEllipsis(
            ui,
            modalGuardHint_,
            ui.fontSmall,
            D2D1::RectF(m.modalCard.left + 22.0f, hintY, m.modalCard.right - 22.0f, hintY + 20.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const float capY = m.modalSliderTrack.top - 22.0f;
        draw::DrawTextClipped(
            ui,
            modalKind_ == ModalKind::Split ? L"Dung lượng tách ra:" : L"Dung lượng phân vùng mới:",
            ui.fontBadge,
            D2D1::RectF(m.modalSliderTrack.left, capY, m.modalSliderTrack.left + 200.0f, capY + 18.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const std::wstring sizeReadout =
            PartitionEngine::FormatBytesHuman(modalSizeMB_ * PartitionSafetyGuard::kBytesPerMB) +
            L" (" + std::to_wstring(modalSizeMB_) + L" MB)";
        draw::DrawTextClipped(
            ui,
            sizeReadout,
            fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall,
            D2D1::RectF(m.modalSliderTrack.left + 190.0f, capY, m.modalSliderTrack.right, capY + 18.0f),
            Theme::ACCENT_TEXT,
            DWRITE_TEXT_ALIGNMENT_TRAILING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Draggable Direct2D Slider
        const float ratio = (modalMaxMB_ > modalMinMB_)
                                ? static_cast<float>(static_cast<double>(modalSizeMB_ - modalMinMB_) /
                                                     static_cast<double>(modalMaxMB_ - modalMinMB_))
                                : 1.0f;
        const float trackW = m.modalSliderTrack.right - m.modalSliderTrack.left;
        const float thumbX = m.modalSliderTrack.left + trackW * (std::clamp)(ratio, 0.0f, 1.0f);
        const float thumbY = (m.modalSliderTrack.top + m.modalSliderTrack.bottom) * 0.5f;

        draw::FillRoundRect(ui, m.modalSliderTrack, 4.0f, Theme::DISP_SLIDER_TRACK);
        draw::FillRoundRect(
            ui,
            D2D1::RectF(m.modalSliderTrack.left, m.modalSliderTrack.top,
                        (std::max)(m.modalSliderTrack.left + 4.0f, thumbX), m.modalSliderTrack.bottom),
            4.0f,
            Theme::DISP_SLIDER_FILL);
        draw::FillCircle(ui, thumbX, thumbY, sliderDragging_ ? 10.0f : 8.5f, Theme::BG_CARD_TOP);
        draw::DrawCircle(ui, thumbX, thumbY, sliderDragging_ ? 10.0f : 8.5f, Theme::DISP_SLIDER_FILL, 2.4f);

        // Live Split / Create Preview Box
        const float prevTop = m.modalSliderTrack.bottom + 14.0f;
        const D2D1_RECT_F prevBox = D2D1::RectF(
            m.modalCard.left + 22.0f, prevTop, m.modalCard.right - 22.0f, prevTop + 44.0f);
        draw::FillRoundRect(ui, prevBox, 10.0f, Theme::BG_CARD_TINT);
        draw::DrawRoundRect(ui, prevBox, 10.0f, Theme::BORDER_DEFAULT, 1.0f);

        const uint64_t newBytes = modalSizeMB_ * PartitionSafetyGuard::kBytesPerMB;
        const uint64_t remBytes = (modalSourceOrigBytes_ > newBytes)
                                      ? (modalSourceOrigBytes_ - newBytes)
                                      : 0ULL;
        const std::wstring newLetterStr = modalDriveLetter_
                                              ? (std::wstring(1, modalDriveLetter_) + L":")
                                              : L"Tự động";
        std::wstring prevLine;
        if (modalKind_ == ModalKind::Split) {
            const std::wstring srcStr = modalTargetDrive_
                                            ? (std::wstring(1, modalTargetDrive_) + L":")
                                            : L"Ổ gốc";
            prevLine = srcStr + L" còn " + PartitionEngine::FormatBytesHuman(remBytes) +
                       L"   |   Phân vùng mới " + newLetterStr + L" (" +
                       PartitionEngine::FormatBytesHuman(newBytes) + L")";
        } else {
            prevLine = L"Phân vùng mới " + newLetterStr + L": " +
                       PartitionEngine::FormatBytesHuman(newBytes) +
                       L"   |   Còn trống: " + PartitionEngine::FormatBytesHuman(remBytes);
        }

        // Mini proportional 2-segment preview bar inside preview box
        const D2D1_RECT_F miniBar = D2D1::RectF(prevBox.left + 12.0f, prevBox.top + 8.0f,
                                                prevBox.right - 12.0f, prevBox.top + 15.0f);
        const float miniW = miniBar.right - miniBar.left;
        const float leftShare = (modalSourceOrigBytes_ > 0)
                                    ? static_cast<float>(static_cast<double>(
                                          modalKind_ == ModalKind::Split ? remBytes : newBytes) /
                                          static_cast<double>(modalSourceOrigBytes_))
                                    : 0.5f;
        const float splitPx = (std::clamp)(miniW * leftShare, 14.0f, miniW - 14.0f);
        draw::FillRoundRect(ui, miniBar, 3.5f,
                            modalKind_ == ModalKind::Split ? Theme::PART_PENDING_BORDER : Theme::PART_UNALLOC_BORDER);
        draw::FillRoundRect(ui, D2D1::RectF(miniBar.left, miniBar.top, miniBar.left + splitPx, miniBar.bottom),
                            3.5f,
                            modalKind_ == ModalKind::Split ? Theme::PART_OS_FILL : Theme::PART_PENDING_BORDER);

        draw::DrawTextEllipsis(
            ui,
            prevLine,
            fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall,
            D2D1::RectF(prevBox.left + 12.0f, prevBox.top + 19.0f, prevBox.right - 12.0f, prevBox.bottom - 4.0f),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Available Drive Letter Pills
        const float lHeadY = (m.modalLetterCount > 0 ? m.modalLetterRects[0].top : prevBox.bottom + 24.0f) - 18.0f;
        draw::DrawTextClipped(
            ui,
            L"Chọn ký tự ổ đĩa mới:",
            ui.fontBadge,
            D2D1::RectF(m.modalCard.left + 22.0f, lHeadY, m.modalCard.right - 22.0f, lHeadY + 16.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        if (m.modalLetterCount == 0) {
            draw::DrawTextEllipsis(
                ui,
                L"Tự động cấp ký tự ổ đĩa (không còn ký tự D–Z trống)",
                ui.fontSmall,
                D2D1::RectF(m.modalCard.left + 22.0f, lHeadY + 18.0f, m.modalCard.right - 22.0f, lHeadY + 42.0f),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            for (int i = 0; i < m.modalLetterCount; ++i) {
                const auto idx = static_cast<size_t>(i);
                const D2D1_RECT_F& lr = m.modalLetterRects[idx];
                const wchar_t ch = modalAvailLetters_[idx];
                const bool active = (ch == modalDriveLetter_);
                const bool hov = (hover_.kind == HitKind::ModalLetterPill && hover_.index == i);

                draw::FillRoundRect(ui, lr, 7.0f,
                                    active ? Theme::ACCENT_SOFT_BG : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_SURFACE_SUBTLE));
                draw::DrawRoundRect(ui, lr, 7.0f, active ? Theme::ACCENT_PRIMARY : Theme::BORDER_DEFAULT,
                                    active ? 1.4f : 1.0f);
                draw::DrawTextClipped(
                    ui,
                    std::wstring(1, ch) + L":",
                    fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontBadge,
                    lr,
                    active ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY,
                    DWRITE_TEXT_ALIGNMENT_CENTER,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
        }

        renderLabelInputAndChips(L"Nhãn phân vùng (tối đa 32 ký tự):");
    } else if (modalKind_ == ModalKind::Merge) {
        const float boxTop = m.modalCard.top + 68.0f;
        const float halfW = ((m.modalCard.right - m.modalCard.left) - 56.0f) * 0.5f;
        const D2D1_RECT_F leftBox = D2D1::RectF(
            m.modalCard.left + 22.0f, boxTop, m.modalCard.left + 22.0f + halfW, boxTop + 82.0f);
        const D2D1_RECT_F rightBox = D2D1::RectF(
            m.modalCard.right - 22.0f - halfW, boxTop, m.modalCard.right - 22.0f, boxTop + 82.0f);

        draw::FillRoundRect(ui, leftBox, 10.0f, Theme::BG_CARD_TINT);
        draw::DrawRoundRect(ui, leftBox, 10.0f, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextClipped(
            ui, L"Hiện tại + Vùng trống liền kề", ui.fontBadge,
            D2D1::RectF(leftBox.left + 12.0f, leftBox.top + 10.0f, leftBox.right - 12.0f, leftBox.top + 28.0f),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        draw::DrawTextEllipsis(
            ui,
            PartitionEngine::FormatBytesHuman(modalSourceOrigBytes_) + L"  +  " +
                PartitionEngine::FormatBytesHuman(modalMergeAvailMB_ * PartitionSafetyGuard::kBytesPerMB),
            fontCardHead14Bold_ ? fontCardHead14Bold_ : ui.fontBody,
            D2D1::RectF(leftBox.left + 12.0f, leftBox.top + 36.0f, leftBox.right - 12.0f, leftBox.bottom - 10.0f),
            Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        draw::FillRoundRect(ui, rightBox, 10.0f, Theme::PART_PENDING_BG);
        draw::DrawRoundRect(ui, rightBox, 10.0f, Theme::PART_PENDING_BORDER, 1.2f);
        draw::DrawTextClipped(
            ui, L"Tổng dung lượng sau khi gộp", ui.fontBadge,
            D2D1::RectF(rightBox.left + 12.0f, rightBox.top + 10.0f, rightBox.right - 12.0f, rightBox.top + 28.0f),
            Theme::STATUS_OK, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        const uint64_t newTotal = modalSourceOrigBytes_ + modalMergeAvailMB_ * PartitionSafetyGuard::kBytesPerMB;
        draw::DrawTextClipped(
            ui,
            PartitionEngine::FormatBytesHuman(newTotal),
            fontCardHead14Bold_ ? fontCardHead14Bold_ : ui.fontHeading,
            D2D1::RectF(rightBox.left + 12.0f, rightBox.top + 36.0f, rightBox.right - 12.0f, rightBox.bottom - 10.0f),
            Theme::STATUS_OK, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const D2D1_RECT_F noteBox = D2D1::RectF(
            m.modalCard.left + 22.0f, leftBox.bottom + 14.0f, m.modalCard.right - 22.0f, leftBox.bottom + 46.0f);
        draw::FillRoundRect(ui, noteBox, 8.0f, Theme::STATUS_OK_BG);
        draw::DrawTextEllipsis(
            ui,
            L"Dữ liệu hiện có trên phân vùng được giữ nguyên 100%, mở rộng trực tuyến không cần format.",
            ui.fontSmall,
            D2D1::RectF(noteBox.left + 12.0f, noteBox.top, noteBox.right - 12.0f, noteBox.bottom),
            Theme::STATUS_OK, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else if (modalKind_ == ModalKind::Rename) {
        const std::wstring curLbl = L"Nhãn hiện tại: " + (modalOrigLabel_.empty() ? L"(Chưa đặt tên)" : modalOrigLabel_);
        draw::DrawTextEllipsis(
            ui,
            curLbl,
            ui.fontSmall,
            D2D1::RectF(m.modalCard.left + 22.0f, m.modalCard.top + 62.0f, m.modalCard.right - 22.0f, m.modalCard.top + 82.0f),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        renderLabelInputAndChips(L"Nhãn phân vùng mới (gõ trực tiếp, Enter để lưu):");
    } else if (modalKind_ == ModalKind::ConfirmApply) {
        draw::FillRoundRect(ui, m.modalListRect, 10.0f, Theme::BG_CARD_TINT);
        draw::DrawRoundRect(ui, m.modalListRect, 10.0f, Theme::BORDER_DEFAULT, 1.0f);

        ui.rt->PushAxisAlignedClip(m.modalListRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        const auto& ops = queue_.Items();
        for (size_t i = 0; i < ops.size(); ++i) {
            const float ry = m.modalListRect.top + 8.0f + static_cast<float>(i) * 34.0f - modalListScrollY_;
            const D2D1_RECT_F itemR = D2D1::RectF(
                m.modalListRect.left + 10.0f, ry, m.modalListRect.right - 10.0f, ry + 28.0f);
            draw::FillRoundRect(ui, itemR, 7.0f, Theme::BG_CARD_TOP);
            draw::DrawRoundRect(ui, itemR, 7.0f, Theme::DIVIDER_SOFT, 1.0f);

            const std::wstring line =
                std::to_wstring(i + 1) + L".  " +
                (ops[i].summaryText.empty() ? PartitionEngine::BuildOperationSummary(ops[i]) : ops[i].summaryText);
            draw::DrawTextEllipsis(
                ui,
                line,
                ui.fontSmall,
                D2D1::RectF(itemR.left + 10.0f, itemR.top, itemR.right - 10.0f, itemR.bottom),
                Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
        const float listViewH = m.modalListRect.bottom - m.modalListRect.top;
        const float listTotalH = static_cast<float>(ops.size()) * 34.0f + 12.0f;
        if (listTotalH > listViewH + 1.0f) {
            const float maxScr = listTotalH - listViewH;
            const float thumbH = (std::max)(22.0f, listViewH * (listViewH / listTotalH));
            const float thumbTop = m.modalListRect.top + 4.0f +
                                   (listViewH - thumbH - 8.0f) *
                                       (std::clamp)(modalListScrollY_ / maxScr, 0.0f, 1.0f);
            draw::FillRoundRect(
                ui,
                D2D1::RectF(m.modalListRect.right - 6.0f, thumbTop,
                            m.modalListRect.right - 2.5f, thumbTop + thumbH),
                2.0f,
                Theme::SCROLL_THUMB);
        }
        ui.rt->PopAxisAlignedClip();

        // Warning Banner
        const D2D1_RECT_F warnR = D2D1::RectF(
            m.modalCard.left + 20.0f, m.modalListRect.bottom + 10.0f,
            m.modalCard.right - 20.0f, m.modalConfirmBtn.top - 12.0f);
        draw::FillRoundRect(ui, warnR, 9.0f, Theme::STATUS_WARN_BG);
        draw::DrawRoundRect(ui, warnR, 9.0f, Theme::VSS_BADGE_BORDER, 1.0f);
        draw::DrawTextClipped(
            ui,
            L"Cảnh báo: Thao tác sẽ chạy trực tiếp qua Win32 / diskpart.exe và ghi audit log. Không tắt máy khi đang thực thi.",
            ui.fontSmall,
            D2D1::RectF(warnR.left + 12.0f, warnR.top + 4.0f, warnR.right - 12.0f, warnR.bottom - 4.0f),
            Theme::STATUS_WARN,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            true);
    } else if (modalKind_ == ModalKind::Format) {
        // Explicit bold data-loss warning banner
        const D2D1_RECT_F warnBox = D2D1::RectF(
            m.modalCard.left + 22.0f, m.modalCard.top + 64.0f,
            m.modalCard.right - 22.0f, m.modalCard.top + 118.0f);
        draw::FillRoundRect(ui, warnBox, 10.0f, Theme::RISK_DANGER_BG);
        draw::DrawRoundRect(ui, warnBox, 10.0f, Theme::RISK_DANGER_BORDER, 1.3f);
        draw::DrawTextClipped(
            ui,
            L"CẢNH BÁO MẤT DỮ LIỆU: Toàn bộ tệp trên phân vùng này sẽ bị XÓA SẠCH khi định dạng nhanh. Sora Utility đã khóa cứng ổ OS/EFI/Recovery.",
            fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall,
            D2D1::RectF(warnBox.left + 14.0f, warnBox.top + 6.0f, warnBox.right - 14.0f, warnBox.bottom - 6.0f),
            Theme::RISK_DANGER_TEXT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            true);

        draw::DrawTextClipped(
            ui, L"Chọn hệ thống tệp:", ui.fontBadge,
            D2D1::RectF(m.modalCard.left + 22.0f, m.modalFsChipRects[0].top - 20.0f, m.modalCard.right - 22.0f, m.modalFsChipRects[0].top - 2.0f),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        for (int i = 0; i < kQuickChipCount; ++i) {
            const D2D1_RECT_F& fr = m.modalFsChipRects[static_cast<size_t>(i)];
            const bool active = (modalFormatFs_ == kFormatFsChips[static_cast<size_t>(i)]);
            const bool hov = (hover_.kind == HitKind::ModalFsChip && hover_.index == i);
            draw::FillRoundRect(ui, fr, 8.0f,
                                active ? Theme::ACCENT_SOFT_BG : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_SURFACE_SUBTLE));
            draw::DrawRoundRect(ui, fr, 8.0f, active ? Theme::ACCENT_PRIMARY : Theme::BORDER_DEFAULT, active ? 1.5f : 1.0f);
            draw::DrawTextClipped(
                ui, kFormatFsChips[static_cast<size_t>(i)], fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontBadge,
                fr, active ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        renderLabelInputAndChips(L"Nhãn phân vùng sau khi định dạng:");
    } else if (modalKind_ == ModalKind::ChangeLetter) {
        const std::wstring curStr = modalTargetDrive_
                                        ? (L"Ký tự hiện tại: " + std::wstring(1, modalTargetDrive_) + L":   →   Mới: " +
                                           (modalDriveLetter_ ? (std::wstring(1, modalDriveLetter_) + L":") : L"—"))
                                        : L"Không có ký tự hiện tại";
        draw::DrawTextEllipsis(
            ui, curStr, fontCardHead14Bold_ ? fontCardHead14Bold_ : ui.fontBody,
            D2D1::RectF(m.modalCard.left + 22.0f, m.modalCard.top + 64.0f, m.modalCard.right - 22.0f, m.modalCard.top + 92.0f),
            Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        draw::DrawTextClipped(
            ui, L"Chọn ký tự ổ đĩa trống (D–Z):", ui.fontBadge,
            D2D1::RectF(m.modalCard.left + 22.0f, m.modalCard.top + 102.0f, m.modalCard.right - 22.0f, m.modalCard.top + 120.0f),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        for (int i = 0; i < m.modalLetterCount; ++i) {
            const auto idx = static_cast<size_t>(i);
            const D2D1_RECT_F& lr = m.modalLetterRects[idx];
            const wchar_t ch = modalAvailLetters_[idx];
            const bool active = (ch == modalDriveLetter_);
            const bool hov = (hover_.kind == HitKind::ModalLetterPill && hover_.index == i);
            draw::FillRoundRect(ui, lr, 7.0f,
                                active ? Theme::ACCENT_SOFT_BG : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_SURFACE_SUBTLE));
            draw::DrawRoundRect(ui, lr, 7.0f, active ? Theme::ACCENT_PRIMARY : Theme::BORDER_DEFAULT, active ? 1.4f : 1.0f);
            draw::DrawTextClipped(ui, std::wstring(1, ch) + L":", fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontBadge,
                                  lr, active ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY,
                                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        const D2D1_RECT_F noteR = D2D1::RectF(
            m.modalCard.left + 22.0f, m.modalCard.top + 168.0f, m.modalCard.right - 22.0f, m.modalCard.top + 200.0f);
        draw::FillRoundRect(ui, noteR, 8.0f, Theme::STATUS_WARN_BG);
        draw::DrawTextEllipsis(
            ui, L"Lưu ý: Các lối tắt/ứng dụng trỏ cứng tới ký tự cũ có thể cần cập nhật lại đường dẫn.",
            ui.fontSmall, D2D1::RectF(noteR.left + 10.0f, noteR.top, noteR.right - 10.0f, noteR.bottom),
            Theme::STATUS_WARN, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else if (modalKind_ == ModalKind::Properties) {
        const PartitionSegment& ps = modalPropsSeg_;
        const std::array<std::pair<std::wstring, std::wstring>, 7> rows = {{
            {L"Ổ đĩa vật lý", L"Disk " + std::to_wstring(previewDisk_.diskIndex) + L" • " + previewDisk_.model},
            {L"Giao tiếp / Kiểu", previewDisk_.busType + L" • " + previewDisk_.mediaType + L" • " + previewDisk_.partitionStyle},
            {L"S.M.A.R.T.", previewDisk_.healthStatus.empty() ? L"Tốt" : previewDisk_.healthStatus},
            {L"Phân vùng / Nhãn", SegmentDisplayName(ps) + L" (#" + std::to_wstring(ps.partitionNumber) + L")"},
            {L"Hệ thống tệp / Cỡ", (ps.fileSystem.empty() ? L"RAW" : ps.fileSystem) + L" • " + PartitionEngine::FormatBytesHuman(ps.sizeBytes)},
            {L"Offset / 4K Alignment", std::to_wstring(ps.offsetBytes) + L" B — " +
                                       (ps.is4kAligned ? L"Đã căn chỉnh chuẩn 4K" : L"Lệch 4K (offset % 4096 != 0)")},
            {L"Hỗ trợ TRIM", ps.supportsTrim ? L"Có (SSD TRIM được báo bởi thiết bị)" : L"Không / Chưa xác định"},
        }};

        float ry = m.modalCard.top + 66.0f;
        for (const auto& [k, v] : rows) {
            const D2D1_RECT_F rowR = D2D1::RectF(m.modalCard.left + 22.0f, ry, m.modalCard.right - 22.0f, ry + 26.0f);
            draw::FillRoundRect(ui, rowR, 6.0f, Theme::BG_CARD_TINT);
            draw::DrawTextClipped(ui, k, ui.fontBadge,
                                  D2D1::RectF(rowR.left + 10.0f, rowR.top, rowR.left + 148.0f, rowR.bottom),
                                  Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            const bool isAlignWarn = (k == L"Offset / 4K Alignment" && !ps.is4kAligned);
            draw::DrawTextEllipsis(ui, v, fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall,
                                   D2D1::RectF(rowR.left + 150.0f, rowR.top, rowR.right - 10.0f, rowR.bottom),
                                   isAlignWarn ? Theme::STATUS_WARN : Theme::TEXT_PRIMARY,
                                   DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            ry += 29.0f;
        }
    }

    // Footer Buttons: Cancel + Primary Confirm
    if (modalKind_ != ModalKind::Properties) {
        draw::DrawSecondaryButton(
            ui,
            m.modalCancelBtn,
            L"Hủy",
            hover_.kind == HitKind::ModalCancel,
            pressed_.kind == HitKind::ModalCancel,
            9.0f);
    }

    const bool confirmEnabled =
        !busy_ &&
        (modalKind_ != ModalKind::Rename || IsRenameLabelValid()) &&
        (modalKind_ != ModalKind::ChangeLetter || modalDriveLetter_ != 0);
    const bool confHov = confirmEnabled && (hover_.kind == HitKind::ModalConfirm);
    const bool confPrs = confirmEnabled && (pressed_.kind == HitKind::ModalConfirm);
    if (confirmEnabled) {
        FillRoundRectCached(
            ui,
            confPrs ? brPrimaryBtnPress_ : (confHov ? brPrimaryBtnHover_ : brPrimaryBtn_),
            m.modalConfirmBtn,
            9.0f,
            Theme::BTN_PRIMARY_BG);
    } else {
        draw::FillRoundRect(ui, m.modalConfirmBtn, 9.0f, Theme::BADGE_DISABLED_BG);
        draw::DrawRoundRect(ui, m.modalConfirmBtn, 9.0f, Theme::BORDER_DEFAULT, 1.0f);
    }
    draw::DrawTextClipped(
        ui,
        confirmText,
        fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontBody,
        m.modalConfirmBtn,
        confirmEnabled ? Theme::TEXT_ON_ACCENT : Theme::TEXT_MUTED,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

} // namespace volt
