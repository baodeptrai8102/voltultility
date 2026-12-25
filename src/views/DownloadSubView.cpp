#include "views/DownloadSubView.h"

#include <windows.h>
#include <shobjidl.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "ui/Theme.h"

namespace volt {
namespace {

constexpr float kPadX = 22.0f;
constexpr float kCardRadius = 14.0f;
constexpr float kBtnRadius = 10.0f;
constexpr float kBottomScrollPad = 108.0f; // >= 96px clearance for floating BottomDock

template <typename T>
void SafeRelease(T*& p) noexcept {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

ID2D1LinearGradientBrush* CreateVertGrad(ID2D1RenderTarget* rt,
                                         const D2D1_COLOR_F& c0,
                                         const D2D1_COLOR_F& c1) noexcept {
    if (!rt) return nullptr;
    const D2D1_GRADIENT_STOP stops[2] = {{0.0f, c0}, {1.0f, c1}};
    ID2D1GradientStopCollection* sc = nullptr;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &sc)) || !sc) return nullptr;
    ID2D1LinearGradientBrush* br = nullptr;
    const auto props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, 1.0f));
    (void)rt->CreateLinearGradientBrush(props, sc, &br);
    sc->Release();
    return br;
}

void FillGradRoundRect(const UiResources& ui,
                       ID2D1LinearGradientBrush* br,
                       const D2D1_RECT_F& r,
                       float radius,
                       const D2D1_COLOR_F& fallback) noexcept {
    if (!ui.rt) return;
    if (br) {
        br->SetStartPoint(D2D1::Point2F(r.left, r.top));
        br->SetEndPoint(D2D1::Point2F(r.left, r.bottom));
        br->SetOpacity((std::clamp)(ui.contentAlpha, 0.0f, 1.0f));
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), br);
    } else {
        draw::FillRoundRect(ui, r, radius, fallback);
    }
}

std::wstring FormatBytesMB(uint64_t bytes) {
    wchar_t buf[64]{};
    const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mb >= 1024.0) {
        swprintf_s(buf, L"%.2f GB", mb / 1024.0);
    } else if (mb >= 1.0) {
        swprintf_s(buf, L"%.1f MB", mb);
    } else if (bytes >= 1024) {
        swprintf_s(buf, L"%.0f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        swprintf_s(buf, L"%llu B", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

std::wstring FormatSpeed(double bps) {
    wchar_t buf[64]{};
    if (bps <= 1.0) return L"0 KB/s";
    const double mb = bps / (1024.0 * 1024.0);
    if (mb >= 1.0) {
        swprintf_s(buf, L"%.2f MB/s", mb);
    } else {
        swprintf_s(buf, L"%.0f KB/s", bps / 1024.0);
    }
    return buf;
}

std::wstring FormatEta(int64_t sec) {
    if (sec < 0) return L"—";
    wchar_t buf[64]{};
    if (sec >= 3600) {
        swprintf_s(buf, L"%lldg %02lldp", sec / 3600, (sec % 3600) / 60);
    } else if (sec >= 60) {
        swprintf_s(buf, L"%lldp %02llds", sec / 60, sec % 60);
    } else {
        swprintf_s(buf, L"%llds", sec);
    }
    return buf;
}

std::wstring StatusLabel(DownloadStatus st) {
    switch (st) {
    case DownloadStatus::Probing:     return L"Đang kiểm tra";
    case DownloadStatus::Downloading: return L"Đang tải";
    case DownloadStatus::Paused:      return L"Tạm dừng";
    case DownloadStatus::Completed:   return L"Hoàn tất";
    case DownloadStatus::Failed:      return L"Lỗi";
    case DownloadStatus::Cancelled:   return L"Đã hủy";
    default:                          return L"Chờ";
    }
}

D2D1_COLOR_F StatusColor(DownloadStatus st) noexcept {
    switch (st) {
    case DownloadStatus::Downloading: return Theme::GetActiveTheme().accent;
    case DownloadStatus::Probing:     return D2D1::ColorF(0x0284C7);
    case DownloadStatus::Paused:      return Theme::STATUS_WARN;
    case DownloadStatus::Completed:   return Theme::STATUS_OK;
    case DownloadStatus::Failed:      return Theme::STATUS_ERROR;
    default:                          return Theme::TEXT_SECONDARY;
    }
}

// ============================================================================
// Crisp Zero-Allocation Vector Icons (round cap/join, ZERO lightning!)
// ============================================================================

void DrawDownloadTrayIcon(const UiResources& ui, float cx, float cy, float s,
                          const D2D1_COLOR_F& col, ID2D1StrokeStyle* ss, float strokeW = 1.8f) noexcept {
    if (!ui.rt || !ui.brush) return;
    ui.brush->SetColor(draw::ApplyContentAlpha(ui, col));
    // Vertical arrow
    ui.rt->DrawLine(D2D1::Point2F(cx, cy - s * 0.78f), D2D1::Point2F(cx, cy + s * 0.25f), ui.brush, strokeW, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - s * 0.42f, cy - s * 0.14f), D2D1::Point2F(cx, cy + s * 0.28f), ui.brush, strokeW, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + s * 0.42f, cy - s * 0.14f), D2D1::Point2F(cx, cy + s * 0.28f), ui.brush, strokeW, ss);
    // Rounded U tray
    ui.rt->DrawLine(D2D1::Point2F(cx - s * 0.76f, cy + s * 0.26f), D2D1::Point2F(cx - s * 0.76f, cy + s * 0.68f), ui.brush, strokeW, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - s * 0.76f, cy + s * 0.68f), D2D1::Point2F(cx + s * 0.76f, cy + s * 0.68f), ui.brush, strokeW, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + s * 0.76f, cy + s * 0.68f), D2D1::Point2F(cx + s * 0.76f, cy + s * 0.26f), ui.brush, strokeW, ss);
}

void DrawLinkIcon(const UiResources& ui, float cx, float cy,
                  const D2D1_COLOR_F& col, ID2D1StrokeStyle* ss) noexcept {
    if (!ui.rt || !ui.brush) return;
    ui.brush->SetColor(draw::ApplyContentAlpha(ui, col));
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 6.8f, cy - 3.2f, cx + 0.6f, cy + 3.2f), 3.0f, 3.0f), ui.brush, 1.45f, ss);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 0.6f, cy - 3.2f, cx + 6.8f, cy + 3.2f), 3.0f, 3.0f), ui.brush, 1.45f, ss);
}

