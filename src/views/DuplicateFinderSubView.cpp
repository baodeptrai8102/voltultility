#include "views/DuplicateFinderSubView.h"

#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "ui/Theme.h"

namespace volt {
namespace {

constexpr float kBottomPad = 104.0f; // >= 96px clearance above BottomDock
constexpr float kTabAnimSec = 0.24f;
constexpr float kRevealSec = 0.28f;

constexpr std::array<uint64_t, 3> kDupThresholds = {
    1ull * 1024ull * 1024ull,
    10ull * 1024ull * 1024ull,
    50ull * 1024ull * 1024ull
};
constexpr std::array<const wchar_t*, 3> kDupThresholdLabels = {
    L">= 1 MB", L">= 10 MB", L">= 50 MB"
};

constexpr std::array<uint64_t, 3> kLargeThresholds = {
    100ull * 1024ull * 1024ull,
    500ull * 1024ull * 1024ull,
    1024ull * 1024ull * 1024ull
};
constexpr std::array<const wchar_t*, 3> kLargeThresholdLabels = {
    L">= 100 MB", L">= 500 MB", L">= 1 GB"
};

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
                 bool activeChip,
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
    } else if (activeChip) {
        draw::FillRoundRect(ui, r, 8.0f, Theme::ACCENT_SOFT_BG);
        draw::DrawRoundRect(ui, r, 8.0f, Theme::ACCENT_PRIMARY, 1.1f);
        draw::DrawTextClipped(ui, label, fmt, r, Theme::BTN_SEC_TEXT,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        draw::FillRoundRect(ui, r, 8.0f, hovered ? Theme::BG_SURFACE_HOVER : Theme::BTN_SEC_BG);
        draw::DrawRoundRect(ui, r, 8.0f, hovered ? Theme::BORDER_ACTIVE : Theme::BTN_SEC_BORDER, 1.0f);
        draw::DrawTextClipped(ui, label, fmt, r, Theme::BTN_SEC_TEXT,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

} // namespace

DuplicateFinderSubView::DuplicateFinderSubView() {
    drives_ = DuplicateFinderEngine::GetAvailableDrives();
    snap_ = DuplicateFinderEngine::Instance().GetSnapshot();
}

DuplicateFinderSubView::~DuplicateFinderSubView() {
    ReleaseCachedResources();
}

void DuplicateFinderSubView::SetCallbacks(DuplicateFinderSubViewCallbacks cb) {
    cb_ = std::move(cb);
}

void DuplicateFinderSubView::SyncFromEngine() {
    snap_ = DuplicateFinderEngine::Instance().GetSnapshot();
    if (snap_.toastSeq != lastToastSeq_ && !snap_.toastMessage.empty()) {
        lastToastSeq_ = snap_.toastSeq;
        if (cb_.onToast) {
            cb_.onToast(snap_.toastMessage, snap_.toastIsError);
        }
    }
}

void DuplicateFinderSubView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (cachedRt_ == ui.rt && fontTitle_) return;
    const_cast<DuplicateFinderSubView*>(this)->ReleaseCachedResources();
    cachedRt_ = ui.rt;
    if (!ui.rt || !ui.dw) return;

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

void DuplicateFinderSubView::ReleaseCachedResources() noexcept {
    SafeRelease(cardGradBrush_);
    SafeRelease(ctaGradBrush_);
    SafeRelease(fontTitle_);
    SafeRelease(fontBody_);
    SafeRelease(fontBodySemi_);
    SafeRelease(fontSmall_);
    SafeRelease(fontSmallSemi_);
    cachedRt_ = nullptr;
}

void DuplicateFinderSubView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

void DuplicateFinderSubView::OnDeactivate() {
    hover_ = {};
    pressed_ = {};
}

void DuplicateFinderSubView::TriggerTabSwitch(int nextTab) {
    if (nextTab == activeTab_) return;
    activeTab_ = nextTab;
    DuplicateFinderEngine::Instance().SetMode(
        nextTab == 0 ? DuplicateScanMode::Duplicates : DuplicateScanMode::LargeFiles);
    tabAnimStart_ = tabAnimPos_;
    tabAnimTarget_ = static_cast<float>(nextTab);
    tabAnimElapsed_ = 0.0f;
    tabAnimating_ = true;
    revealElapsed_ = 0.0f;
    revealing_ = true;
    scroll_.JumpTo(0.0f);
}

size_t DuplicateFinderSubView::CountSelectedItems() const noexcept {
    size_t n = 0;
    if (activeTab_ == 0) {
        for (const auto& c : snap_.clusters) {
            for (const auto& f : c.files) if (f.selected) ++n;
        }
    } else {
        for (const auto& f : snap_.largeFiles) if (f.selected) ++n;
    }
    return n;
}

DuplicateFinderSubView::Layout DuplicateFinderSubView::ComputeLayout(const D2D1_RECT_F& bounds) const {
    Layout lo{};
    const float x0 = bounds.left;
    const float x1 = bounds.right;
    const float y0 = bounds.top;

    lo.headerIconBox = D2D1::RectF(x0, y0 + 2.0f, x0 + 36.0f, y0 + 38.0f);
    lo.headerTitle = D2D1::RectF(x0 + 46.0f, y0, x1 - 310.0f, y0 + 22.0f);
    lo.headerSub = D2D1::RectF(x0 + 46.0f, y0 + 22.0f, x1 - 310.0f, y0 + 39.0f);

    const float tabBarW = 300.0f;
    lo.tabBar = D2D1::RectF(x1 - tabBarW, y0 + 3.0f, x1, y0 + 35.0f);
    const float halfTab = (tabBarW - 6.0f) * 0.5f;
    lo.tabDuplicates = D2D1::RectF(lo.tabBar.left + 2.0f, lo.tabBar.top + 2.0f, lo.tabBar.left + 2.0f + halfTab, lo.tabBar.bottom - 2.0f);
    lo.tabLargeFiles = D2D1::RectF(lo.tabDuplicates.right + 2.0f, lo.tabBar.top + 2.0f, lo.tabBar.right - 2.0f, lo.tabBar.bottom - 2.0f);

    // Control Card
    const float cardTop = y0 + 48.0f;
    const float cardH = 98.0f;
    lo.controlCard = D2D1::RectF(x0, cardTop, x1, cardTop + cardH);
    const float pad = 14.0f;
    const float row1Y = cardTop + 12.0f;

    float dx = x0 + pad;
    const size_t maxDrives = (std::min)(drives_.size(), size_t(5));
    for (size_t i = 0; i < maxDrives; ++i) {
        lo.driveChips.push_back(D2D1::RectF(dx, row1Y, dx + 52.0f, row1Y + 30.0f));
        dx += 58.0f;
    }
    lo.pickFolderBtn = D2D1::RectF(dx + 4.0f, row1Y, dx + 4.0f + 122.0f, row1Y + 30.0f);

    const float row2Y = row1Y + 40.0f;
    float tx = x0 + pad;
    for (int i = 0; i < 3; ++i) {
        const float cw = (activeTab_ == 0) ? 74.0f : 84.0f;
        lo.thresholdChips.push_back(D2D1::RectF(tx, row2Y, tx + cw, row2Y + 30.0f));
        tx += cw + 6.0f;
    }

    const bool busy = snap_.scanning || snap_.deleting;
    if (busy) {
        lo.cancelBtn = D2D1::RectF(x1 - pad - 76.0f, row2Y, x1 - pad, row2Y + 30.0f);
        lo.scanBtn = D2D1::RectF(lo.cancelBtn.left - 8.0f - 108.0f, row2Y, lo.cancelBtn.left - 8.0f, row2Y + 30.0f);
    } else {
        lo.scanBtn = D2D1::RectF(x1 - pad - 108.0f, row2Y, x1 - pad, row2Y + 30.0f);
    }
    lo.progressTrack = D2D1::RectF(x0 + pad, lo.controlCard.bottom - 8.0f, x1 - pad, lo.controlCard.bottom - 4.0f);

    // List Toolbar
    const float tbTop = lo.controlCard.bottom + 12.0f;
    lo.listToolbar = D2D1::RectF(x0, tbTop, x1, tbTop + 26.0f);
    lo.deleteBtn = D2D1::RectF(x1 - 166.0f, tbTop + 1.0f, x1, tbTop + 25.0f);
    lo.clearSelBtn = D2D1::RectF(lo.deleteBtn.left - 8.0f - 72.0f, tbTop + 1.0f, lo.deleteBtn.left - 8.0f, tbTop + 25.0f);
    if (activeTab_ == 0) {
        lo.safeSelectBtn = D2D1::RectF(lo.clearSelBtn.left - 8.0f - 146.0f, tbTop + 1.0f, lo.clearSelBtn.left - 8.0f, tbTop + 25.0f);
    }

    const float vpTop = lo.listToolbar.bottom + 8.0f;
    const float vpBot = (std::max)(vpTop + 80.0f, bounds.bottom);
    lo.listViewport = D2D1::RectF(x0, vpTop, x1, vpBot);

    float ry = vpTop;
    if (activeTab_ == 0) {
        for (size_t ci = 0; ci < snap_.clusters.size(); ++ci) {
            RowEntry hdr{};
            hdr.isHeader = true;
            hdr.clusterIdx = static_cast<int>(ci);
            hdr.rect = D2D1::RectF(x0, ry, x1, ry + 30.0f);
            lo.rows.push_back(hdr);
            ry += 34.0f;

            const auto& cl = snap_.clusters[ci];
            for (size_t fi = 0; fi < cl.files.size(); ++fi) {
                RowEntry row{};
                row.isHeader = false;
                row.clusterIdx = static_cast<int>(ci);
                row.fileIdx = static_cast<int>(fi);
                row.rect = D2D1::RectF(x0, ry, x1, ry + 48.0f);
                row.openBtn = D2D1::RectF(x1 - 12.0f - 90.0f, ry + 11.0f, x1 - 12.0f, ry + 37.0f);
                lo.rows.push_back(row);
                ry += 52.0f;
            }
            ry += 8.0f;
        }
    } else {
        for (size_t i = 0; i < snap_.largeFiles.size(); ++i) {
            RowEntry row{};
            row.isHeader = false;
            row.clusterIdx = -1;
            row.fileIdx = static_cast<int>(i);
            row.rect = D2D1::RectF(x0, ry, x1, ry + 52.0f);
            row.openBtn = D2D1::RectF(x1 - 12.0f - 90.0f, ry + 13.0f, x1 - 12.0f, ry + 39.0f);
            lo.rows.push_back(row);
            ry += 58.0f;
        }
    }
    lo.contentHeight = lo.rows.empty() ? 0.0f : (ry - vpTop + kBottomPad);
    return lo;
}

DuplicateFinderSubView::HitResult DuplicateFinderSubView::HitTest(float x, float y, const Layout& lo) const {
    if (PtIn(lo.tabDuplicates, x, y)) return {HitKind::TabDuplicates, 0, -1};
    if (PtIn(lo.tabLargeFiles, x, y)) return {HitKind::TabLargeFiles, 1, -1};
    for (size_t i = 0; i < lo.driveChips.size(); ++i) {
        if (PtIn(lo.driveChips[i], x, y)) return {HitKind::DriveChip, static_cast<int>(i), -1};
    }
    if (PtIn(lo.pickFolderBtn, x, y)) return {HitKind::PickFolderBtn, 0, -1};
    for (size_t i = 0; i < lo.thresholdChips.size(); ++i) {
        if (PtIn(lo.thresholdChips[i], x, y)) return {HitKind::ThresholdChip, static_cast<int>(i), -1};
    }
    if (PtIn(lo.scanBtn, x, y)) return {HitKind::ScanBtn, 0, -1};
    if (PtIn(lo.cancelBtn, x, y)) return {HitKind::CancelBtn, 0, -1};
    if (activeTab_ == 0 && PtIn(lo.safeSelectBtn, x, y)) return {HitKind::SafeSelectBtn, 0, -1};
    if (PtIn(lo.clearSelBtn, x, y)) return {HitKind::ClearSelBtn, 0, -1};
    if (PtIn(lo.deleteBtn, x, y)) return {HitKind::DeleteBtn, 0, -1};

    if (PtIn(lo.listViewport, x, y)) {
        const float sy = scroll_.SnappedY(1.0f);
        const float adjY = y + sy;
        for (const auto& row : lo.rows) {
            if (row.isHeader) continue;
            if (PtIn(row.openBtn, x, adjY)) {
                return {activeTab_ == 0 ? HitKind::DupRowOpen : HitKind::LargeRowOpen, row.clusterIdx, row.fileIdx};
            }
            if (PtIn(row.rect, x, adjY)) {
                return {activeTab_ == 0 ? HitKind::DupRowCheck : HitKind::LargeRowCheck, row.clusterIdx, row.fileIdx};
            }
        }
    }
    return {};
}

void DuplicateFinderSubView::Render(const UiResources& ui, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    EnsureCachedResources(ui);
    const Layout lo = ComputeLayout(contentBounds);
    const bool busy = snap_.scanning || snap_.deleting;

    // Header icon: 2 overlapping pages
    draw::FillRoundRect(ui, lo.headerIconBox, 10.0f, Theme::ICON_BOX_BG);
    draw::DrawRoundRect(ui, lo.headerIconBox, 10.0f, Theme::BORDER_DEFAULT, 1.0f);
    {
        const float cx = (lo.headerIconBox.left + lo.headerIconBox.right) * 0.5f;
        const float cy = (lo.headerIconBox.top + lo.headerIconBox.bottom) * 0.5f;
        ui.brush->SetColor(Theme::ICON_STROKE);
        ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 7.5f, cy - 8.5f, cx + 2.5f, cy + 4.5f), 2.0f, 2.0f), ui.brush, 1.5f);
        draw::FillRoundRect(ui, D2D1::RectF(cx - 2.5f, cy - 4.5f, cx + 7.5f, cy + 8.5f), 2.0f, Theme::ICON_BOX_BG);
        ui.brush->SetColor(Theme::ICON_STROKE);
        ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 2.5f, cy - 4.5f, cx + 7.5f, cy + 8.5f), 2.0f, 2.0f), ui.brush, 1.5f);
    }

    draw::DrawTextClipped(ui, L"Quét tệp trùng", fontTitle_, lo.headerTitle, Theme::TEXT_PRIMARY,
                          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextClipped(ui, L"So khớp SHA-256 3 bước • bỏ qua thư mục Windows • xóa vào Thùng rác",
                          fontSmall_, lo.headerSub, Theme::TEXT_SECONDARY,
                          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Segmented mode tabs
    draw::FillRoundRect(ui, lo.tabBar, 9.0f, Theme::W54_SEG_TRACK_BG);
    draw::DrawRoundRect(ui, lo.tabBar, 9.0f, Theme::W54_SEG_TRACK_BORDER, 1.0f);
    {
        const float tabW = lo.tabDuplicates.right - lo.tabDuplicates.left;
        const float slideX = lo.tabDuplicates.left + tabAnimPos_ * (tabW + 2.0f);
        const D2D1_RECT_F activePill = D2D1::RectF(slideX, lo.tabDuplicates.top, slideX + tabW, lo.tabDuplicates.bottom);
        draw::FillRoundRect(ui, activePill, 7.0f, Theme::W54_SEG_ACTIVE_BG);
        draw::DrawRoundRect(ui, activePill, 7.0f, Theme::W54_SEG_ACTIVE_BORDER, 1.0f);
    }
    draw::DrawTextClipped(ui, L"Tệp trùng lặp", fontSmallSemi_, lo.tabDuplicates,
                          activeTab_ == 0 ? Theme::W54_SEG_ACTIVE_TEXT : Theme::TEXT_SECONDARY,
                          DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextClipped(ui, L"Tệp dung lượng lớn", fontSmallSemi_, lo.tabLargeFiles,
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

    for (size_t i = 0; i < lo.driveChips.size(); ++i) {
        std::wstring lbl = drives_[i].substr(0, 2);
        const bool isActive = (snap_.scanRoot == drives_[i]);
        DrawPillBtn(ui, lo.driveChips[i], lbl.c_str(), fontSmallSemi_, false, isActive,
                    hover_.kind == HitKind::DriveChip && hover_.index == static_cast<int>(i), busy, nullptr);
    }
    DrawPillBtn(ui, lo.pickFolderBtn, L"Chọn thư mục", fontSmallSemi_, false, false,
                hover_.kind == HitKind::PickFolderBtn, busy, nullptr);

    // Current scan root readout on right side of row 1
    draw::DrawTextClipped(ui, (L"Mục tiêu: " + snap_.scanRoot).c_str(), fontSmall_,
                          D2D1::RectF(lo.pickFolderBtn.right + 12.0f, lo.pickFolderBtn.top, lo.controlCard.right - 14.0f, lo.pickFolderBtn.bottom),
                          Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    for (int i = 0; i < 3; ++i) {
        const bool isActive = (activeTab_ == 0) ? (dupSizeChoice_ == i) : (largeSizeChoice_ == i);
        const wchar_t* lbl = (activeTab_ == 0) ? kDupThresholdLabels[static_cast<size_t>(i)] : kLargeThresholdLabels[static_cast<size_t>(i)];
        DrawPillBtn(ui, lo.thresholdChips[static_cast<size_t>(i)], lbl, fontSmallSemi_, false, isActive,
                    hover_.kind == HitKind::ThresholdChip && hover_.index == i, busy, nullptr);
    }

    DrawPillBtn(ui, lo.scanBtn, busy ? L"Đang quét..." : L"Quét ngay", fontSmallSemi_, true, false,
                hover_.kind == HitKind::ScanBtn, busy, ctaGradBrush_);
    if (busy) {
        DrawPillBtn(ui, lo.cancelBtn, L"Hủy", fontSmallSemi_, false, false, hover_.kind == HitKind::CancelBtn, false, nullptr);
    }

    draw::FillRoundRect(ui, lo.progressTrack, 2.0f, Theme::BG_SURFACE_SUBTLE);
    if (snap_.progress > 0.01f) {
        const float pw = (lo.progressTrack.right - lo.progressTrack.left) * (std::clamp)(snap_.progress, 0.0f, 1.0f);
        draw::FillRoundRect(ui, D2D1::RectF(lo.progressTrack.left, lo.progressTrack.top, lo.progressTrack.left + pw, lo.progressTrack.bottom),
                            2.0f, Theme::ACCENT_PRIMARY);
    }

    // List Toolbar
    const size_t selCount = CountSelectedItems();
    const std::wstring delLabel = L"Xóa vào Thùng rác (" + std::to_wstring(selCount) + L")";
    const float statusRight = (activeTab_ == 0 ? lo.safeSelectBtn.left : lo.clearSelBtn.left) - 10.0f;
    const std::wstring statusLine = !snap_.statusText.empty()
        ? snap_.statusText
        : L"Chọn ổ đĩa hoặc thư mục rồi bấm \"Quét ngay\".";
    draw::DrawTextClipped(ui, statusLine.c_str(), fontSmallSemi_,
                          D2D1::RectF(lo.listToolbar.left, lo.listToolbar.top, statusRight, lo.listToolbar.bottom),
                          Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    if (activeTab_ == 0) {
        DrawPillBtn(ui, lo.safeSelectBtn, L"Chọn bản trùng an toàn", fontSmallSemi_, false, false,
                    hover_.kind == HitKind::SafeSelectBtn, busy || snap_.clusters.empty(), nullptr);
    }
    DrawPillBtn(ui, lo.clearSelBtn, L"Bỏ chọn", fontSmallSemi_, false, false,
                hover_.kind == HitKind::ClearSelBtn, busy || selCount == 0, nullptr);
    DrawPillBtn(ui, lo.deleteBtn, delLabel.c_str(), fontSmallSemi_, true, false,
                hover_.kind == HitKind::DeleteBtn, busy || selCount == 0, ctaGradBrush_);

    // Results Viewport (PushAxisAlignedClip — ZERO PushLayer)
    ui.rt->PushAxisAlignedClip(lo.listViewport, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    const float sy = scroll_.SnappedY(1.0f);

    if (lo.rows.empty()) {
        const D2D1_RECT_F emptyR = D2D1::RectF(lo.listViewport.left, lo.listViewport.top + 8.0f,
                                               lo.listViewport.right, lo.listViewport.top + 96.0f);
        draw::FillRoundRect(ui, emptyR, 12.0f, Theme::BG_CARD_TINT);
        draw::DrawRoundRect(ui, emptyR, 12.0f, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextClipped(ui,
                              snap_.scanning
                                  ? snap_.phaseText.c_str()
                                  : (activeTab_ == 0
                                      ? L"Chưa có kết quả trùng lặp. Hệ thống sẽ tự động bỏ qua C:\\Windows, Program Files và tệp .sys."
                                      : L"Chưa có kết quả tệp dung lượng lớn. Chọn ngưỡng và bấm \"Quét ngay\"."),
                              fontBody_, emptyR, Theme::TEXT_SECONDARY,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        for (size_t ri = 0; ri < lo.rows.size(); ++ri) {
            const auto& row = lo.rows[ri];
            D2D1_RECT_F r = row.rect;
            r.top -= sy;
            r.bottom -= sy;
            if (r.bottom < lo.listViewport.top - 8.0f || r.top > lo.listViewport.bottom + 8.0f) continue;

            float revealOffsetY = 0.0f;
            if (revealing_) {
                const float delay = (std::min)(0.20f, static_cast<float>(ri) * 0.024f);
                const float p = EaseOutCubic((revealElapsed_ - delay) / kRevealSec);
                revealOffsetY = (1.0f - p) * 10.0f;
            }
            r.top += revealOffsetY;
            r.bottom += revealOffsetY;

            if (row.isHeader) {
                const auto& cl = snap_.clusters[static_cast<size_t>(row.clusterIdx)];
                const uint64_t saveBytes = cl.fileSize * static_cast<uint64_t>(cl.files.size() - 1);
                draw::FillRoundRect(ui, r, 7.0f, Theme::ACCENT_SOFT_BG);
                const std::wstring hdr = cl.files.front().fileName + L"  •  " +
                                         std::to_wstring(cl.files.size()) + L" bản  •  " +
                                         DuplicateFinderEngine::FormatBytes(cl.fileSize) + L" / tệp  •  tiết kiệm " +
                                         DuplicateFinderEngine::FormatBytes(saveBytes);
                draw::DrawTextClipped(ui, hdr.c_str(), fontSmallSemi_,
                                      D2D1::RectF(r.left + 12.0f, r.top, r.right - 12.0f, r.bottom),
                                      Theme::BTN_SEC_TEXT, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                                      D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
            } else {
                D2D1_RECT_F openR = row.openBtn;
                openR.top = openR.top - sy + revealOffsetY;
                openR.bottom = openR.bottom - sy + revealOffsetY;

                const bool isDup = (activeTab_ == 0);
                const bool isHovered = (isDup ? (hover_.kind == HitKind::DupRowCheck) : (hover_.kind == HitKind::LargeRowCheck)) &&
                                       hover_.index == row.clusterIdx && hover_.subIndex == row.fileIdx;
                const bool isOpenHover = (isDup ? (hover_.kind == HitKind::DupRowOpen) : (hover_.kind == HitKind::LargeRowOpen)) &&
                                         hover_.index == row.clusterIdx && hover_.subIndex == row.fileIdx;

                draw::FillRoundRect(ui, r, 9.0f, isHovered ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD_TOP);
                draw::DrawRoundRect(ui, r, 9.0f, isHovered ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT, 1.0f);

                const float cy = (r.top + r.bottom) * 0.5f;
                const D2D1_RECT_F chkR = D2D1::RectF(r.left + 12.0f, cy - 8.5f, r.left + 29.0f, cy + 8.5f);

                if (isDup) {
                    const auto& f = snap_.clusters[static_cast<size_t>(row.clusterIdx)].files[static_cast<size_t>(row.fileIdx)];
                    DrawCheckBox(ui, chkR, f.selected);
                    draw::DrawTextClipped(ui, f.path.c_str(), fontSmallSemi_,
                                          D2D1::RectF(chkR.right + 10.0f, r.top + 6.0f, openR.left - 10.0f, r.top + 24.0f),
                                          Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                                          D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
                    draw::DrawTextClipped(ui, (L"Sửa đổi: " + f.modifiedText).c_str(), fontSmall_,
                                          D2D1::RectF(chkR.right + 10.0f, r.top + 24.0f, openR.left - 10.0f, r.bottom - 6.0f),
                                          Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                                          D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
                } else {
                    const auto& f = snap_.largeFiles[static_cast<size_t>(row.fileIdx)];
                    DrawCheckBox(ui, chkR, f.selected);
                    const std::wstring title = f.fileName + L"  (" + DuplicateFinderEngine::FormatBytes(f.sizeBytes) + L")";
                    draw::DrawTextClipped(ui, title.c_str(), fontBodySemi_,
                                          D2D1::RectF(chkR.right + 10.0f, r.top + 6.0f, openR.left - 10.0f, r.top + 26.0f),
                                          Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                                          D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
                    draw::DrawTextClipped(ui, (f.dirPath + L"  •  " + f.modifiedText).c_str(), fontSmall_,
                                          D2D1::RectF(chkR.right + 10.0f, r.top + 26.0f, openR.left - 10.0f, r.bottom - 6.0f),
                                          Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                                          D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
                }
                DrawPillBtn(ui, openR, L"Mở thư mục", fontSmallSemi_, false, false, isOpenHover, false, nullptr);
            }
        }
    }
    ui.rt->PopAxisAlignedClip();
}

void DuplicateFinderSubView::PickScanFolder() {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) {
        return;
    }
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dlg->SetTitle(L"Chọn thư mục cần quét");
    if (SUCCEEDED(dlg->Show(nullptr))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                DuplicateFinderEngine::Instance().SetScanRoot(path);
                SyncFromEngine();
                ::CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dlg->Release();
}

void DuplicateFinderSubView::RevealInExplorer(const std::wstring& fullPath) const {
    if (fullPath.empty()) return;
    const std::wstring param = L"/select,\"" + fullPath + L"\"";
    ::ShellExecuteW(nullptr, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
}

bool DuplicateFinderSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    const Layout lo = ComputeLayout(contentBounds);
    const HitResult next = HitTest(x, y, lo);
    if (next != hover_) {
        hover_ = next;
        return true;
    }
    return false;
}

bool DuplicateFinderSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    const Layout lo = ComputeLayout(contentBounds);
    pressed_ = HitTest(x, y, lo);
    return pressed_.kind != HitKind::None;
}

bool DuplicateFinderSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    const Layout lo = ComputeLayout(contentBounds);
    const HitResult hit = HitTest(x, y, lo);
    const HitResult was = pressed_;
    pressed_ = {};
    if (hit.kind == HitKind::None || hit != was) return false;

    auto& eng = DuplicateFinderEngine::Instance();
    switch (hit.kind) {
    case HitKind::TabDuplicates: TriggerTabSwitch(0); return true;
    case HitKind::TabLargeFiles: TriggerTabSwitch(1); return true;
    case HitKind::DriveChip:
        if (hit.index >= 0 && static_cast<size_t>(hit.index) < drives_.size()) {
            eng.SetScanRoot(drives_[static_cast<size_t>(hit.index)]);
            SyncFromEngine();
        }
        return true;
    case HitKind::PickFolderBtn: PickScanFolder(); return true;
    case HitKind::ThresholdChip:
        if (hit.index >= 0 && hit.index < 3) {
            if (activeTab_ == 0) dupSizeChoice_ = hit.index;
            else largeSizeChoice_ = hit.index;
        }
        return true;
    case HitKind::ScanBtn: {
        const uint64_t threshold = (activeTab_ == 0)
            ? kDupThresholds[static_cast<size_t>(dupSizeChoice_)]
            : kLargeThresholds[static_cast<size_t>(largeSizeChoice_)];
        eng.StartScan(activeTab_ == 0 ? DuplicateScanMode::Duplicates : DuplicateScanMode::LargeFiles,
                      snap_.scanRoot, threshold);
        SyncFromEngine();
        return true;
    }
    case HitKind::CancelBtn: eng.CancelActive(); SyncFromEngine(); return true;
    case HitKind::SafeSelectBtn: eng.SelectSafeDuplicates(); SyncFromEngine(); return true;
    case HitKind::ClearSelBtn: eng.ClearAllSelections(); SyncFromEngine(); return true;
    case HitKind::DeleteBtn: eng.DeleteSelectedToRecycleBin(); SyncFromEngine(); return true;
    case HitKind::DupRowCheck:
        if (hit.index >= 0 && hit.subIndex >= 0) {
            eng.ToggleDuplicateFile(static_cast<size_t>(hit.index), static_cast<size_t>(hit.subIndex));
            SyncFromEngine();
        }
        return true;
    case HitKind::DupRowOpen:
        if (hit.index >= 0 && hit.subIndex >= 0 &&
            static_cast<size_t>(hit.index) < snap_.clusters.size() &&
            static_cast<size_t>(hit.subIndex) < snap_.clusters[static_cast<size_t>(hit.index)].files.size()) {
            RevealInExplorer(snap_.clusters[static_cast<size_t>(hit.index)].files[static_cast<size_t>(hit.subIndex)].path);
        }
        return true;
    case HitKind::LargeRowCheck:
        if (hit.subIndex >= 0) {
            eng.ToggleLargeFile(static_cast<size_t>(hit.subIndex));
            SyncFromEngine();
        }
        return true;
    case HitKind::LargeRowOpen:
        if (hit.subIndex >= 0 && static_cast<size_t>(hit.subIndex) < snap_.largeFiles.size()) {
            RevealInExplorer(snap_.largeFiles[static_cast<size_t>(hit.subIndex)].path);
        }
        return true;
    default:
        return false;
    }
}

bool DuplicateFinderSubView::OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    const Layout lo = ComputeLayout(contentBounds);
    const float vpH = (std::max)(1.0f, lo.listViewport.bottom - lo.listViewport.top);
    const float maxScroll = (std::max)(0.0f, lo.contentHeight - vpH);
    scroll_.SetMaxScroll(maxScroll);
    scroll_.OnWheelNotches(delta);
    return true;
}

bool DuplicateFinderSubView::WantsHandCursor() const noexcept {
    return hover_.kind != HitKind::None;
}

bool DuplicateFinderSubView::UpdateAnimation(float dtSeconds) {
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

bool DuplicateFinderSubView::NeedsAnimation() const noexcept {
    return scroll_.IsAnimating() || tabAnimating_ || revealing_;
}

} // namespace volt
