#include "views/DriverBackupSubView.h"

#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>

#include "ui/Theme.h"

namespace volt {
namespace {

constexpr float kBottomPad = 104.0f; // >= 96px clearance above BottomDock
constexpr float kRowH = 54.0f;
constexpr float kRowGap = 6.0f;
constexpr float kTabAnimSec = 0.24f;
constexpr float kRevealSec = 0.28f;

float EaseOutCubic(float t) noexcept {
    const float inv = 1.0f - (std::clamp)(t, 0.0f, 1.0f);
    return 1.0f - inv * inv * inv;
}

bool PtIn(const D2D1_RECT_F& r, float x, float y) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

template <typename T>
void SafeRelease(T*& p) noexcept {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

void DrawCheckBox(const UiResources& ui, const D2D1_RECT_F& r, bool checked) noexcept {
    if (checked) {
        draw::FillRoundRect(ui, r, 4.5f, Theme::ACCENT_PRIMARY);
        ui.brush->SetColor(Theme::TEXT_ON_ACCENT);
        const float cx = (r.left + r.right) * 0.5f;
        const float cy = (r.top + r.bottom) * 0.5f;
        ui.rt->DrawLine(D2D1::Point2F(cx - 4.0f, cy), D2D1::Point2F(cx - 1.0f, cy + 3.0f), ui.brush, 1.8f);
        ui.rt->DrawLine(D2D1::Point2F(cx - 1.0f, cy + 3.0f), D2D1::Point2F(cx + 4.2f, cy - 3.2f), ui.brush, 1.8f);
    } else {
        draw::FillRoundRect(ui, r, 4.5f, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, r, 4.5f, Theme::BORDER_DEFAULT, 1.2f);
    }
}

void DrawPillBtn(const UiResources& ui,
                 const D2D1_RECT_F& r,
                 const wchar_t* label,
                 IDWriteTextFormat* fmt,
                 bool primary,
                 bool hovered,
                 bool disabled,
                 ID2D1LinearGradientBrush* primaryGrad) noexcept {
    if (disabled) {
        draw::FillRoundRect(ui, r, 8.0f, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, r, 8.0f, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextClipped(ui, label, fmt, r, Theme::TEXT_MUTED,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        return;
    }
    if (primary) {
        if (primaryGrad && !hovered) {
            primaryGrad->SetStartPoint(D2D1::Point2F(r.left, r.top));
            primaryGrad->SetEndPoint(D2D1::Point2F(r.left, r.bottom));
            ui.rt->FillRoundedRectangle(D2D1::RoundedRect(r, 8.0f, 8.0f), primaryGrad);
        } else {
            draw::FillRoundRect(ui, r, 8.0f, hovered ? Theme::ACCENT_HOVER : Theme::ACCENT_PRIMARY);
        }
        draw::DrawTextClipped(ui, label, fmt, r, Theme::TEXT_ON_ACCENT,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        draw::FillRoundRect(ui, r, 8.0f, hovered ? Theme::BG_SURFACE_HOVER : Theme::BTN_SEC_BG);
        draw::DrawRoundRect(ui, r, 8.0f, hovered ? Theme::BORDER_ACTIVE : Theme::BTN_SEC_BORDER, 1.0f);
        draw::DrawTextClipped(ui, label, fmt, r, Theme::BTN_SEC_TEXT,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

} // namespace

DriverBackupSubView::DriverBackupSubView() {
    snap_ = DriverBackupEngine::Instance().GetSnapshot();
}

DriverBackupSubView::~DriverBackupSubView() {
    ReleaseCachedResources();
}

void DriverBackupSubView::SetCallbacks(DriverBackupSubViewCallbacks cb) {
    cb_ = std::move(cb);
}

void DriverBackupSubView::SyncFromEngine() {
    snap_ = DriverBackupEngine::Instance().GetSnapshot();
    if (snap_.toastSeq != lastToastSeq_ && !snap_.toastMessage.empty()) {
        lastToastSeq_ = snap_.toastSeq;
        if (cb_.onToast) {
            cb_.onToast(snap_.toastMessage, snap_.toastIsError);
        }
    }
}

void DriverBackupSubView::EnsureInitialScan() {
    if (!initialScanDone_) {
        initialScanDone_ = true;
        DriverBackupEngine::Instance().StartScanInstalled();
        SyncFromEngine();
    }
}

void DriverBackupSubView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (cachedRt_ == ui.rt && fontTitle_) return;
    const_cast<DriverBackupSubView*>(this)->ReleaseCachedResources();
    cachedRt_ = ui.rt;
    if (!ui.rt || !ui.dw || !ui.factory) return;

    D2D1_STROKE_STYLE_PROPERTIES sp{};
    sp.startCap = D2D1_CAP_STYLE_ROUND;
    sp.endCap = D2D1_CAP_STYLE_ROUND;
    sp.lineJoin = D2D1_LINE_JOIN_ROUND;
    ui.factory->CreateStrokeStyle(&sp, nullptr, 0, &roundStroke_);

    D2D1_GRADIENT_STOP cStops[2] = {
        {0.0f, Theme::BG_CARD_TOP},
        {1.0f, Theme::BG_CARD_BOTTOM}
    };
    ID2D1GradientStopCollection* sc = nullptr;
    if (SUCCEEDED(ui.rt->CreateGradientStopCollection(cStops, 2, &sc))) {
        ui.rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({}, {}), sc, &cardGradBrush_);
        sc->Release();
    }
    D2D1_GRADIENT_STOP pStops[2] = {
        {0.0f, Theme::BTN_PRIMARY_TOP},
        {1.0f, Theme::BTN_PRIMARY_BOTTOM}
    };
    if (SUCCEEDED(ui.rt->CreateGradientStopCollection(pStops, 2, &sc))) {
        ui.rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({}, {}), sc, &ctaGradBrush_);
        sc->Release();
    }

    auto makeFmt = [&](IDWriteTextFormat*& out, float size, DWRITE_FONT_WEIGHT weight) {
        ui.dw->CreateTextFormat(L"Segoe UI Variable", nullptr, weight,
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                    size, L"vi-VN", &out);
        if (out) {
            out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    };
    makeFmt(fontTitle_, 18.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    makeFmt(fontBody_, 13.0f, DWRITE_FONT_WEIGHT_REGULAR);
    makeFmt(fontBodySemi_, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    makeFmt(fontSmall_, 11.5f, DWRITE_FONT_WEIGHT_REGULAR);
    makeFmt(fontSmallSemi_, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
}

void DriverBackupSubView::ReleaseCachedResources() noexcept {
    SafeRelease(roundStroke_);
    SafeRelease(cardGradBrush_);
    SafeRelease(ctaGradBrush_);
    SafeRelease(fontTitle_);
    SafeRelease(fontBody_);
    SafeRelease(fontBodySemi_);
    SafeRelease(fontSmall_);
    SafeRelease(fontSmallSemi_);
    cachedRt_ = nullptr;
}

void DriverBackupSubView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

void DriverBackupSubView::OnDeactivate() {
    hover_ = {};
    pressed_ = {};
}

void DriverBackupSubView::TriggerTabSwitch(int nextTab) {
    if (nextTab == activeTab_) return;
    activeTab_ = nextTab;
    tabAnimStart_ = tabAnimPos_;
    tabAnimTarget_ = static_cast<float>(nextTab);
    tabAnimElapsed_ = 0.0f;
    tabAnimating_ = true;
    revealElapsed_ = 0.0f;
    revealing_ = true;
    scroll_.JumpTo(0.0f);
}

DriverBackupSubView::Layout DriverBackupSubView::ComputeLayout(const D2D1_RECT_F& bounds) const {
    Layout lo{};
    const float x0 = bounds.left;
    const float x1 = bounds.right;
    const float y0 = bounds.top;
    const float w = (std::max)(280.0f, x1 - x0);

    // Header
    lo.headerIconBox = D2D1::RectF(x0, y0 + 2.0f, x0 + 36.0f, y0 + 38.0f);
    lo.headerTitle = D2D1::RectF(x0 + 46.0f, y0, x1 - 240.0f, y0 + 22.0f);
    lo.headerSub = D2D1::RectF(x0 + 46.0f, y0 + 22.0f, x1 - 240.0f, y0 + 39.0f);

    // Mode tabs right of header
    const float tabBarW = 320.0f;
    lo.tabBar = D2D1::RectF(x1 - tabBarW, y0 + 3.0f, x1, y0 + 35.0f);
    const float halfTab = (tabBarW - 6.0f) * 0.5f;
    lo.tabBackup = D2D1::RectF(lo.tabBar.left + 2.0f, lo.tabBar.top + 2.0f, lo.tabBar.left + 2.0f + halfTab, lo.tabBar.bottom - 2.0f);
    lo.tabRestore = D2D1::RectF(lo.tabBackup.right + 2.0f, lo.tabBar.top + 2.0f, lo.tabBar.right - 2.0f, lo.tabBar.bottom - 2.0f);

    // Control Card
    const float cardTop = y0 + 48.0f;
    const float cardH = 98.0f;
    lo.controlCard = D2D1::RectF(x0, cardTop, x1, cardTop + cardH);

    const float pad = 14.0f;
    const float row1Y = cardTop + 12.0f;
    lo.openFolderBtn = D2D1::RectF(x1 - pad - 102.0f, row1Y, x1 - pad, row1Y + 30.0f);
    lo.pickFolderBtn = D2D1::RectF(lo.openFolderBtn.left - 8.0f - 116.0f, row1Y, lo.openFolderBtn.left - 8.0f, row1Y + 30.0f);
    lo.pathBox = D2D1::RectF(x0 + pad, row1Y, lo.pickFolderBtn.left - 8.0f, row1Y + 30.0f);

    const float row2Y = row1Y + 40.0f;
    const bool busy = snap_.scanning || snap_.exporting || snap_.applying || snap_.loadingBackup;
    if (activeTab_ == 0) {
        lo.primaryBtn = D2D1::RectF(x0 + pad, row2Y, x0 + pad + 136.0f, row2Y + 30.0f);
        lo.secondaryBtn = D2D1::RectF(lo.primaryBtn.right + 8.0f, row2Y, lo.primaryBtn.right + 8.0f + 150.0f, row2Y + 30.0f);
        lo.scanOrNoteBtn = D2D1::RectF(lo.secondaryBtn.right + 8.0f, row2Y, lo.secondaryBtn.right + 8.0f + 98.0f, row2Y + 30.0f);
    } else {
        lo.primaryBtn = D2D1::RectF(x0 + pad, row2Y, x0 + pad + 186.0f, row2Y + 30.0f);
        lo.secondaryBtn = D2D1::RectF(lo.primaryBtn.right + 8.0f, row2Y, lo.primaryBtn.right + 8.0f + 146.0f, row2Y + 30.0f);
        lo.scanOrNoteBtn = D2D1_RECT_F{};
    }
    if (busy) {
        lo.cancelBtn = D2D1::RectF(x1 - pad - 76.0f, row2Y, x1 - pad, row2Y + 30.0f);
    }

    lo.progressTrack = D2D1::RectF(x0 + pad, lo.controlCard.bottom - 8.0f, x1 - pad, lo.controlCard.bottom - 4.0f);

    // List Toolbar
    const float tbTop = lo.controlCard.bottom + 12.0f;
    lo.listToolbar = D2D1::RectF(x0, tbTop, x1, tbTop + 26.0f);
    lo.clearSelBtn = D2D1::RectF(x1 - 76.0f, tbTop + 1.0f, x1, tbTop + 25.0f);
    lo.selectAllBtn = D2D1::RectF(lo.clearSelBtn.left - 8.0f - 96.0f, tbTop + 1.0f, lo.clearSelBtn.left - 8.0f, tbTop + 25.0f);

    // Viewport
    const float vpTop = lo.listToolbar.bottom + 8.0f;
    const float vpBot = (std::max)(vpTop + 80.0f, bounds.bottom);
    lo.listViewport = D2D1::RectF(x0, vpTop, x1, vpBot);

    const size_t count = (activeTab_ == 0) ? snap_.installedDrivers.size() : snap_.backupDrivers.size();
    lo.rowRects.reserve(count);
    float ry = vpTop;
    for (size_t i = 0; i < count; ++i) {
        lo.rowRects.push_back(D2D1::RectF(x0, ry, x1, ry + kRowH));
        ry += kRowH + kRowGap;
    }
    lo.contentHeight = (count > 0) ? (static_cast<float>(count) * (kRowH + kRowGap) + kBottomPad) : 0.0f;
    (void)w;
    return lo;
}

DriverBackupSubView::HitResult DriverBackupSubView::HitTest(float x, float y, const Layout& lo) const {
    if (PtIn(lo.tabBackup, x, y)) return {HitKind::TabBackup, 0};
    if (PtIn(lo.tabRestore, x, y)) return {HitKind::TabRestore, 1};
    if (PtIn(lo.pickFolderBtn, x, y)) return {HitKind::PickFolderBtn, 0};
    if (PtIn(lo.openFolderBtn, x, y)) return {HitKind::OpenFolderBtn, 0};
    if (PtIn(lo.cancelBtn, x, y)) return {HitKind::CancelBtn, 0};
    if (activeTab_ == 0) {
        if (PtIn(lo.primaryBtn, x, y)) return {HitKind::ExportAllBtn, 0};
        if (PtIn(lo.secondaryBtn, x, y)) return {HitKind::ExportSelBtn, 0};
        if (PtIn(lo.scanOrNoteBtn, x, y)) return {HitKind::ScanBtn, 0};
    } else {
        if (PtIn(lo.primaryBtn, x, y)) return {HitKind::ApplySelBtn, 0};
        if (PtIn(lo.secondaryBtn, x, y)) return {HitKind::RestorePointBtn, 0};
    }
    if (PtIn(lo.selectAllBtn, x, y)) return {HitKind::SelectAllBtn, 0};
    if (PtIn(lo.clearSelBtn, x, y)) return {HitKind::ClearSelBtn, 0};

    if (PtIn(lo.listViewport, x, y)) {
        const float sy = scroll_.SnappedY(1.0f);
        const float adjY = y + sy;
        for (size_t i = 0; i < lo.rowRects.size(); ++i) {
            if (PtIn(lo.rowRects[i], x, adjY)) {
                return {HitKind::RowCheckbox, static_cast<int>(i)};
            }
        }
    }
    return {};
}

void DriverBackupSubView::Render(const UiResources& ui, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    EnsureCachedResources(ui);
    const Layout lo = ComputeLayout(contentBounds);
    const bool busy = snap_.scanning || snap_.exporting || snap_.applying || snap_.loadingBackup;

    // Header icon box (shield + drive glyph)
    draw::FillRoundRect(ui, lo.headerIconBox, 10.0f, Theme::ICON_BOX_BG);
    draw::DrawRoundRect(ui, lo.headerIconBox, 10.0f, Theme::BORDER_DEFAULT, 1.0f);
    {
        const float cx = (lo.headerIconBox.left + lo.headerIconBox.right) * 0.5f;
        const float cy = (lo.headerIconBox.top + lo.headerIconBox.bottom) * 0.5f;
        ui.brush->SetColor(Theme::ICON_STROKE);
        const D2D1_RECT_F boxR = D2D1::RectF(cx - 8.5f, cy - 6.0f, cx + 8.5f, cy + 6.5f);
        ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(boxR, 2.5f, 2.5f), ui.brush, 1.6f);
        ui.rt->DrawLine(D2D1::Point2F(cx - 5.0f, cy + 2.0f), D2D1::Point2F(cx + 5.0f, cy + 2.0f), ui.brush, 1.4f);
        ui.rt->DrawLine(D2D1::Point2F(cx, cy - 9.5f), D2D1::Point2F(cx, cy - 1.5f), ui.brush, 1.6f);
        ui.rt->DrawLine(D2D1::Point2F(cx - 3.0f, cy - 4.0f), D2D1::Point2F(cx, cy - 1.0f), ui.brush, 1.6f);
        ui.rt->DrawLine(D2D1::Point2F(cx + 3.0f, cy - 4.0f), D2D1::Point2F(cx, cy - 1.0f), ui.brush, 1.6f);
    }

    draw::DrawTextClipped(ui, L"Sao lưu Driver", fontTitle_, lo.headerTitle, Theme::TEXT_PRIMARY,
                          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextClipped(ui,
                          activeTab_ == 0
                              ? L"Xuất gói driver bên thứ 3 (oemXX.inf) kèm manifest SHA-256"
                              : L"Nạp thư mục sao lưu cũ và áp dụng lại an toàn (không /force)",
                          fontSmall_, lo.headerSub, Theme::TEXT_SECONDARY,
                          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Segmented mode tabs with animated pill
    draw::FillRoundRect(ui, lo.tabBar, 9.0f, Theme::W54_SEG_TRACK_BG);
    draw::DrawRoundRect(ui, lo.tabBar, 9.0f, Theme::W54_SEG_TRACK_BORDER, 1.0f);
    {
        const float tabW = lo.tabBackup.right - lo.tabBackup.left;
        const float slideX = lo.tabBackup.left + tabAnimPos_ * (tabW + 2.0f);
        const D2D1_RECT_F activePill = D2D1::RectF(slideX, lo.tabBackup.top, slideX + tabW, lo.tabBackup.bottom);
        draw::FillRoundRect(ui, activePill, 7.0f, Theme::W54_SEG_ACTIVE_BG);
        draw::DrawRoundRect(ui, activePill, 7.0f, Theme::W54_SEG_ACTIVE_BORDER, 1.0f);
    }
    draw::DrawTextClipped(ui, L"Sao lưu Driver", fontSmallSemi_, lo.tabBackup,
                          activeTab_ == 0 ? Theme::W54_SEG_ACTIVE_TEXT : Theme::TEXT_SECONDARY,
                          DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextClipped(ui, L"Khôi phục / Áp dụng", fontSmallSemi_, lo.tabRestore,
                          activeTab_ == 1 ? Theme::W54_SEG_ACTIVE_TEXT : Theme::TEXT_SECONDARY,
                          DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Control Card
    if (cardGradBrush_) {
        cardGradBrush_->SetStartPoint(D2D1::Point2F(lo.controlCard.left, lo.controlCard.top));
        cardGradBrush_->SetEndPoint(D2D1::Point2F(lo.controlCard.left, lo.controlCard.bottom));
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(lo.controlCard, 12.0f, 12.0f), cardGradBrush_);
    } else {
        draw::FillRoundRect(ui, lo.controlCard, 12.0f, Theme::BG_CARD_TOP);
    }
    draw::DrawRoundRect(ui, lo.controlCard, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

    draw::FillRoundRect(ui, lo.pathBox, 8.0f, Theme::BG_SURFACE_SUBTLE);
    draw::DrawRoundRect(ui, lo.pathBox, 8.0f, Theme::BORDER_DEFAULT, 1.0f);
    const std::wstring shownPath = (activeTab_ == 0)
        ? snap_.targetBackupDir
        : (snap_.loadedRestoreDir.empty() ? L"Chưa chọn thư mục sao lưu driver..." : snap_.loadedRestoreDir);
    const D2D1_RECT_F pathTextR = D2D1::RectF(lo.pathBox.left + 10.0f, lo.pathBox.top, lo.pathBox.right - 10.0f, lo.pathBox.bottom);
    draw::DrawTextClipped(ui, shownPath.c_str(), fontSmall_, pathTextR,
                          (activeTab_ == 1 && snap_.loadedRestoreDir.empty()) ? Theme::TEXT_MUTED : Theme::TEXT_PRIMARY,
                          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    DrawPillBtn(ui, lo.pickFolderBtn, activeTab_ == 0 ? L"Chọn thư mục" : L"Mở gói sao lưu",
                fontSmallSemi_, false, hover_.kind == HitKind::PickFolderBtn, busy, nullptr);
    DrawPillBtn(ui, lo.openFolderBtn, L"Mở thư mục",
                fontSmallSemi_, false, hover_.kind == HitKind::OpenFolderBtn,
                (activeTab_ == 0 && snap_.targetBackupDir.empty() && snap_.lastExportedDir.empty()) ||
                (activeTab_ == 1 && snap_.loadedRestoreDir.empty()), nullptr);

    if (activeTab_ == 0) {
        DrawPillBtn(ui, lo.primaryBtn, L"Sao lưu tất cả",
                    fontSmallSemi_, true, hover_.kind == HitKind::ExportAllBtn, busy, ctaGradBrush_);
        DrawPillBtn(ui, lo.secondaryBtn, L"Sao lưu mục đã chọn",
                    fontSmallSemi_, false, hover_.kind == HitKind::ExportSelBtn, busy, nullptr);
        DrawPillBtn(ui, lo.scanOrNoteBtn, L"Quét lại",
                    fontSmallSemi_, false, hover_.kind == HitKind::ScanBtn, busy, nullptr);
    } else {
        DrawPillBtn(ui, lo.primaryBtn, L"Áp dụng Driver đã chọn",
                    fontSmallSemi_, true, hover_.kind == HitKind::ApplySelBtn,
                    busy || snap_.backupDrivers.empty(), ctaGradBrush_);
        DrawPillBtn(ui, lo.secondaryBtn, L"Tạo điểm khôi phục",
                    fontSmallSemi_, false, hover_.kind == HitKind::RestorePointBtn, busy, nullptr);
    }
    if (busy) {
        DrawPillBtn(ui, lo.cancelBtn, L"Hủy", fontSmallSemi_, false, hover_.kind == HitKind::CancelBtn, false, nullptr);
    }

    // Progress track
    draw::FillRoundRect(ui, lo.progressTrack, 2.0f, Theme::BG_SURFACE_SUBTLE);
    if (snap_.progress > 0.01f) {
        const float pw = (lo.progressTrack.right - lo.progressTrack.left) * (std::clamp)(snap_.progress, 0.0f, 1.0f);
        draw::FillRoundRect(ui, D2D1::RectF(lo.progressTrack.left, lo.progressTrack.top, lo.progressTrack.left + pw, lo.progressTrack.bottom),
                            2.0f, Theme::ACCENT_PRIMARY);
    }

    // List Toolbar
    const std::wstring statusLine = !snap_.statusText.empty()
        ? snap_.statusText
        : (activeTab_ == 0
            ? (L"Tìm thấy " + std::to_wstring(snap_.installedDrivers.size()) + L" gói driver bên thứ 3.")
            : (snap_.manifestNote.empty() ? L"Chọn thư mục chứa backup_manifest.json hoặc các tệp .inf." : snap_.manifestNote));
    draw::DrawTextClipped(ui, statusLine.c_str(), fontSmallSemi_,
                          D2D1::RectF(lo.listToolbar.left, lo.listToolbar.top, lo.selectAllBtn.left - 12.0f, lo.listToolbar.bottom),
                          Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    DrawPillBtn(ui, lo.selectAllBtn, L"Chọn tất cả", fontSmallSemi_, false, hover_.kind == HitKind::SelectAllBtn, busy, nullptr);
    DrawPillBtn(ui, lo.clearSelBtn, L"Bỏ chọn", fontSmallSemi_, false, hover_.kind == HitKind::ClearSelBtn, busy, nullptr);

    // List viewport (clipped cleanly with PushAxisAlignedClip — ZERO PushLayer)
    ui.rt->PushAxisAlignedClip(lo.listViewport, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    const float sy = scroll_.SnappedY(1.0f);
    const size_t count = (activeTab_ == 0) ? snap_.installedDrivers.size() : snap_.backupDrivers.size();

    if (count == 0) {
        const D2D1_RECT_F emptyR = D2D1::RectF(lo.listViewport.left, lo.listViewport.top + 8.0f,
                                               lo.listViewport.right, lo.listViewport.top + 96.0f);
        draw::FillRoundRect(ui, emptyR, 12.0f, Theme::BG_CARD_TINT);
        draw::DrawRoundRect(ui, emptyR, 12.0f, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextClipped(ui,
                              activeTab_ == 0
                                  ? (snap_.scanning ? L"Đang quét danh sách driver bên thứ 3..." : L"Không có driver bên thứ 3 nào để hiển thị. Bấm \"Quét lại\".")
                                  : L"Chưa nạp gói sao lưu nào. Bấm \"Mở gói sao lưu\" để chọn thư mục backup cũ.",
                              fontBody_, emptyR, Theme::TEXT_SECONDARY,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        for (size_t i = 0; i < count; ++i) {
            D2D1_RECT_F r = lo.rowRects[i];
            r.top -= sy;
            r.bottom -= sy;
            if (r.bottom < lo.listViewport.top - 8.0f || r.top > lo.listViewport.bottom + 8.0f) continue;

            // Staggered reveal on tab switch (<= 240ms max delay)
            float revealOffsetY = 0.0f;
            if (revealing_) {
                const float delay = (std::min)(0.20f, static_cast<float>(i) * 0.028f);
                const float p = EaseOutCubic((revealElapsed_ - delay) / kRevealSec);
                revealOffsetY = (1.0f - p) * 10.0f;
            }
            r.top += revealOffsetY;
            r.bottom += revealOffsetY;

            const bool isHovered = (hover_.kind == HitKind::RowCheckbox && hover_.index == static_cast<int>(i));
            draw::FillRoundRect(ui, r, 10.0f, isHovered ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD_TOP);
            draw::DrawRoundRect(ui, r, 10.0f, isHovered ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT, 1.0f);

            const float cy = (r.top + r.bottom) * 0.5f;
            const D2D1_RECT_F chkR = D2D1::RectF(r.left + 14.0f, cy - 8.5f, r.left + 31.0f, cy + 8.5f);

            if (activeTab_ == 0) {
                const auto& d = snap_.installedDrivers[i];
                DrawCheckBox(ui, chkR, d.selected);
                const std::wstring title = d.originalName + L"  (" + d.publishedName + L")";
                const std::wstring meta = (d.providerName.empty() ? L"Không rõ hãng" : d.providerName) +
                                          (d.className.empty() ? L"" : L" • " + d.className) +
                                          (d.version.empty() ? L"" : L" • v" + d.version) +
                                          (d.date.empty() ? L"" : L" • " + d.date);
                draw::DrawTextClipped(ui, title.c_str(), fontBodySemi_,
                                      D2D1::RectF(chkR.right + 12.0f, r.top + 8.0f, r.right - 14.0f, r.top + 28.0f),
                                      Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                                      D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
                draw::DrawTextClipped(ui, meta.c_str(), fontSmall_,
                                      D2D1::RectF(chkR.right + 12.0f, r.top + 28.0f, r.right - 14.0f, r.bottom - 8.0f),
                                      Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                                      D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
            } else {
                const auto& d = snap_.backupDrivers[i];
                DrawCheckBox(ui, chkR, d.selected);
                const std::wstring meta = (d.providerName.empty() ? L"Gói INF" : d.providerName) +
                                          (d.className.empty() ? L"" : L" • " + d.className) +
                                          (d.version.empty() ? L"" : L" • v" + d.version);
                const float badgeW = d.statusText.empty() ? 0.0f : 132.0f;
                draw::DrawTextClipped(ui, d.displayName.c_str(), fontBodySemi_,
                                      D2D1::RectF(chkR.right + 12.0f, r.top + 8.0f, r.right - 18.0f - badgeW, r.top + 28.0f),
                                      Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                                      D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
                draw::DrawTextClipped(ui, meta.c_str(), fontSmall_,
                                      D2D1::RectF(chkR.right + 12.0f, r.top + 28.0f, r.right - 18.0f - badgeW, r.bottom - 8.0f),
                                      Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                                      D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);

                if (!d.statusText.empty()) {
                    const D2D1_RECT_F badgeR = D2D1::RectF(r.right - 14.0f - 126.0f, cy - 11.0f, r.right - 14.0f, cy + 11.0f);
                    D2D1_COLOR_F bg = Theme::STATUS_OK_BG;
                    D2D1_COLOR_F fg = Theme::STATUS_OK;
                    if (d.status == DriverApplyStatus::RebootRequired) {
                        bg = Theme::STATUS_WARN_BG; fg = Theme::STATUS_WARN;
                    } else if (d.status == DriverApplyStatus::Failed) {
                        bg = Theme::STATUS_ERROR_BG; fg = Theme::STATUS_ERROR;
                    } else if (d.status == DriverApplyStatus::Applying) {
                        bg = Theme::ACCENT_SOFT_BG; fg = Theme::BTN_SEC_TEXT;
                    }
                    draw::FillRoundRect(ui, badgeR, 6.0f, bg);
                    draw::DrawTextClipped(ui, d.statusText.c_str(), fontSmallSemi_, badgeR, fg,
                                          DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                                          D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
                }
            }
        }
    }
    ui.rt->PopAxisAlignedClip();
}

void DriverBackupSubView::PickFolderForActiveTab() {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) {
        return;
    }
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dlg->SetTitle(activeTab_ == 0 ? L"Chọn thư mục lưu bản sao lưu Driver" : L"Chọn thư mục gói sao lưu Driver");
    if (SUCCEEDED(dlg->Show(nullptr))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                if (activeTab_ == 0) {
                    DriverBackupEngine::Instance().SetTargetBackupDir(path);
                    SyncFromEngine();
                } else {
                    DriverBackupEngine::Instance().StartLoadBackupFolder(path);
                    SyncFromEngine();
                }
                ::CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dlg->Release();
}

void DriverBackupSubView::OpenFolderShell(const std::wstring& path) const {
    if (path.empty()) return;
    ::ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

bool DriverBackupSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    const Layout lo = ComputeLayout(contentBounds);
    const HitResult next = HitTest(x, y, lo);
    if (next != hover_) {
        hover_ = next;
        return true;
    }
    return false;
}

bool DriverBackupSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    const Layout lo = ComputeLayout(contentBounds);
    pressed_ = HitTest(x, y, lo);
    return pressed_.kind != HitKind::None;
}

bool DriverBackupSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    const Layout lo = ComputeLayout(contentBounds);
    const HitResult hit = HitTest(x, y, lo);
    const HitResult was = pressed_;
    pressed_ = {};
    if (hit.kind == HitKind::None || hit != was) return false;

    auto& eng = DriverBackupEngine::Instance();
    switch (hit.kind) {
    case HitKind::TabBackup: TriggerTabSwitch(0); return true;
    case HitKind::TabRestore: TriggerTabSwitch(1); return true;
    case HitKind::PickFolderBtn: PickFolderForActiveTab(); return true;
    case HitKind::OpenFolderBtn: {
        const std::wstring p = (activeTab_ == 0)
            ? (!snap_.lastExportedDir.empty() ? snap_.lastExportedDir : snap_.targetBackupDir)
            : snap_.loadedRestoreDir;
        OpenFolderShell(p);
        return true;
    }
    case HitKind::ScanBtn: eng.StartScanInstalled(); SyncFromEngine(); return true;
    case HitKind::CancelBtn: eng.CancelActive(); SyncFromEngine(); return true;
    case HitKind::ExportAllBtn: eng.StartExport(false, snap_.targetBackupDir); SyncFromEngine(); return true;
    case HitKind::ExportSelBtn: eng.StartExport(true, snap_.targetBackupDir); SyncFromEngine(); return true;
    case HitKind::ApplySelBtn: eng.StartApplySelectedBackupDrivers(); SyncFromEngine(); return true;
    case HitKind::RestorePointBtn:
        if (cb_.onQuickRestorePoint) cb_.onQuickRestorePoint();
        return true;
    case HitKind::SelectAllBtn:
        if (activeTab_ == 0) eng.SetAllInstalledSelected(true);
        else eng.SetAllBackupSelected(true);
        SyncFromEngine();
        return true;
    case HitKind::ClearSelBtn:
        if (activeTab_ == 0) eng.SetAllInstalledSelected(false);
        else eng.SetAllBackupSelected(false);
        SyncFromEngine();
        return true;
    case HitKind::RowCheckbox:
        if (hit.index >= 0) {
            if (activeTab_ == 0 && static_cast<size_t>(hit.index) < snap_.installedDrivers.size()) {
                eng.SetInstalledSelected(static_cast<size_t>(hit.index), !snap_.installedDrivers[static_cast<size_t>(hit.index)].selected);
            } else if (activeTab_ == 1 && static_cast<size_t>(hit.index) < snap_.backupDrivers.size()) {
                eng.SetBackupSelected(static_cast<size_t>(hit.index), !snap_.backupDrivers[static_cast<size_t>(hit.index)].selected);
            }
            SyncFromEngine();
        }
        return true;
    default:
        return false;
    }
}

bool DriverBackupSubView::OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    const Layout lo = ComputeLayout(contentBounds);
    const float vpH = (std::max)(1.0f, lo.listViewport.bottom - lo.listViewport.top);
    const float maxScroll = (std::max)(0.0f, lo.contentHeight - vpH);
    scroll_.SetMaxScroll(maxScroll);
    scroll_.OnWheelNotches(delta);
    return true;
}

bool DriverBackupSubView::WantsHandCursor() const noexcept {
    return hover_.kind != HitKind::None;
}

bool DriverBackupSubView::UpdateAnimation(float dtSeconds) {
    bool active = scroll_.Update(dtSeconds);
    if (tabAnimating_) {
        tabAnimElapsed_ += dtSeconds;
        const float t = (std::clamp)(tabAnimElapsed_ / kTabAnimSec, 0.0f, 1.0f);
        tabAnimPos_ = tabAnimStart_ + (tabAnimTarget_ - tabAnimStart_) * EaseOutCubic(t);
        if (t >= 1.0f) {
            tabAnimPos_ = tabAnimTarget_;
            tabAnimating_ = false;
        } else {
            active = true;
        }
    }
    if (revealing_) {
        revealElapsed_ += dtSeconds;
        if (revealElapsed_ >= kRevealSec + 0.22f) {
            revealing_ = false;
        } else {
            active = true;
        }
    }
    return active;
}

bool DriverBackupSubView::NeedsAnimation() const noexcept {
    return scroll_.IsAnimating() || tabAnimating_ || revealing_;
}

} // namespace volt