void DrawClipboardIcon(const UiResources& ui, float cx, float cy,
                       const D2D1_COLOR_F& col, ID2D1StrokeStyle* ss) noexcept {
    if (!ui.rt || !ui.brush) return;
    ui.brush->SetColor(draw::ApplyContentAlpha(ui, col));
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 5.0f, cy - 4.4f, cx + 5.0f, cy + 6.0f), 1.6f, 1.6f), ui.brush, 1.4f, ss);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 2.6f, cy - 6.2f, cx + 2.6f, cy - 3.2f), 1.1f, 1.1f), ui.brush, 1.35f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 2.4f, cy + 0.4f), D2D1::Point2F(cx + 2.4f, cy + 0.4f), ui.brush, 1.2f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 2.4f, cy + 3.1f), D2D1::Point2F(cx + 1.4f, cy + 3.1f), ui.brush, 1.2f, ss);
}

void DrawFolderIcon(const UiResources& ui, float cx, float cy,
                    const D2D1_COLOR_F& col, ID2D1StrokeStyle* ss) noexcept {
    if (!ui.rt || !ui.brush) return;
    ui.brush->SetColor(draw::ApplyContentAlpha(ui, col));
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 6.4f, cy - 3.4f, cx + 6.4f, cy + 5.2f), 1.8f, 1.8f), ui.brush, 1.4f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 6.0f, cy - 3.4f), D2D1::Point2F(cx - 4.4f, cy - 5.6f), ui.brush, 1.4f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 4.4f, cy - 5.6f), D2D1::Point2F(cx - 0.6f, cy - 5.6f), ui.brush, 1.4f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 0.6f, cy - 5.6f), D2D1::Point2F(cx + 0.9f, cy - 3.4f), ui.brush, 1.4f, ss);
}

void DrawLayersIcon(const UiResources& ui, float cx, float cy,
                    const D2D1_COLOR_F& col, ID2D1StrokeStyle* ss) noexcept {
    if (!ui.rt || !ui.brush) return;
    ui.brush->SetColor(draw::ApplyContentAlpha(ui, col));
    // Diamond top + 2 subtle stacked chevrons
    ui.rt->DrawLine(D2D1::Point2F(cx, cy - 5.6f), D2D1::Point2F(cx + 6.2f, cy - 2.6f), ui.brush, 1.35f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + 6.2f, cy - 2.6f), D2D1::Point2F(cx, cy + 0.4f), ui.brush, 1.35f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx, cy + 0.4f), D2D1::Point2F(cx - 6.2f, cy - 2.6f), ui.brush, 1.35f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 6.2f, cy - 2.6f), D2D1::Point2F(cx, cy - 5.6f), ui.brush, 1.35f, ss);

    ui.rt->DrawLine(D2D1::Point2F(cx - 6.2f, cy + 1.0f), D2D1::Point2F(cx, cy + 3.8f), ui.brush, 1.35f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx, cy + 3.8f), D2D1::Point2F(cx + 6.2f, cy + 1.0f), ui.brush, 1.35f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 6.2f, cy + 3.8f), D2D1::Point2F(cx, cy + 6.6f), ui.brush, 1.35f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx, cy + 6.6f), D2D1::Point2F(cx + 6.2f, cy + 3.8f), ui.brush, 1.35f, ss);
}

void DrawFileIcon(const UiResources& ui, float cx, float cy,
                  const D2D1_COLOR_F& col, ID2D1StrokeStyle* ss) noexcept {
    if (!ui.rt || !ui.brush) return;
    ui.brush->SetColor(draw::ApplyContentAlpha(ui, col));
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 5.6f, cy - 7.0f, cx + 5.6f, cy + 7.0f), 1.6f, 1.6f), ui.brush, 1.4f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 3.0f, cy - 1.8f), D2D1::Point2F(cx + 3.0f, cy - 1.8f), ui.brush, 1.25f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 3.0f, cy + 1.5f), D2D1::Point2F(cx + 3.0f, cy + 1.5f), ui.brush, 1.25f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 3.0f, cy + 4.4f), D2D1::Point2F(cx + 1.2f, cy + 4.4f), ui.brush, 1.25f, ss);
}

void DrawCloudDownloadIcon(const UiResources& ui, float cx, float cy,
                           const D2D1_COLOR_F& col, ID2D1StrokeStyle* ss) noexcept {
    if (!ui.rt || !ui.brush) return;
    ui.brush->SetColor(draw::ApplyContentAlpha(ui, col));
    // Soft cloud silhouette (circles + baseline)
    ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 7.5f, cy + 0.5f), 5.5f, 5.5f), ui.brush, 1.7f, ss);
    ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 1.0f, cy - 4.5f), 7.2f, 6.8f), ui.brush, 1.7f, ss);
    ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 7.6f, cy + 0.2f), 5.8f, 5.8f), ui.brush, 1.7f, ss);
    // Clean interior mask with tinted circle bg
    ui.brush->SetColor(Theme::ICON_BOX_BG);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 7.3f, cy + 0.8f), 4.7f, 4.7f), ui.brush);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 1.0f, cy - 4.2f), 6.4f, 6.0f), ui.brush);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 7.3f, cy + 0.6f), 5.0f, 5.0f), ui.brush);
    ui.rt->FillRectangle(D2D1::RectF(cx - 7.5f, cy + 0.5f, cx + 7.5f, cy + 6.5f), ui.brush);
    // Flat bottom line + downward arrow
    ui.brush->SetColor(draw::ApplyContentAlpha(ui, col));
    ui.rt->DrawLine(D2D1::Point2F(cx - 8.2f, cy + 6.0f), D2D1::Point2F(cx - 4.2f, cy + 6.0f), ui.brush, 1.7f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + 4.2f, cy + 6.0f), D2D1::Point2F(cx + 8.2f, cy + 6.0f), ui.brush, 1.7f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx, cy - 1.5f), D2D1::Point2F(cx, cy + 10.2f), ui.brush, 1.9f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx - 4.0f, cy + 6.4f), D2D1::Point2F(cx, cy + 10.4f), ui.brush, 1.9f, ss);
    ui.rt->DrawLine(D2D1::Point2F(cx + 4.0f, cy + 6.4f), D2D1::Point2F(cx, cy + 10.4f), ui.brush, 1.9f, ss);
}

} // namespace

DownloadSubView::DownloadSubView() = default;
DownloadSubView::~DownloadSubView() {
    ReleaseCachedResources();
}

void DownloadSubView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (!ui.rt || !ui.factory) return;
    if (!roundStroke_) {
        const auto props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
        (void)ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStroke_);
    }
    if (ui.dw && !fontTitle_) {
        auto makeFmt = [&](float sz, DWRITE_FONT_WEIGHT w) -> IDWriteTextFormat* {
            IDWriteTextFormat* f = nullptr;
            if (FAILED(ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                                               DWRITE_FONT_STRETCH_NORMAL, sz, L"vi-VN", &f)) || !f) {
                (void)ui.dw->CreateTextFormat(Theme::FONT_FAMILY_FALLBACK, nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                                              DWRITE_FONT_STRETCH_NORMAL, sz, L"vi-VN", &f);
            }
            if (f) f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            return f;
        };
        fontTitle_     = makeFmt(19.0f, DWRITE_FONT_WEIGHT_BOLD);
        fontBody_      = makeFmt(12.5f, DWRITE_FONT_WEIGHT_REGULAR);
        fontBodySemi_  = makeFmt(12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fontSmall_     = makeFmt(11.5f, DWRITE_FONT_WEIGHT_REGULAR);
        fontSmallSemi_ = makeFmt(11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fontBadge_     = makeFmt(10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    }
    if (cachedRt_ != ui.rt) {
        SafeRelease(cardGradBrush_);
        SafeRelease(ctaGradBrush_);
        SafeRelease(ctaHoverBrush_);
        cachedRt_ = ui.rt;
    }
    if (!cardGradBrush_) {
        cardGradBrush_ = CreateVertGrad(ui.rt, Theme::BG_CARD_TOP, Theme::BG_CARD_BOTTOM);
    }
    if (!ctaGradBrush_) {
        ctaGradBrush_ = CreateVertGrad(ui.rt, Theme::BTN_PRIMARY_TOP, Theme::BTN_PRIMARY_BOTTOM);
    }
    if (!ctaHoverBrush_) {
        ctaHoverBrush_ = CreateVertGrad(ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
    }
}

void DownloadSubView::ReleaseCachedResources() noexcept {
    cachedRt_ = nullptr;
    SafeRelease(roundStroke_);
    SafeRelease(cardGradBrush_);
    SafeRelease(ctaGradBrush_);
    SafeRelease(ctaHoverBrush_);
    SafeRelease(fontTitle_);
    SafeRelease(fontBody_);
    SafeRelease(fontBodySemi_);
    SafeRelease(fontSmall_);
    SafeRelease(fontSmallSemi_);
    SafeRelease(fontBadge_);
}

void DownloadSubView::SetCallbacks(DownloadSubViewCallbacks cb) {
    cb_ = std::move(cb);
}

void DownloadSubView::SetSaveDir(const std::wstring& dir) {
    if (!dir.empty()) saveDir_ = dir;
}

void DownloadSubView::SetTasks(std::vector<DownloadTaskSnapshot> tasks) {
    tasks_ = std::move(tasks);
}

bool DownloadSubView::BlurFocusedInput() noexcept {
    if (!urlFocused_) return false;
    urlFocused_ = false;
    return true;
}

DownloadSubView::Layout DownloadSubView::ComputeLayout(const D2D1_RECT_F& bounds) const {
    Layout lo{};
    const float left = bounds.left + kPadX;
    const float right = bounds.right - kPadX;
    const float top = bounds.top + 12.0f;

    // Header row with icon box + title + badge + subtitle + live stats chip
    lo.headerIconBox = D2D1::RectF(left, top + 2.0f, left + 40.0f, top + 42.0f);
    lo.headerTitleRect = D2D1::RectF(left + 52.0f, top, left + 252.0f, top + 26.0f);
    lo.headerBadgeRect = D2D1::RectF(lo.headerTitleRect.right + 4.0f, top + 3.0f, lo.headerTitleRect.right + 86.0f, top + 23.0f);
    lo.statsChipRect = D2D1::RectF(right - 224.0f, top + 7.0f, right, top + 35.0f);
    lo.headerSubRect = D2D1::RectF(left + 52.0f, top + 25.0f, lo.statsChipRect.left - 12.0f, top + 44.0f);

    // Main input card (bo 14px, padding 18px)
    const float cardTop = top + 56.0f;
    const float pad = 18.0f;
    const float r1H = 40.0f;
    const float r2H = 38.0f;
    const float r3H = 38.0f;
    const float rowGap = 12.0f;
    const float cardH = pad * 2.0f + r1H + r2H + r3H + rowGap * 2.0f;
    lo.topCard = D2D1::RectF(left, cardTop, right, cardTop + cardH);

    // Row 1: URL input + clear + Paste button
    const float r1Top = cardTop + pad;
    lo.pasteBtn = D2D1::RectF(right - pad - 114.0f, r1Top, right - pad, r1Top + r1H);
    lo.urlBox = D2D1::RectF(left + pad, r1Top, lo.pasteBtn.left - 10.0f, r1Top + r1H);
    lo.clearUrlBtn = D2D1::RectF(lo.urlBox.right - 32.0f, r1Top + 6.0f, lo.urlBox.right - 6.0f, r1Top + r1H - 6.0f);

    // Row 2: Folder input + Pick Folder button
    const float r2Top = r1Top + r1H + rowGap;
    lo.pickFolderBtn = D2D1::RectF(right - pad - 140.0f, r2Top, right - pad, r2Top + r2H);
    lo.folderBox = D2D1::RectF(left + pad, r2Top, lo.pickFolderBtn.left - 10.0f, r2Top + r2H);

    // Row 3: Segmented control (8 / 16 luồng) left + Primary Start CTA right
    const float r3Top = r2Top + r2H + rowGap;
    lo.segWrap = D2D1::RectF(left + pad, r3Top, left + pad + 242.0f, r3Top + r3H);
    lo.threads8Btn = D2D1::RectF(lo.segWrap.left + 3.0f, r3Top + 3.0f, lo.segWrap.left + 118.0f, r3Top + r3H - 3.0f);
    lo.threads16Btn = D2D1::RectF(lo.threads8Btn.right + 4.0f, r3Top + 3.0f, lo.segWrap.right - 3.0f, r3Top + r3H - 3.0f);
    lo.startBtn = D2D1::RectF(right - pad - 152.0f, r3Top, right - pad, r3Top + r3H);

    // Task list header
    const float lhTop = lo.topCard.bottom + 18.0f;
    lo.listHeaderRect = D2D1::RectF(left, lhTop, right, lhTop + 26.0f);
    lo.clearDoneBtn = D2D1::RectF(right - 116.0f, lhTop - 1.0f, right, lhTop + 25.0f);

    // Scrollable task list clip area (padding >= 108px above BottomDock)
    lo.listClipRect = D2D1::RectF(left - 2.0f, lhTop + 32.0f, right + 2.0f, bounds.bottom);
    const float emptyAvailH = (std::max)(160.0f, (bounds.bottom - kBottomScrollPad) - lo.listClipRect.top);
    const float emptyH = (std::clamp)(emptyAvailH, 168.0f, 224.0f);
    lo.emptyCardRect = D2D1::RectF(left, lo.listClipRect.top + 4.0f, right, lo.listClipRect.top + 4.0f + emptyH);

    const float scrollY = scroll_.CurrentY();
    float curY = lo.listClipRect.top - scrollY;
    const float rowH = 98.0f;
    const float rGap = 10.0f;

    lo.rows.reserve(tasks_.size());
    for (size_t i = 0; i < tasks_.size(); ++i) {
        TaskRowRects rr{};
        rr.card = D2D1::RectF(left, curY, right, curY + rowH);
        const float btnY = rr.card.bottom - 36.0f;
        const float btnH = 26.0f;
        float bx = rr.card.right - 14.0f;

        if (tasks_[i].status == DownloadStatus::Completed) {
            rr.cancelBtn = D2D1::RectF(bx - 64.0f, btnY, bx, btnY + btnH);
            bx = rr.cancelBtn.left - 8.0f;
            rr.openFolderBtn = D2D1::RectF(bx - 104.0f, btnY, bx, btnY + btnH);
            bx = rr.openFolderBtn.left - 8.0f;
            rr.openFileBtn = D2D1::RectF(bx - 80.0f, btnY, bx, btnY + btnH);
        } else if (tasks_[i].status == DownloadStatus::Failed) {
            rr.cancelBtn = D2D1::RectF(bx - 64.0f, btnY, bx, btnY + btnH);
            bx = rr.cancelBtn.left - 8.0f;
            rr.openFolderBtn = D2D1::RectF(bx - 110.0f, btnY, bx, btnY + btnH); // "Mở trình duyệt"
            bx = rr.openFolderBtn.left - 8.0f;
            rr.pauseResumeBtn = D2D1::RectF(bx - 80.0f, btnY, bx, btnY + btnH); // "Thử lại"
        } else {
            rr.cancelBtn = D2D1::RectF(bx - 86.0f, btnY, bx, btnY + btnH);
            bx = rr.cancelBtn.left - 8.0f;
            rr.pauseResumeBtn = D2D1::RectF(bx - 96.0f, btnY, bx, btnY + btnH);
        }
        lo.rows.push_back(rr);
        curY += rowH + rGap;
    }
    lo.contentHeight = static_cast<float>(tasks_.size()) * (rowH + rGap) + kBottomScrollPad;
    return lo;
}

DownloadSubView::HitResult DownloadSubView::HitTest(float x, float y, const Layout& lo) const {
    if (draw::PointInRect(x, y, lo.clearUrlBtn) && !urlText_.empty()) return {HitKind::ClearUrlBtn, 0};
    if (draw::PointInRect(x, y, lo.pasteBtn)) return {HitKind::PasteBtn, 0};
    if (draw::PointInRect(x, y, lo.urlBox)) return {HitKind::UrlBox, 0};
    if (draw::PointInRect(x, y, lo.pickFolderBtn)) return {HitKind::PickFolderBtn, 0};
    if (draw::PointInRect(x, y, lo.threads8Btn)) return {HitKind::Threads8Btn, 0};
    if (draw::PointInRect(x, y, lo.threads16Btn)) return {HitKind::Threads16Btn, 0};
    if (draw::PointInRect(x, y, lo.startBtn)) return {HitKind::StartBtn, 0};
    if (draw::PointInRect(x, y, lo.clearDoneBtn)) return {HitKind::ClearDoneBtn, 0};

    if (draw::PointInRect(x, y, lo.listClipRect)) {
        for (int i = 0; i < static_cast<int>(lo.rows.size()); ++i) {
            const auto& r = lo.rows[static_cast<size_t>(i)];
            if (tasks_[static_cast<size_t>(i)].status == DownloadStatus::Completed) {
                if (draw::PointInRect(x, y, r.openFileBtn)) return {HitKind::TaskOpenFile, i};
                if (draw::PointInRect(x, y, r.openFolderBtn)) return {HitKind::TaskOpenFolder, i};
                if (draw::PointInRect(x, y, r.cancelBtn)) return {HitKind::TaskCancelRemove, i};
            } else if (tasks_[static_cast<size_t>(i)].status == DownloadStatus::Failed) {
                if (draw::PointInRect(x, y, r.pauseResumeBtn)) return {HitKind::TaskPauseResume, i};
                if (draw::PointInRect(x, y, r.openFolderBtn)) return {HitKind::TaskOpenFolder, i};
                if (draw::PointInRect(x, y, r.cancelBtn)) return {HitKind::TaskCancelRemove, i};
            } else {
                if (draw::PointInRect(x, y, r.pauseResumeBtn)) return {HitKind::TaskPauseResume, i};
                if (draw::PointInRect(x, y, r.cancelBtn)) return {HitKind::TaskCancelRemove, i};
            }
        }
    }
    return {};
}

void DownloadSubView::Render(const UiResources& ui, const D2D1_RECT_F& contentBounds) {
    if (!ui.rt || !ui.brush) return;
    EnsureCachedResources(ui);
    lastBounds_ = contentBounds;
    const Layout lo = ComputeLayout(contentBounds);
    const auto& th = Theme::GetActiveTheme();

    const float viewH = (std::max)(1.0f, lo.listClipRect.bottom - lo.listClipRect.top);
    scroll_.SetMaxScroll((std::max)(0.0f, lo.contentHeight - viewH));

    // Aggregate live header stats
    int activeCount = 0;
    double totalSpeedBps = 0.0;
    bool hasCompleted = false;
    for (const auto& t : tasks_) {
        if (t.status == DownloadStatus::Downloading || t.status == DownloadStatus::Probing) {
            ++activeCount;
            totalSpeedBps += t.speedBytesPerSec;
        }
        if (t.status == DownloadStatus::Completed || t.status == DownloadStatus::Cancelled) {
            hasCompleted = true;
        }
    }

    // 1. Header
    draw::DrawIconBox(ui, lo.headerIconBox, 11.0f);
    DrawDownloadTrayIcon(ui,
                         (lo.headerIconBox.left + lo.headerIconBox.right) * 0.5f,
                         (lo.headerIconBox.top + lo.headerIconBox.bottom) * 0.5f,
                         10.0f, Theme::ICON_STROKE, roundStroke_, 1.9f);

    draw::DrawTextClipped(ui, L"Tải nhanh đa luồng", fontTitle_ ? fontTitle_ : ui.fontTitle,
                          lo.headerTitleRect, Theme::HEADER_TITLE_DEEP,
                          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    draw::DrawPastelBadge(ui, lo.headerBadgeRect, L"MDM nội bộ",
                          Theme::ACCENT_SOFT_BG, Theme::BORDER_ACTIVE, Theme::ACCENT_TEXT, 10.0f);

    draw::DrawTextEllipsis(ui,
                           L"Tự chia 8–16 luồng tăng tốc & tiếp tục tải ngầm bền bỉ khi chuyển tab hoặc thu khay.",
                           fontSmall_ ? fontSmall_ : ui.fontSmall,
                           lo.headerSubRect, Theme::TEXT_SECONDARY,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Stats chip on right
    const std::wstring statsText = L"Đang tải: " + std::to_wstring(activeCount) +
                                   L"  •  Tốc độ: " + FormatSpeed(totalSpeedBps);
    draw::DrawPastelBadge(ui, lo.statsChipRect, statsText,
                          activeCount > 0 ? Theme::STATUS_OK_BG : Theme::BG_CARD_TINT,
                          activeCount > 0 ? Theme::BTN_OK_BORDER : Theme::BORDER_DEFAULT,
                          activeCount > 0 ? Theme::STATUS_OK : Theme::TEXT_SECONDARY, 14.0f);

    // 2. Main Input Card (gradient #FFFFFF -> #F5FAFF, bo 14px)
    FillGradRoundRect(ui, cardGradBrush_, lo.topCard, kCardRadius, Theme::BG_CARD_TOP);
    draw::DrawRoundRect(ui, lo.topCard, kCardRadius, Theme::BORDER_DEFAULT, 1.0f);

    auto drawSecBtn = [&](const D2D1_RECT_F& r, const wchar_t* label, bool hovered,
                          int iconKind /* 0=none, 1=clip, 2=folder */) {
        draw::FillRoundRect(ui, r, kBtnRadius, hovered ? Theme::BTN_SEC_HOVER_BG : Theme::BTN_SEC_BG);
        draw::DrawRoundRect(ui, r, kBtnRadius, hovered ? th.accent : Theme::BTN_SEC_BORDER, 1.0f);
        const D2D1_COLOR_F fg = hovered ? Theme::ACCENT_TEXT : Theme::BTN_SEC_TEXT;
        const float cy = (r.top + r.bottom) * 0.5f;
        float txLeft = r.left + 10.0f;
        if (iconKind == 1) {
            DrawClipboardIcon(ui, r.left + 20.0f, cy, fg, roundStroke_);
            txLeft = r.left + 32.0f;
        } else if (iconKind == 2) {
            DrawFolderIcon(ui, r.left + 20.0f, cy, fg, roundStroke_);
            txLeft = r.left + 33.0f;
        }
        draw::DrawTextClipped(ui, label, fontSmallSemi_ ? fontSmallSemi_ : ui.fontSmall,
                              D2D1::RectF(txLeft, r.top, r.right - 8.0f, r.bottom),
                              fg, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    };

    // Row 1: URL input + icon link + Paste button
    draw::FillRoundRect(ui, lo.urlBox, kBtnRadius, Theme::BG_SURFACE_SUBTLE);
    draw::DrawRoundRect(ui, lo.urlBox, kBtnRadius, urlFocused_ ? th.accent : Theme::BORDER_DEFAULT,
                        urlFocused_ ? 1.5f : 1.0f);
    DrawLinkIcon(ui, lo.urlBox.left + 20.0f, (lo.urlBox.top + lo.urlBox.bottom) * 0.5f,
                 urlFocused_ ? th.accent : Theme::TEXT_MUTED, roundStroke_);

    const std::wstring urlDisplay = urlText_.empty()
                                        ? L"Dán đường dẫn tải trực tiếp (https://...) hoặc nhấn Ctrl+V"
                                        : (urlFocused_ ? (urlText_ + L"|") : urlText_);
    draw::DrawTextEllipsis(ui, urlDisplay, fontBody_ ? fontBody_ : ui.fontBody,
                           D2D1::RectF(lo.urlBox.left + 38.0f, lo.urlBox.top,
                                       urlText_.empty() ? (lo.urlBox.right - 12.0f) : (lo.clearUrlBtn.left - 4.0f),
                                       lo.urlBox.bottom),
                           urlText_.empty() ? Theme::TEXT_MUTED : Theme::TEXT_PRIMARY,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    if (!urlText_.empty()) {
        const float cx = (lo.clearUrlBtn.left + lo.clearUrlBtn.right) * 0.5f;
        const float cy = (lo.clearUrlBtn.top + lo.clearUrlBtn.bottom) * 0.5f;
        const D2D1_COLOR_F xc = (hover_.kind == HitKind::ClearUrlBtn) ? Theme::STATUS_ERROR : Theme::TEXT_MUTED;
        draw::DrawLine(ui, cx - 4.0f, cy - 4.0f, cx + 4.0f, cy + 4.0f, xc, 1.5f);
        draw::DrawLine(ui, cx + 4.0f, cy - 4.0f, cx - 4.0f, cy + 4.0f, xc, 1.5f);
    }

    drawSecBtn(lo.pasteBtn, L"Dán link", hover_.kind == HitKind::PasteBtn, 1);

    // Row 2: Save Folder + icon folder + Pick Folder button
    draw::FillRoundRect(ui, lo.folderBox, kBtnRadius, Theme::BG_SURFACE_SUBTLE);
    draw::DrawRoundRect(ui, lo.folderBox, kBtnRadius, Theme::BORDER_DEFAULT, 1.0f);
    DrawFolderIcon(ui, lo.folderBox.left + 20.0f, (lo.folderBox.top + lo.folderBox.bottom) * 0.5f,
                   Theme::TEXT_SECONDARY, roundStroke_);
    const std::wstring fldShow = L"Lưu vào: " + (saveDir_.empty() ? L"Downloads" : saveDir_);
    draw::DrawTextEllipsis(ui, fldShow, fontSmall_ ? fontSmall_ : ui.fontSmall,
                           D2D1::RectF(lo.folderBox.left + 38.0f, lo.folderBox.top,
                                       lo.folderBox.right - 12.0f, lo.folderBox.bottom),
                           Theme::TEXT_SECONDARY,
                           DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    drawSecBtn(lo.pickFolderBtn, L"Chọn thư mục", hover_.kind == HitKind::PickFolderBtn, 2);

    // Row 3: Segmented control (8 luồng | 16 luồng)
    draw::FillRoundRect(ui, lo.segWrap, kBtnRadius, Theme::SEG_WRAP_BG);
    draw::DrawRoundRect(ui, lo.segWrap, kBtnRadius, Theme::BORDER_DEFAULT, 1.0f);
    auto drawSegItem = [&](const D2D1_RECT_F& r, const wchar_t* label, bool active, bool hov) {
        if (active) {
            draw::FillRoundRect(ui, r, 7.5f, Theme::BG_CARD_TOP);
            draw::DrawRoundRect(ui, r, 7.5f, th.accent, 1.25f);
        } else if (hov) {
            draw::FillRoundRect(ui, r, 7.5f, Theme::BG_SURFACE_HOVER);
        }
        const D2D1_COLOR_F fg = active ? Theme::ACCENT_TEXT : (hov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY);
        const float cy = (r.top + r.bottom) * 0.5f;
        DrawLayersIcon(ui, r.left + 20.0f, cy, fg, roundStroke_);
        draw::DrawTextClipped(ui, label, fontSmallSemi_ ? fontSmallSemi_ : ui.fontSmall,
                              D2D1::RectF(r.left + 32.0f, r.top, r.right - 6.0f, r.bottom),
                              fg, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    };
    drawSegItem(lo.threads8Btn, L"8 luồng", selectedThreads_ == 8, hover_.kind == HitKind::Threads8Btn);
    drawSegItem(lo.threads16Btn, L"16 luồng", selectedThreads_ == 16, hover_.kind == HitKind::Threads16Btn);

    // Primary Start CTA (gradient blue + download arrow icon)
    FillGradRoundRect(ui, hover_.kind == HitKind::StartBtn ? ctaHoverBrush_ : ctaGradBrush_,
                      lo.startBtn, kBtnRadius, th.accent);
    DrawDownloadTrayIcon(ui, lo.startBtn.left + 28.0f, (lo.startBtn.top + lo.startBtn.bottom) * 0.5f,
                         8.0f, Theme::TEXT_ON_ACCENT, roundStroke_, 1.8f);
    draw::DrawTextClipped(ui, L"Tải nhanh", fontBodySemi_ ? fontBodySemi_ : ui.fontBody,
                          D2D1::RectF(lo.startBtn.left + 40.0f, lo.startBtn.top, lo.startBtn.right - 12.0f, lo.startBtn.bottom),
                          Theme::TEXT_ON_ACCENT, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // 3. Task List Header
    const std::wstring lhText = L"Danh sách tác vụ (" + std::to_wstring(tasks_.size()) + L")";
    draw::DrawTextClipped(ui, lhText, fontBodySemi_ ? fontBodySemi_ : ui.fontBody,
                          lo.listHeaderRect, Theme::TEXT_PRIMARY,
                          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    if (hasCompleted) {
        drawSecBtn(lo.clearDoneBtn, L"Xóa đã xong", hover_.kind == HitKind::ClearDoneBtn, 0);
    }

    // 4. Scrollable Task List (PushAxisAlignedClip — ZERO PushLayer!)
    ui.rt->PushAxisAlignedClip(lo.listClipRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    if (tasks_.empty()) {
        FillGradRoundRect(ui, cardGradBrush_, lo.emptyCardRect, kCardRadius, Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, lo.emptyCardRect, kCardRadius, Theme::BORDER_DEFAULT, 1.0f);

        const float ecx = (lo.emptyCardRect.left + lo.emptyCardRect.right) * 0.5f;
        const float ecy = (lo.emptyCardRect.top + lo.emptyCardRect.bottom) * 0.5f - 18.0f;
        draw::FillCircle(ui, ecx, ecy, 32.0f, Theme::ICON_BOX_BG);
        draw::DrawCircle(ui, ecx, ecy, 32.0f, Theme::ICON_BOX_BORDER, 1.0f);
        DrawCloudDownloadIcon(ui, ecx, ecy - 1.0f, Theme::ICON_STROKE, roundStroke_);

        draw::DrawTextClipped(ui, L"Chưa có tệp nào trong hàng đợi",
                              fontBodySemi_ ? fontBodySemi_ : ui.fontBody,
                              D2D1::RectF(lo.emptyCardRect.left + 20.0f, ecy + 40.0f,
                                          lo.emptyCardRect.right - 20.0f, ecy + 62.0f),
                              Theme::TEXT_PRIMARY,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        draw::DrawTextClipped(ui, L"Dán liên kết tải trực tiếp ở trên rồi nhấn Tải nhanh",
                              fontSmall_ ? fontSmall_ : ui.fontSmall,
                              D2D1::RectF(lo.emptyCardRect.left + 20.0f, ecy + 62.0f,
                                          lo.emptyCardRect.right - 20.0f, ecy + 82.0f),
                              Theme::TEXT_MUTED,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        for (size_t i = 0; i < tasks_.size(); ++i) {
            const auto& t = tasks_[i];
            const auto& rr = lo.rows[i];
            if (rr.card.bottom < lo.listClipRect.top || rr.card.top > lo.listClipRect.bottom) {
                continue;
            }

            FillGradRoundRect(ui, cardGradBrush_, rr.card, 12.0f, Theme::BG_CARD_TOP);
            draw::DrawRoundRect(ui, rr.card, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

            // File icon box + bold filename + status pill
            const D2D1_RECT_F fiBox = D2D1::RectF(rr.card.left + 12.0f, rr.card.top + 10.0f,
                                                  rr.card.left + 36.0f, rr.card.top + 34.0f);
            draw::DrawIconBox(ui, fiBox, 7.0f);
            DrawFileIcon(ui, (fiBox.left + fiBox.right) * 0.5f, (fiBox.top + fiBox.bottom) * 0.5f,
                         Theme::ICON_STROKE, roundStroke_);

            draw::DrawTextEllipsis(
                ui, t.fileName, fontBodySemi_ ? fontBodySemi_ : ui.fontBody,
                D2D1::RectF(fiBox.right + 10.0f, rr.card.top + 10.0f, rr.card.right - 124.0f, rr.card.top + 32.0f),
                Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            const D2D1_COLOR_F stCol = StatusColor(t.status);
            const D2D1_RECT_F pillR = D2D1::RectF(rr.card.right - 116.0f, rr.card.top + 11.0f,
                                                  rr.card.right - 14.0f, rr.card.top + 33.0f);
            draw::DrawPastelBadge(ui, pillR, StatusLabel(t.status),
                                  Theme::WithAlpha(stCol, 0.13f),
                                  Theme::WithAlpha(stCol, 0.30f),
                                  stCol, 11.0f);

            // Progress bar (total)
            const D2D1_RECT_F barTrack = D2D1::RectF(rr.card.left + 14.0f, rr.card.top + 40.0f,
                                                     rr.card.right - 14.0f, rr.card.top + 46.0f);
            draw::FillRoundRect(ui, barTrack, 3.0f, Theme::RING_TRACK_BG);
            float pct = 0.0f;
            if (t.status == DownloadStatus::Completed) {
                pct = 1.0f;
            } else if (t.totalBytes > 0) {
                pct = (std::clamp)(static_cast<float>(t.downloadedBytes) / static_cast<float>(t.totalBytes), 0.0f, 1.0f);
            }
            if (pct > 0.001f) {
                const float fillW = (barTrack.right - barTrack.left) * pct;
                draw::FillRoundRect(ui, D2D1::RectF(barTrack.left, barTrack.top, barTrack.left + fillW, barTrack.bottom),
                                    3.0f, stCol);
            }

            // Mini per-segment bars
            if (!t.segmentProgress.empty()) {
                const size_t segCount = t.segmentProgress.size();
                const float totalW = barTrack.right - barTrack.left;
                const float gap = 2.0f;
                const float segW = (std::max)(2.0f, (totalW - gap * static_cast<float>(segCount - 1)) / static_cast<float>(segCount));
                const float sy0 = rr.card.top + 50.0f;
                const float sy1 = rr.card.top + 54.0f;
                for (size_t s = 0; s < segCount; ++s) {
                    const float sx0 = barTrack.left + static_cast<float>(s) * (segW + gap);
                    draw::FillRoundRect(ui, D2D1::RectF(sx0, sy0, sx0 + segW, sy1), 1.5f, Theme::RING_TRACK_BG);
                    const float sp = (std::clamp)(t.segmentProgress[s], 0.0f, 1.0f);
                    if (sp > 0.01f) {
                        draw::FillRoundRect(ui, D2D1::RectF(sx0, sy0, sx0 + segW * sp, sy1),
                                            1.5f, Theme::WithAlpha(th.accent, 0.78f));
                    }
                }
            }

            // Meta line
            std::wstring meta;
            D2D1_COLOR_F metaCol = Theme::TEXT_SECONDARY;
            if (t.status == DownloadStatus::Failed && !t.errorMsg.empty()) {
                meta = t.errorMsg;
                metaCol = Theme::STATUS_ERROR;
            } else {
                meta = FormatBytesMB(t.downloadedBytes) + L" / " +
                       (t.totalBytes > 0 ? FormatBytesMB(t.totalBytes) : L"?") +
                       L"  •  " + std::to_wstring(static_cast<int>(pct * 100.0f + 0.5f)) + L"%";
                if (t.status == DownloadStatus::Downloading) {
                    meta += L"  •  " + FormatSpeed(t.speedBytesPerSec) +
                            L"  •  Còn " + FormatEta(t.etaSeconds) +
                            L"  •  " + std::to_wstring(t.threadCount) + L" luồng";
                }
            }
            draw::DrawTextEllipsis(
                ui, meta, fontSmall_ ? fontSmall_ : ui.fontSmall,
                D2D1::RectF(rr.card.left + 14.0f, rr.card.bottom - 34.0f, rr.card.right - 290.0f, rr.card.bottom - 10.0f),
                metaCol, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            // Row action buttons (all centered vertically)
            auto drawRowBtn = [&](const D2D1_RECT_F& r, const wchar_t* label, bool hov, bool danger = false) {
                const D2D1_COLOR_F bg = danger
                                            ? (hov ? Theme::DANGER_BTN_BG : Theme::BTN_DANGER_SOFT_BG)
                                            : (hov ? Theme::BTN_SEC_HOVER_BG : Theme::BTN_SEC_BG);
                const D2D1_COLOR_F bd = danger ? Theme::BTN_DANGER_SOFT_BORDER : (hov ? th.accent : Theme::BTN_SEC_BORDER);
                const D2D1_COLOR_F fg = danger ? Theme::STATUS_ERROR : (hov ? Theme::ACCENT_TEXT : Theme::BTN_SEC_TEXT);
                draw::FillRoundRect(ui, r, 7.0f, bg);
                draw::DrawRoundRect(ui, r, 7.0f, bd, 1.0f);
                draw::DrawTextClipped(ui, label, fontBadge_ ? fontBadge_ : ui.fontBadge, r, fg,
                                      DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            };

            const int idx = static_cast<int>(i);
            if (t.status == DownloadStatus::Completed) {
                drawRowBtn(rr.openFileBtn, L"Mở tệp", hover_.kind == HitKind::TaskOpenFile && hover_.index == idx);
                drawRowBtn(rr.openFolderBtn, L"Mở thư mục", hover_.kind == HitKind::TaskOpenFolder && hover_.index == idx);
                drawRowBtn(rr.cancelBtn, L"Xóa", hover_.kind == HitKind::TaskCancelRemove && hover_.index == idx, true);
            } else if (t.status == DownloadStatus::Failed) {
                drawRowBtn(rr.pauseResumeBtn, L"Thử lại", hover_.kind == HitKind::TaskPauseResume && hover_.index == idx);
                drawRowBtn(rr.openFolderBtn, L"Mở trình duyệt", hover_.kind == HitKind::TaskOpenFolder && hover_.index == idx);
                drawRowBtn(rr.cancelBtn, L"Xóa", hover_.kind == HitKind::TaskCancelRemove && hover_.index == idx, true);
            } else {
                const bool isRunning = (t.status == DownloadStatus::Downloading || t.status == DownloadStatus::Probing);
                drawRowBtn(rr.pauseResumeBtn, isRunning ? L"Tạm dừng" : L"Tiếp tục",
                           hover_.kind == HitKind::TaskPauseResume && hover_.index == idx);
                drawRowBtn(rr.cancelBtn, L"Hủy / Xóa", hover_.kind == HitKind::TaskCancelRemove && hover_.index == idx, true);
            }
        }
    }

    ui.rt->PopAxisAlignedClip();
}

bool DownloadSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    const HitResult next = HitTest(x, y, ComputeLayout(contentBounds));
    if (next != hover_) {
        hover_ = next;
        return true;
    }
    return false;
}

bool DownloadSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    const Layout lo = ComputeLayout(contentBounds);
    const HitResult hit = HitTest(x, y, lo);
    pressed_ = hit;
    const bool prevFocus = urlFocused_;
    urlFocused_ = (hit.kind == HitKind::UrlBox);
    return (hit.kind != HitKind::None) || (prevFocus != urlFocused_);
}

bool DownloadSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    const Layout lo = ComputeLayout(contentBounds);
    const HitResult hit = HitTest(x, y, lo);
    const HitResult down = pressed_;
    pressed_ = {};
    if (hit.kind == HitKind::None || hit != down) return false;

    switch (hit.kind) {
    case HitKind::ClearUrlBtn:
        urlText_.clear();
        return true;
    case HitKind::PasteBtn:
        PasteFromClipboard();
        return true;
    case HitKind::PickFolderBtn:
        PickSaveFolder();
        return true;
    case HitKind::Threads8Btn:
        selectedThreads_ = 8;
        return true;
    case HitKind::Threads16Btn:
        selectedThreads_ = 16;
        return true;
    case HitKind::StartBtn:
        TriggerStart();
        return true;
    case HitKind::ClearDoneBtn:
        if (cb_.onClearCompleted) cb_.onClearCompleted();
        return true;
    case HitKind::TaskPauseResume:
        if (hit.index >= 0 && hit.index < static_cast<int>(tasks_.size())) {
            const auto& t = tasks_[static_cast<size_t>(hit.index)];
            if (t.status == DownloadStatus::Downloading || t.status == DownloadStatus::Probing) {
                if (cb_.onPause) cb_.onPause(t.id);
            } else {
                if (cb_.onResume) cb_.onResume(t.id);
            }
        }
        return true;
    case HitKind::TaskCancelRemove:
        if (hit.index >= 0 && hit.index < static_cast<int>(tasks_.size())) {
            if (cb_.onCancelRemove) cb_.onCancelRemove(tasks_[static_cast<size_t>(hit.index)].id);
        }
        return true;
    case HitKind::TaskOpenFile:
        if (hit.index >= 0 && hit.index < static_cast<int>(tasks_.size())) {
            OpenPathShell(tasks_[static_cast<size_t>(hit.index)].finalPath, false);
        }
        return true;
    case HitKind::TaskOpenFolder:
        if (hit.index >= 0 && hit.index < static_cast<int>(tasks_.size())) {
            const auto& t = tasks_[static_cast<size_t>(hit.index)];
            if (t.status == DownloadStatus::Failed) {
                ::ShellExecuteW(nullptr, L"open", t.url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            } else {
                OpenPathShell(t.finalPath, true);
            }
        }
        return true;
    default:
        break;
    }
    return false;
}

bool DownloadSubView::OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    const float notches = delta / static_cast<float>(WHEEL_DELTA);
    scroll_.OnWheelNotches(notches);
    return true;
}

bool DownloadSubView::OnChar(wchar_t ch) {
    if (!urlFocused_) return false;
    if (ch == 22) { // Ctrl+V
        PasteFromClipboard();
        return true;
    }
    if (ch == L'\r' || ch == L'\n') {
        TriggerStart();
        return true;
    }
    if (ch == L'\b') {
        if (!urlText_.empty()) urlText_.pop_back();
        return true;
    }
    if (ch >= 32 && urlText_.size() < 2048) {
        urlText_.push_back(ch);
        return true;
    }
    return false;
}

bool DownloadSubView::OnKeyDown(WPARAM vk) {
    if (!urlFocused_) return false;
    if (vk == 'V' && (::GetKeyState(VK_CONTROL) & 0x8000)) {
        PasteFromClipboard();
        return true;
    }
    if (vk == 'A' && (::GetKeyState(VK_CONTROL) & 0x8000)) {
        return true;
    }
    if (vk == VK_RETURN) {
        TriggerStart();
        return true;
    }
    if (vk == VK_ESCAPE) {
        urlFocused_ = false;
        return true;
    }
    return false;
}

void DownloadSubView::OnDeactivate() {
    urlFocused_ = false;
    hover_ = {};
    pressed_ = {};
}

void DownloadSubView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

bool DownloadSubView::WantsHandCursor() const noexcept {
    return hover_.kind != HitKind::None && hover_.kind != HitKind::UrlBox;
}

bool DownloadSubView::UpdateAnimation(float dtSeconds) {
    return scroll_.Update(dtSeconds);
}

bool DownloadSubView::NeedsAnimation() const noexcept {
    return scroll_.IsAnimating();
}

void DownloadSubView::PasteFromClipboard() {
    if (!::OpenClipboard(nullptr)) return;
    HANDLE hData = ::GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const auto* txt = static_cast<const wchar_t*>(::GlobalLock(hData));
        if (txt) {
            urlText_ = txt;
            while (!urlText_.empty() && (urlText_.back() == L'\r' || urlText_.back() == L'\n' || urlText_.back() == L' ')) {
                urlText_.pop_back();
            }
            while (!urlText_.empty() && (urlText_.front() == L'\r' || urlText_.front() == L'\n' || urlText_.front() == L' ')) {
                urlText_.erase(urlText_.begin());
            }
            ::GlobalUnlock(hData);
        }
    }
    ::CloseClipboard();
}

void DownloadSubView::PickSaveFolder() {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) {
        return;
    }
    DWORD opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts))) {
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    }
    if (SUCCEEDED(dlg->Show(nullptr))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                saveDir_ = path;
                ::CoTaskMemFree(path);
                if (cb_.onSaveDirChanged) cb_.onSaveDirChanged(saveDir_);
            }
            item->Release();
        }
    }
    dlg->Release();
}

void DownloadSubView::OpenPathShell(const std::wstring& path, bool selectInFolder) const {
    if (path.empty()) return;
    if (selectInFolder) {
        const std::wstring param = L"/select,\"" + path + L"\"";
        ::ShellExecuteW(nullptr, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
    } else {
        ::ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

void DownloadSubView::TriggerStart() {
    if (urlText_.empty()) {
        if (cb_.onToast) cb_.onToast(L"Vui lòng dán đường dẫn tải trực tiếp trước.", true);
        return;
    }
    if (cb_.onStartDownload) {
        cb_.onStartDownload(urlText_, saveDir_, selectedThreads_);
    }
    urlText_.clear();
}

} // namespace volt
