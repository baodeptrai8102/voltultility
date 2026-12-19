#include "views/AppManagerSubView.h"

#include "ui/IconRenderer.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <utility>

namespace volt {
namespace {

constexpr float kHeaderHeight = 92.0f;
constexpr float kRowHeight = 58.0f;
constexpr float kRowGap = 8.0f;
constexpr float kRowStride = kRowHeight + kRowGap;
constexpr float kListBottomPad = 18.0f;
constexpr float kScrollbarHitWidth = 14.0f;
constexpr size_t kMaxSearchChars = 64;

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr != nullptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

std::wstring ToLowerWide(const std::wstring& s) {
    std::wstring out = s;
    for (wchar_t& ch : out) {
        ch = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
    }
    return out;
}

bool ContainsLower(const std::wstring& haystack, const std::wstring& needleLower) {
    if (needleLower.empty()) {
        return true;
    }
    const std::wstring lower = ToLowerWide(haystack);
    return lower.find(needleLower) != std::wstring::npos;
}

bool HasOpenableFolderPath(const InstalledAppEntry& app) noexcept {
    return !app.installLocation.empty() || !app.displayIcon.empty() || !app.uninstallString.empty();
}

std::wstring BuildAppSubtitle(const InstalledAppEntry& app) {
    if (!app.publisher.empty() && !app.version.empty()) {
        return app.publisher + L"  •  v" + app.version;
    }
    if (!app.publisher.empty()) {
        return app.publisher;
    }
    if (!app.version.empty()) {
        return L"Phiên bản " + app.version;
    }
    return L"Ứng dụng đã cài đặt";
}

std::wstring ReadClipboardTextShort(size_t maxChars) {
    if (!::OpenClipboard(nullptr)) {
        return {};
    }
    std::wstring out;
    HANDLE hData = ::GetClipboardData(CF_UNICODETEXT);
    if (hData != nullptr) {
        const auto* ptr = static_cast<const wchar_t*>(::GlobalLock(hData));
        if (ptr != nullptr) {
            for (size_t i = 0; ptr[i] != L'\0' && out.size() < maxChars; ++i) {
                const wchar_t ch = ptr[i];
                if (ch == L'\r' || ch == L'\n' || ch == L'\t') {
                    break;
                }
                if (ch >= 0x20) {
                    out.push_back(ch);
                }
            }
            ::GlobalUnlock(hData);
        }
    }
    ::CloseClipboard();
    return out;
}

void DrawSoftCardShadow(const UiResources& ui, const D2D1_RECT_F& rect, float radius) noexcept {
    const D2D1_RECT_F s2 = D2D1::RectF(rect.left, rect.top + 2.0f, rect.right, rect.bottom + 2.0f);
    DrawRoundRect(ui, s2, radius, Theme::TURBO_ELEV_SHADOW_2, 2.0f);
    const D2D1_RECT_F s1 = D2D1::RectF(rect.left, rect.top + 1.0f, rect.right, rect.bottom + 1.0f);
    DrawRoundRect(ui, s1, radius, Theme::TURBO_ELEV_SHADOW_1, 1.5f);
}

void DrawTopSpecular(const UiResources& ui, const D2D1_RECT_F& rect, float radius) noexcept {
    if (rect.right - rect.left > radius * 2.0f + 4.0f) {
        draw::DrawLine(
            ui,
            rect.left + radius,
            rect.top + 1.0f,
            rect.right - radius,
            rect.top + 1.0f,
            Theme::TURBO_CARD_TOP_HIGHLIGHT,
            1.0f);
    }
}

void ApplyFormatEllipsisTrimming(IDWriteFactory* dw,
                                 IDWriteTextFormat* fmt,
                                 IDWriteInlineObject*& outSign) noexcept {
    if (!dw || !fmt) {
        return;
    }
    if (!outSign) {
        dw->CreateEllipsisTrimmingSign(fmt, &outSign);
    }
    DWRITE_TRIMMING trimming{};
    trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
    fmt->SetTrimming(&trimming, outSign);
}

} // namespace

AppManagerSubView::~AppManagerSubView() {
    ReleaseCachedResources();
}

void AppManagerSubView::SetCallbacks(AppManagerSubViewCallbacks cb) {
    callbacks_ = std::move(cb);
}

void AppManagerSubView::SetIconCache(IconBitmapCache* iconCache) noexcept {
    iconCache_ = iconCache;
    iconsNeedCommit_ = true;
}

void AppManagerSubView::ClearIconBitmaps() noexcept {
    if (iconCache_) {
        iconCache_->ClearBitmaps();
    }
    iconsNeedCommit_ = true;
}

void AppManagerSubView::SetApps(std::vector<InstalledAppEntry> apps) {
    apps_ = std::move(apps);
    apps_.shrink_to_fit();
    iconsNeedCommit_ = true;
    RebuildFilteredRows();
    scroll_.ResetToTop();
}

void AppManagerSubView::SetBusy(bool scanning, bool uninstalling) {
    scanning_ = scanning;
    uninstalling_ = uninstalling;
}

void AppManagerSubView::ReleaseRowLayouts() noexcept {
    for (auto& row : filteredRows_) {
        SafeRelease(row.nameLayout);
        SafeRelease(row.subLayout);
        SafeRelease(row.sizeLayout);
    }
    cachedRowTextWidth_ = -1.0f;
    rowLayoutsDirty_ = true;
}

void AppManagerSubView::ReleaseHeaderLayouts() noexcept {
    SafeRelease(headerTitleLayout_);
    SafeRelease(countPillLayout_);
    SafeRelease(totalSizeLayout_);
    cachedHeaderTitleW_ = 0.0f;
    cachedCountPillW_ = 0.0f;
    cachedSummaryW_ = -1.0f;
    headerLayoutsDirty_ = true;
}

void AppManagerSubView::RebuildFilteredRows() {
    ReleaseRowLayouts();
    filteredRows_.clear();
    totalEstimatedBytes_ = 0;

    const std::wstring queryLower = ToLowerWide(searchQuery_);
    filteredRows_.reserve(apps_.size());

    for (size_t i = 0; i < apps_.size(); ++i) {
        const auto& app = apps_[i];
        totalEstimatedBytes_ += app.sizeBytes;

        if (!queryLower.empty()) {
            if (!ContainsLower(app.displayName, queryLower) &&
                !ContainsLower(app.publisher, queryLower)) {
                continue;
            }
        }

        DisplayRow row{};
        row.appIndex = i;
        row.subtitle = BuildAppSubtitle(app);
        row.sizeText = AppManagerEngine::FormatSizeHuman(app.sizeBytes);
        row.hasFolder = HasOpenableFolderPath(app);
        filteredRows_.push_back(std::move(row));
    }

    std::sort(filteredRows_.begin(), filteredRows_.end(), [this](const DisplayRow& a, const DisplayRow& b) {
        const auto& appA = apps_[a.appIndex];
        const auto& appB = apps_[b.appIndex];
        if (sortBySize_) {
            if (appA.sizeBytes != appB.sizeBytes) {
                return appA.sizeBytes > appB.sizeBytes;
            }
            return ::_wcsicmp(appA.displayName.c_str(), appB.displayName.c_str()) < 0;
        }
        const int cmp = ::_wcsicmp(appA.displayName.c_str(), appB.displayName.c_str());
        if (cmp != 0) {
            return cmp < 0;
        }
        return appA.sizeBytes > appB.sizeBytes;
    });

    filteredRows_.shrink_to_fit();
    appCountPillText_ = std::to_wstring(filteredRows_.size()) + L" ứng dụng";
    totalSizeLabel_ = (totalEstimatedBytes_ > 0)
                          ? (L"Tổng dung lượng ước tính: " + AppManagerEngine::FormatSizeHuman(totalEstimatedBytes_))
                          : L"Tổng dung lượng ước tính: —";
    rowLayoutsDirty_ = true;
    headerLayoutsDirty_ = true;
}

void AppManagerSubView::EnsureHeaderLayouts(const UiResources& ui, float summaryWidth) noexcept {
    if (!ui.dw) {
        return;
    }
    const float clampedSummaryW = (std::max)(40.0f, summaryWidth);
    if (!headerLayoutsDirty_ && headerTitleLayout_ && countPillLayout_ && totalSizeLayout_ &&
        std::fabs(clampedSummaryW - cachedSummaryW_) <= 0.5f) {
        return;
    }

    ReleaseHeaderLayouts();

    IDWriteTextFormat* titleFmt = fontTitle20Bold_ ? fontTitle20Bold_ : ui.fontTitle;
    if (titleFmt) {
        static constexpr std::wstring_view kTitle = L"Quản lý ứng dụng";
        if (SUCCEEDED(ui.dw->CreateTextLayout(
                kTitle.data(), static_cast<UINT32>(kTitle.size()), titleFmt, 320.0f, 32.0f, &headerTitleLayout_)) &&
            headerTitleLayout_) {
            headerTitleLayout_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            headerTitleLayout_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            headerTitleLayout_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            draw::ApplyEllipsisTrimming(ui.dw, headerTitleLayout_);
            DWRITE_TEXT_METRICS m{};
            if (SUCCEEDED(headerTitleLayout_->GetMetrics(&m))) {
                cachedHeaderTitleW_ = std::ceil(m.widthIncludingTrailingWhitespace);
            }
        }
    }

    if (ui.fontBadge) {
        const std::wstring& pillText = appCountPillText_.empty() ? L"0 ứng dụng" : appCountPillText_;
        if (SUCCEEDED(ui.dw->CreateTextLayout(
                pillText.data(), static_cast<UINT32>(pillText.size()), ui.fontBadge, 160.0f, 24.0f, &countPillLayout_)) &&
            countPillLayout_) {
            countPillLayout_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            countPillLayout_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            countPillLayout_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DWRITE_TEXT_METRICS m{};
            if (SUCCEEDED(countPillLayout_->GetMetrics(&m))) {
                cachedCountPillW_ = std::ceil(m.widthIncludingTrailingWhitespace) + 20.0f;
                countPillLayout_->SetMaxWidth(cachedCountPillW_);
            }
        }
    }

    if (ui.fontSmall && !totalSizeLabel_.empty()) {
        if (SUCCEEDED(ui.dw->CreateTextLayout(
                totalSizeLabel_.data(), static_cast<UINT32>(totalSizeLabel_.size()),
                ui.fontSmall, clampedSummaryW, 28.0f, &totalSizeLayout_)) &&
            totalSizeLayout_) {
            totalSizeLayout_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            totalSizeLayout_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            totalSizeLayout_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            draw::ApplyEllipsisTrimming(ui.dw, totalSizeLayout_);
        }
    }

    cachedSummaryW_ = clampedSummaryW;
    headerLayoutsDirty_ = false;
}

void AppManagerSubView::EnsureRowLayouts(const UiResources& ui, float textAvailWidth) noexcept {
    if (!ui.dw) {
        return;
    }
    const float clampedW = (std::max)(24.0f, textAvailWidth);
    if (!rowLayoutsDirty_ && std::fabs(clampedW - cachedRowTextWidth_) <= 0.5f) {
        return;
    }

    IDWriteTextFormat* nameFmt = fontRowNameSemi_ ? fontRowNameSemi_ : ui.fontCardTitle;
    IDWriteTextFormat* subFmt = fontRowSub_ ? fontRowSub_ : ui.fontSmall;
    IDWriteTextFormat* sizeFmt = fontBtnSemi_ ? fontBtnSemi_ : ui.fontSmall;

    DWRITE_TRIMMING trim{};
    trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;

    for (auto& row : filteredRows_) {
        SafeRelease(row.nameLayout);
        SafeRelease(row.subLayout);
        SafeRelease(row.sizeLayout);

        const auto& app = apps_[row.appIndex];
        if (nameFmt && !app.displayName.empty()) {
            if (SUCCEEDED(ui.dw->CreateTextLayout(
                    app.displayName.data(), static_cast<UINT32>(app.displayName.size()),
                    nameFmt, clampedW, 21.0f, &row.nameLayout)) && row.nameLayout) {
                row.nameLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                row.nameLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                row.nameLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                if (ellipsisName_) {
                    row.nameLayout->SetTrimming(&trim, ellipsisName_);
                } else {
                    draw::ApplyEllipsisTrimming(ui.dw, row.nameLayout);
                }
            }
        }
        if (subFmt && !row.subtitle.empty()) {
            if (SUCCEEDED(ui.dw->CreateTextLayout(
                    row.subtitle.data(), static_cast<UINT32>(row.subtitle.size()),
                    subFmt, clampedW, 20.0f, &row.subLayout)) && row.subLayout) {
                row.subLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                row.subLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                row.subLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                if (ellipsisSub_) {
                    row.subLayout->SetTrimming(&trim, ellipsisSub_);
                } else {
                    draw::ApplyEllipsisTrimming(ui.dw, row.subLayout);
                }
            }
        }
        if (sizeFmt && !row.sizeText.empty()) {
            if (SUCCEEDED(ui.dw->CreateTextLayout(
                    row.sizeText.data(), static_cast<UINT32>(row.sizeText.size()),
                    sizeFmt, 78.0f, kRowHeight, &row.sizeLayout)) && row.sizeLayout) {
                row.sizeLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                row.sizeLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
                row.sizeLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
        }
    }

    cachedRowTextWidth_ = clampedW;
    rowLayoutsDirty_ = false;
}

AppManagerSubView::LayoutMetrics AppManagerSubView::ComputeLayout(const D2D1_RECT_F& bounds) const noexcept {
    LayoutMetrics lm{};
    lm.headerRect = D2D1::RectF(bounds.left, bounds.top, bounds.right, bounds.top + kHeaderHeight);

    // Row 1 controls (right-aligned, dynamically sized from bounds width)
    const float boundsW = (std::max)(320.0f, bounds.right - bounds.left);
    const float boundsH = (std::max)(220.0f, bounds.bottom - bounds.top);
    const float r1Top = bounds.top + 3.0f;
    const float r1Bot = r1Top + 34.0f;
    const float refreshW = scanning_ ? 108.0f : 96.0f;
    lm.refreshBtnRect = D2D1::RectF(bounds.right - refreshW, r1Top, bounds.right, r1Bot);

    const float searchW = (std::clamp)(boundsW * 0.27f, 180.0f, 272.0f);
    const float searchRight = lm.refreshBtnRect.left - 8.0f;
    const float searchLeft = (std::max)(bounds.left + 250.0f, searchRight - searchW);
    lm.searchRect = D2D1::RectF(searchLeft, r1Top, (std::max)(searchLeft + 90.0f, searchRight), r1Bot);
    lm.searchClearRect = D2D1::RectF(lm.searchRect.right - 26.0f, r1Top + 4.0f, lm.searchRect.right - 4.0f, r1Bot - 4.0f);

    // Row 2 sort pills + summary
    const float r2Top = bounds.top + 49.0f;
    const float r2Bot = r2Top + 28.0f;
    lm.sortSizeRect = D2D1::RectF(bounds.left, r2Top, bounds.left + 136.0f, r2Bot);
    lm.sortNameRect = D2D1::RectF(lm.sortSizeRect.right + 8.0f, r2Top, lm.sortSizeRect.right + 8.0f + 114.0f, r2Bot);
    lm.summaryRect = D2D1::RectF(lm.sortNameRect.right + 12.0f, r2Top, bounds.right, r2Bot);

    // Scrollable list area
    lm.listRect = D2D1::RectF(bounds.left, bounds.top + kHeaderHeight + 4.0f, bounds.right, bounds.bottom);
    const float viewH = (std::max)(1.0f, lm.listRect.bottom - lm.listRect.top);

    lm.contentHeight = filteredRows_.empty()
                           ? 0.0f
                           : (static_cast<float>(filteredRows_.size()) * kRowStride - kRowGap + kListBottomPad);
    lm.maxScroll = (std::max)(0.0f, lm.contentHeight - viewH);
    lm.hasScrollbar = (lm.maxScroll > 0.5f);
    lm.cardRight = lm.hasScrollbar ? (lm.listRect.right - kScrollbarHitWidth) : lm.listRect.right;

    if (lm.hasScrollbar) {
        const float trackTop = lm.listRect.top + 2.0f;
        const float trackBot = lm.listRect.bottom - 2.0f;
        const float trackH = (std::max)(16.0f, trackBot - trackTop);
        lm.scrollTrackRect = D2D1::RectF(lm.listRect.right - kScrollbarHitWidth, trackTop, lm.listRect.right, trackBot);

        const float thumbH = std::clamp(trackH * (viewH / lm.contentHeight), 28.0f, trackH);
        const float ratio = (lm.maxScroll > 0.0f) ? std::clamp(scroll_.CurrentY() / lm.maxScroll, 0.0f, 1.0f) : 0.0f;
        const float thumbTop = trackTop + (trackH - thumbH) * ratio;
        lm.scrollThumbRect = D2D1::RectF(lm.listRect.right - kScrollbarHitWidth, thumbTop, lm.listRect.right, thumbTop + thumbH);
    }

    // Centered confirm uninstall modal card (dynamically clamped inside bounds)
    const float modalW = (std::min)(436.0f, (std::max)(300.0f, boundsW - 32.0f));
    const float modalH = (std::min)(224.0f, (std::max)(180.0f, boundsH - 24.0f));
    const float cx = (bounds.left + bounds.right) * 0.5f;
    const float cy = (bounds.top + bounds.bottom) * 0.5f;
    lm.modalCardRect = D2D1::RectF(cx - modalW * 0.5f, cy - modalH * 0.5f, cx + modalW * 0.5f, cy + modalH * 0.5f);

    const float btnBot = lm.modalCardRect.bottom - 18.0f;
    const float btnTop = btnBot - 36.0f;
    lm.modalConfirmRect = D2D1::RectF(lm.modalCardRect.right - 18.0f - 148.0f, btnTop, lm.modalCardRect.right - 18.0f, btnBot);
    lm.modalCancelRect = D2D1::RectF(lm.modalConfirmRect.left - 10.0f - 88.0f, btnTop, lm.modalConfirmRect.left - 10.0f, btnBot);

    return lm;
}

void AppManagerSubView::ComputeRowButtons(const D2D1_RECT_F& cardRect,
                                          D2D1_RECT_F& outFolderBtn,
                                          D2D1_RECT_F& outUninstallBtn,
                                          D2D1_RECT_F& outSizeRect) const noexcept {
    const float midY = (cardRect.top + cardRect.bottom) * 0.5f;
    const float btnH = 30.0f;
    const float btnTop = midY - btnH * 0.5f;
    const float btnBot = btnTop + btnH;

    outUninstallBtn = D2D1::RectF(cardRect.right - 12.0f - 94.0f, btnTop, cardRect.right - 12.0f, btnBot);
    outFolderBtn = D2D1::RectF(outUninstallBtn.left - 8.0f - 32.0f, btnTop, outUninstallBtn.left - 8.0f, btnBot);
    outSizeRect = D2D1::RectF(outFolderBtn.left - 12.0f - 78.0f, cardRect.top, outFolderBtn.left - 12.0f, cardRect.bottom);
}

AppManagerSubView::HitResult AppManagerSubView::HitTest(float x, float y, const D2D1_RECT_F& bounds) const noexcept {
    const LayoutMetrics lm = ComputeLayout(bounds);

    if (modalOpen_) {
        if (draw::PointInRect(x, y, lm.modalConfirmRect)) {
            return {HitKind::ModalConfirm, -1};
        }
        if (draw::PointInRect(x, y, lm.modalCancelRect)) {
            return {HitKind::ModalCancel, -1};
        }
        if (!draw::PointInRect(x, y, lm.modalCardRect)) {
            return {HitKind::ModalBackdrop, -1};
        }
        return {HitKind::None, -1};
    }

    if (!searchQuery_.empty() && draw::PointInRect(x, y, lm.searchClearRect)) {
        return {HitKind::SearchClear, -1};
    }
    if (draw::PointInRect(x, y, lm.searchRect)) {
        return {HitKind::SearchBox, -1};
    }
    if (draw::PointInRect(x, y, lm.refreshBtnRect)) {
        return {HitKind::BtnRefresh, -1};
    }
    if (draw::PointInRect(x, y, lm.sortSizeRect)) {
        return {HitKind::SortBySize, -1};
    }
    if (draw::PointInRect(x, y, lm.sortNameRect)) {
        return {HitKind::SortByName, -1};
    }

    if (lm.hasScrollbar && draw::PointInRect(x, y, lm.scrollTrackRect)) {
        return {HitKind::ScrollbarThumb, -1};
    }

    if (draw::PointInRect(x, y, lm.listRect) && !filteredRows_.empty()) {
        const float relY = (y - lm.listRect.top) + scroll_.CurrentY();
        if (relY >= 0.0f) {
            const int idx = static_cast<int>(relY / kRowStride);
            const float inRowY = relY - static_cast<float>(idx) * kRowStride;
            if (idx >= 0 && idx < static_cast<int>(filteredRows_.size()) && inRowY <= kRowHeight) {
                const float rowTop = lm.listRect.top + static_cast<float>(idx) * kRowStride - scroll_.CurrentY();
                const D2D1_RECT_F cardRect = D2D1::RectF(lm.listRect.left, rowTop, lm.cardRight, rowTop + kRowHeight);
                D2D1_RECT_F folderBtn{}, uninstallBtn{}, sizeRect{};
                ComputeRowButtons(cardRect, folderBtn, uninstallBtn, sizeRect);
                if (draw::PointInRect(x, y, uninstallBtn)) {
                    return {HitKind::RowUninstall, idx};
                }
                if (filteredRows_[static_cast<size_t>(idx)].hasFolder && draw::PointInRect(x, y, folderBtn)) {
                    return {HitKind::RowFolder, idx};
                }
            }
        }
    }

    return {HitKind::None, -1};
}

void AppManagerSubView::ClampScroll(const D2D1_RECT_F& bounds) noexcept {
    const LayoutMetrics lm = ComputeLayout(bounds);
    scroll_.SetMaxScroll(lm.maxScroll);
}

void AppManagerSubView::EnsureCachedResources(const UiResources& ui) noexcept {
    if (!ui.rt || !ui.factory || !ui.dw) {
        return;
    }

    if (cachedRt_ != ui.rt) {
        ReleaseCachedResources();
        cachedRt_ = ui.rt;
        iconsNeedCommit_ = true;
    }

    if (!roundStroke_) {
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND);
        ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStroke_);
    }

    if (!refreshArrowGeo_) {
        if (SUCCEEDED(ui.factory->CreatePathGeometry(&refreshArrowGeo_)) && refreshArrowGeo_) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(refreshArrowGeo_->Open(&sink)) && sink) {
                // Circular open arc centered at (0,0), r=5.6
                sink->BeginFigure(D2D1::Point2F(4.2f, -3.7f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment(
                    D2D1::Point2F(5.5f, 1.0f),
                    D2D1::SizeF(5.6f, 5.6f),
                    0.0f,
                    D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                    D2D1_ARC_SIZE_LARGE));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);

                // Arrowhead at top-right tip
                sink->BeginFigure(D2D1::Point2F(2.1f, -5.6f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(4.6f, -3.6f));
                sink->AddLine(D2D1::Point2F(2.2f, -1.7f));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                sink->Release();
            }
        }
    }

    if (!folderIconGeo_) {
        if (SUCCEEDED(ui.factory->CreatePathGeometry(&folderIconGeo_)) && folderIconGeo_) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(folderIconGeo_->Open(&sink)) && sink) {
                // Clean minimalist folder outline centered in [-7..7, -5.5..5.5]
                sink->BeginFigure(D2D1::Point2F(-6.5f, -3.8f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(-6.5f, 4.8f));
                sink->AddLine(D2D1::Point2F(6.5f, 4.8f));
                sink->AddLine(D2D1::Point2F(6.5f, -2.2f));
                sink->AddLine(D2D1::Point2F(0.2f, -2.2f));
                sink->AddLine(D2D1::Point2F(-1.5f, -4.6f));
                sink->AddLine(D2D1::Point2F(-5.8f, -4.6f));
                sink->AddLine(D2D1::Point2F(-6.5f, -3.8f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                sink->Release();
            }
        }
    }

    if (!cubeIconGeo_) {
        if (SUCCEEDED(ui.factory->CreatePathGeometry(&cubeIconGeo_)) && cubeIconGeo_) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(cubeIconGeo_->Open(&sink)) && sink) {
                // Minimalist isometric app-cube centered in [-8..8, -9..9]
                sink->BeginFigure(D2D1::Point2F(0.0f, -8.5f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(7.5f, -4.2f));
                sink->AddLine(D2D1::Point2F(7.5f, 4.2f));
                sink->AddLine(D2D1::Point2F(0.0f, 8.5f));
                sink->AddLine(D2D1::Point2F(-7.5f, 4.2f));
                sink->AddLine(D2D1::Point2F(-7.5f, -4.2f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);

                sink->BeginFigure(D2D1::Point2F(-7.5f, -4.2f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(0.0f, 0.0f));
                sink->AddLine(D2D1::Point2F(7.5f, -4.2f));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);

                sink->BeginFigure(D2D1::Point2F(0.0f, 0.0f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(0.0f, 8.5f));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);

                sink->Close();
                sink->Release();
            }
        }
    }

    if (!bottomFadeBrush_) {
        const D2D1_GRADIENT_STOP stops[2] = {
            {0.0f, Theme::WithAlpha(Theme::BG_WIN_STOP1, 0.0f)},
            {1.0f, Theme::WithAlpha(Theme::BG_WIN_STOP1, 0.94f)},
        };
        ID2D1GradientStopCollection* stopCol = nullptr;
        if (SUCCEEDED(ui.rt->CreateGradientStopCollection(stops, 2, &stopCol)) && stopCol) {
            ui.rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, 18.0f)),
                stopCol,
                &bottomFadeBrush_);
            stopCol->Release();
        }
    }

    if (!fontTitle20Bold_) {
        ui.dw->CreateTextFormat(
            Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 20.0f, L"vi-VN", &fontTitle20Bold_);
    }
    if (!fontRowNameSemi_) {
        ui.dw->CreateTextFormat(
            Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 13.5f, L"vi-VN", &fontRowNameSemi_);
        ApplyFormatEllipsisTrimming(ui.dw, fontRowNameSemi_, ellipsisName_);
    }
    if (!fontRowSub_) {
        ui.dw->CreateTextFormat(
            Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_REGULAR, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 11.5f, L"vi-VN", &fontRowSub_);
        ApplyFormatEllipsisTrimming(ui.dw, fontRowSub_, ellipsisSub_);
    }
    if (!fontBtnSemi_) {
        ui.dw->CreateTextFormat(
            Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"vi-VN", &fontBtnSemi_);
    }
    if (!fontModalTitle_) {
        ui.dw->CreateTextFormat(
            Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 16.0f, L"vi-VN", &fontModalTitle_);
        ApplyFormatEllipsisTrimming(ui.dw, fontModalTitle_, ellipsisModal_);
    }
    if (!uninstallBtnLayout_ && (fontBtnSemi_ || ui.fontSmall)) {
        static constexpr std::wstring_view kUninstLabel = L"Gỡ cài đặt";
        IDWriteTextFormat* fmt = fontBtnSemi_ ? fontBtnSemi_ : ui.fontSmall;
        if (SUCCEEDED(ui.dw->CreateTextLayout(
                kUninstLabel.data(), static_cast<UINT32>(kUninstLabel.size()),
                fmt, 94.0f, 30.0f, &uninstallBtnLayout_)) && uninstallBtnLayout_) {
            uninstallBtnLayout_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            uninstallBtnLayout_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            uninstallBtnLayout_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
        cachedRefTextW_ = draw::MeasureTextWidth(ui, L"Làm mới", fmt, 100.0f);
        cachedScanTextW_ = draw::MeasureTextWidth(ui, L"Đang quét...", fmt, 100.0f);
    }
}

void AppManagerSubView::ReleaseCachedResources() noexcept {
    ReleaseRowLayouts();
    ReleaseHeaderLayouts();
    SafeRelease(uninstallBtnLayout_);
    SafeRelease(roundStroke_);
    SafeRelease(refreshArrowGeo_);
    SafeRelease(folderIconGeo_);
    SafeRelease(cubeIconGeo_);
    SafeRelease(bottomFadeBrush_);
    SafeRelease(fontTitle20Bold_);
    SafeRelease(fontRowNameSemi_);
    SafeRelease(fontRowSub_);
    SafeRelease(fontBtnSemi_);
    SafeRelease(fontModalTitle_);
    SafeRelease(ellipsisName_);
    SafeRelease(ellipsisSub_);
    SafeRelease(ellipsisModal_);
    cachedRt_ = nullptr;
    iconsNeedCommit_ = true;
}

void AppManagerSubView::DrawFallbackCubeIcon(const UiResources& ui,
                                             const D2D1_RECT_F& box,
                                             const D2D1_COLOR_F& color) const noexcept {
    if (!ui.rt || !ui.brush || !cubeIconGeo_) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    D2D1_MATRIX_3X2_F prev{};
    ui.rt->GetTransform(&prev);
    const float cx = (box.left + box.right) * 0.5f;
    const float cy = (box.top + box.bottom) * 0.5f;
    ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * prev);
    ui.brush->SetColor(eff);
    ui.rt->DrawGeometry(cubeIconGeo_, ui.brush, 1.6f, roundStroke_);
    ui.rt->SetTransform(prev);
}

void AppManagerSubView::DrawFolderIcon(const UiResources& ui,
                                       const D2D1_RECT_F& rect,
                                       const D2D1_COLOR_F& color) const noexcept {
    if (!ui.rt || !ui.brush || !folderIconGeo_) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    D2D1_MATRIX_3X2_F prev{};
    ui.rt->GetTransform(&prev);
    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * prev);
    ui.brush->SetColor(eff);
    ui.rt->DrawGeometry(folderIconGeo_, ui.brush, 1.5f, roundStroke_);
    ui.rt->SetTransform(prev);
}

void AppManagerSubView::DrawRefreshIcon(const UiResources& ui,
                                        const D2D1_RECT_F& rect,
                                        const D2D1_COLOR_F& color) const noexcept {
    if (!ui.rt || !ui.brush || !refreshArrowGeo_) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    D2D1_MATRIX_3X2_F prev{};
    ui.rt->GetTransform(&prev);
    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * prev);
    ui.brush->SetColor(eff);
    ui.rt->DrawGeometry(refreshArrowGeo_, ui.brush, 1.6f, roundStroke_);
    ui.rt->SetTransform(prev);
}

void AppManagerSubView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    EnsureCachedResources(ui);
    if (iconCache_ && (iconsNeedCommit_ || iconCache_->HasPendingCommits())) {
        iconCache_->CommitPreloadedBitmaps(ui.rt);
        iconsNeedCommit_ = false;
    }
    ClampScroll(bounds);
    const LayoutMetrics lm = ComputeLayout(bounds);

    // Pre-build cached header & row IDWriteTextLayouts ONLY on data/width change (ZERO per-frame allocs!)
    EnsureHeaderLayouts(ui, lm.summaryRect.right - lm.summaryRect.left);
    if (!filteredRows_.empty()) {
        const D2D1_RECT_F sampleCard = D2D1::RectF(lm.listRect.left, lm.listRect.top, lm.cardRight, lm.listRect.top + kRowHeight);
        D2D1_RECT_F sFolder{}, sUninst{}, sSize{};
        ComputeRowButtons(sampleCard, sFolder, sUninst, sSize);
        const float textLeft = sampleCard.left + 60.0f;
        EnsureRowLayouts(ui, sSize.left - 10.0f - textLeft);
    }

    // -----------------------------------------------------------------------
    // 1. Fixed Header (Row 1: Title + Count Pill | Search + Làm mới)
    // -----------------------------------------------------------------------
    const float titleW = (cachedHeaderTitleW_ > 0.0f) ? cachedHeaderTitleW_ : 180.0f;
    const D2D1_RECT_F titleRect = D2D1::RectF(bounds.left, bounds.top + 4.0f, bounds.left + titleW + 4.0f, bounds.top + 36.0f);
    if (headerTitleLayout_) {
        ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::TITLE_GENZ));
        ui.rt->DrawTextLayout(D2D1::Point2F(titleRect.left, titleRect.top), headerTitleLayout_, ui.brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    const float pillW = (cachedCountPillW_ > 0.0f) ? cachedCountPillW_ : 96.0f;
    const D2D1_RECT_F pillRect = D2D1::RectF(
        titleRect.right + 10.0f,
        bounds.top + 8.0f,
        (std::min)(lm.searchRect.left - 10.0f, titleRect.right + 10.0f + pillW),
        bounds.top + 32.0f);
    if (pillRect.right > pillRect.left + 20.0f) {
        FillRoundRect(ui, pillRect, 8.0f, Theme::HEADER_PILL_BG);
        DrawRoundRect(ui, pillRect, 8.0f, Theme::TURBO_HEADER_PILL_BORDER, 1.0f);
        if (countPillLayout_) {
            ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::HEADER_PILL_TEXT));
            ui.rt->DrawTextLayout(D2D1::Point2F(pillRect.left, pillRect.top), countPillLayout_, ui.brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    }

    // Search Box
    const bool searchHov = (hover_.kind == HitKind::SearchBox || hover_.kind == HitKind::SearchClear);
    FillRoundRect(ui, lm.searchRect, 10.0f, Theme::BG_CARD);
    DrawRoundRect(ui, lm.searchRect, 10.0f,
                  searchFocused_ ? Theme::BORDER_ACTIVE : (searchHov ? Theme::CHECKBOX_BORDER : Theme::BORDER_DEFAULT),
                  searchFocused_ ? 1.3f : 1.0f);

    const D2D1_RECT_F glassRect = D2D1::RectF(lm.searchRect.left + 9.0f, lm.searchRect.top + 9.0f,
                                              lm.searchRect.left + 25.0f, lm.searchRect.top + 25.0f);
    icons::DrawSearchGlass(ui, glassRect, searchFocused_ ? Theme::ACCENT_PRIMARY : Theme::TEXT_MUTED);

    const float textLeft = lm.searchRect.left + 30.0f;
    const float textRight = searchQuery_.empty() ? (lm.searchRect.right - 10.0f) : (lm.searchClearRect.left - 2.0f);
    const D2D1_RECT_F queryRect = D2D1::RectF(textLeft, lm.searchRect.top, textRight, lm.searchRect.bottom);
    if (searchQuery_.empty()) {
        draw::DrawTextEllipsis(ui, L"Tìm ứng dụng...", ui.fontSmall, queryRect, Theme::TEXT_MUTED,
                               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    } else {
        if (searchAllSelected_ && searchFocused_) {
            const float qw = (std::min)(textRight - textLeft, draw::MeasureTextWidth(ui, searchQuery_, ui.fontSmall, textRight - textLeft));
            FillRoundRect(ui, D2D1::RectF(textLeft - 1.0f, lm.searchRect.top + 7.0f, textLeft + qw + 2.0f, lm.searchRect.bottom - 7.0f),
                          4.0f, Theme::HEADER_PILL_BG);
        }
        draw::DrawTextEllipsis(ui, searchQuery_, ui.fontSmall, queryRect, Theme::TITLE_GENZ,
                               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

        // Clear '×'
        const bool clrHov = (hover_.kind == HitKind::SearchClear);
        if (clrHov) {
            draw::FillCircle(ui, (lm.searchClearRect.left + lm.searchClearRect.right) * 0.5f,
                             (lm.searchClearRect.top + lm.searchClearRect.bottom) * 0.5f, 8.5f, Theme::TURBO_PILL_NEUTRAL_BG);
        }
        DrawTextClipped(ui, L"×", ui.fontBody, lm.searchClearRect,
                        clrHov ? Theme::TITLE_GENZ : Theme::TEXT_MUTED,
                        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }
    if (searchFocused_ && !searchAllSelected_) {
        const float qWidth = searchQuery_.empty() ? 0.0f : draw::MeasureTextWidth(ui, searchQuery_, ui.fontSmall, textRight - textLeft);
        const float caretX = (std::min)(textRight - 1.0f, textLeft + qWidth + 1.0f);
        draw::DrawLine(ui, caretX, lm.searchRect.top + 8.0f, caretX, lm.searchRect.bottom - 8.0f, Theme::ACCENT_PRIMARY, 1.3f);
    }

    // Refresh Button
    const bool refHov = (!scanning_ && hover_.kind == HitKind::BtnRefresh);
    const bool refPress = (!scanning_ && pressed_.kind == HitKind::BtnRefresh);
    const D2D1_COLOR_F refBg = refPress ? Theme::BG_SURFACE_SUBTLE : (refHov ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD);
    const D2D1_COLOR_F refBd = (refHov || refPress) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT;
    FillRoundRect(ui, lm.refreshBtnRect, 10.0f, refBg);
    DrawRoundRect(ui, lm.refreshBtnRect, 10.0f, refBd, 1.1f);

    const std::wstring refLabel = scanning_ ? L"Đang quét..." : L"Làm mới";
    const D2D1_COLOR_F refCol = scanning_ ? Theme::WithAlpha(Theme::TURBO_REFRESH_TEXT, 0.65f) : Theme::TURBO_REFRESH_TEXT;
    IDWriteTextFormat* btnFmt = fontBtnSemi_ ? fontBtnSemi_ : ui.fontSmall;
    const float refTextW = scanning_
        ? (cachedScanTextW_ > 0.0f ? cachedScanTextW_ : 68.0f)
        : (cachedRefTextW_ > 0.0f ? cachedRefTextW_ : 52.0f);
    const float iconSize = 14.0f;
    const float refTotalW = iconSize + 6.0f + refTextW;
    const float refStartX = (lm.refreshBtnRect.left + lm.refreshBtnRect.right - refTotalW) * 0.5f;
    const float refMidY = (lm.refreshBtnRect.top + lm.refreshBtnRect.bottom) * 0.5f;
    DrawRefreshIcon(ui, D2D1::RectF(refStartX, refMidY - 7.0f, refStartX + iconSize, refMidY + 7.0f), refCol);
    DrawTextClipped(ui, refLabel, btnFmt,
                    D2D1::RectF(refStartX + iconSize + 6.0f, lm.refreshBtnRect.top, lm.refreshBtnRect.right - 4.0f, lm.refreshBtnRect.bottom),
                    refCol, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    // -----------------------------------------------------------------------
    // Row 2: Sort Pills + Estimated Total Size
    // -----------------------------------------------------------------------
    auto drawSortPill = [&](const D2D1_RECT_F& r, std::wstring_view label, bool active, bool hov) {
        const D2D1_COLOR_F bg = active ? Theme::HEADER_PILL_BG : (hov ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD);
        const D2D1_COLOR_F bd = active ? Theme::TURBO_HEADER_PILL_BORDER : (hov ? Theme::CHECKBOX_BORDER : Theme::BORDER_DEFAULT);
        const D2D1_COLOR_F fg = active ? Theme::HEADER_PILL_TEXT : Theme::TEXT_SECONDARY;
        FillRoundRect(ui, r, 8.0f, bg);
        DrawRoundRect(ui, r, 8.0f, bd, 1.0f);
        DrawTextClipped(ui, label, btnFmt, r, fg, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    };

    drawSortPill(lm.sortSizeRect, L"Theo dung lượng ↓", sortBySize_, hover_.kind == HitKind::SortBySize);
    drawSortPill(lm.sortNameRect, L"Theo tên A–Z", !sortBySize_, hover_.kind == HitKind::SortByName);

    if (totalSizeLayout_) {
        ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::TEXT_SECONDARY));
        ui.rt->DrawTextLayout(D2D1::Point2F(lm.summaryRect.left, lm.summaryRect.top), totalSizeLayout_, ui.brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    draw::DrawLine(ui, bounds.left, bounds.top + kHeaderHeight - 2.0f, bounds.right, bounds.top + kHeaderHeight - 2.0f,
                   Theme::TURBO_DIVIDER, 1.0f);

    // -----------------------------------------------------------------------
    // 2. Scrollable App List (ALIASED clip + ScopedScrollTextMode + Viewport Culling!)
    // -----------------------------------------------------------------------
    const float scrollY = scroll_.SnappedY(ui.dpiScale);
    ui.rt->PushAxisAlignedClip(lm.listRect, D2D1_ANTIALIAS_MODE_ALIASED);
    {
        draw::ScopedScrollTextMode scrollMode(ui, scroll_.IsAnimating());
        const UiResources scrollUi = scrollMode.MakeUi(ui);
        const D2D1_DRAW_TEXT_OPTIONS textOpts = scrollUi.isScrolling
            ? D2D1_DRAW_TEXT_OPTIONS_CLIP
            : (D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
        auto snapPt = [&](float x, float y) noexcept -> D2D1_POINT_2F {
            return scrollUi.isScrolling
                ? D2D1::Point2F(draw::SnapDip(scrollUi, x), draw::SnapDip(scrollUi, y))
                : D2D1::Point2F(x, y);
        };

        if (filteredRows_.empty()) {
            const D2D1_RECT_F emptyCard = D2D1::RectF(
                lm.listRect.left,
                lm.listRect.top + 8.0f,
                lm.listRect.right,
                lm.listRect.top + 104.0f);
            FillRoundRect(scrollUi, emptyCard, 12.0f, Theme::BG_CARD);
            DrawRoundRect(scrollUi, emptyCard, 12.0f, Theme::BORDER_DEFAULT, 1.0f);
            const std::wstring msg = scanning_
                                         ? L"Đang quét danh sách ứng dụng đã cài đặt..."
                                         : (apps_.empty()
                                                ? L"Chưa có dữ liệu ứng dụng. Nhấn Làm mới để quét."
                                                : L"Không tìm thấy ứng dụng phù hợp với từ khóa tìm kiếm.");
            draw::DrawTextEllipsis(
                scrollUi, msg, scrollUi.fontBody,
                D2D1::RectF(emptyCard.left + 16.0f, emptyCard.top, emptyCard.right - 16.0f, emptyCard.bottom),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        } else {
            const int firstIdx = (std::max)(0, static_cast<int>(std::floor(scrollY / kRowStride)) - 1);
            const int lastIdx = (std::min)(
                static_cast<int>(filteredRows_.size()) - 1,
                static_cast<int>(std::ceil((scrollY + (lm.listRect.bottom - lm.listRect.top)) / kRowStride)) + 1);

            const float effectiveAlpha = (std::clamp)(scrollUi.contentAlpha, 0.0f, 1.0f);
            const D2D1_COLOR_F titleCol = draw::ApplyContentAlpha(scrollUi, Theme::CARD_BENTO_TITLE);
            const D2D1_COLOR_F subCol = draw::ApplyContentAlpha(scrollUi, Theme::TEXT_SECONDARY);
            const D2D1_COLOR_F sizePosCol = draw::ApplyContentAlpha(scrollUi, Theme::TITLE_GENZ);
            const D2D1_COLOR_F sizeZeroCol = draw::ApplyContentAlpha(scrollUi, Theme::TEXT_MUTED);

            for (int i = firstIdx; i <= lastIdx; ++i) {
                const float rowTop = lm.listRect.top + static_cast<float>(i) * kRowStride - scrollY;
                const float rowBot = rowTop + kRowHeight;
                if (rowBot < lm.listRect.top || rowTop > lm.listRect.bottom) {
                    continue;
                }

                const auto& row = filteredRows_[static_cast<size_t>(i)];
                const auto& app = apps_[row.appIndex];

                const D2D1_RECT_F cardRect = D2D1::RectF(lm.listRect.left, rowTop, lm.cardRight, rowBot);
                const bool rowHov = (!modalOpen_ && hover_.rowIndex == i);

                DrawSoftCardShadow(scrollUi, cardRect, 12.0f);
                FillRoundRect(scrollUi, cardRect, 12.0f, rowHov ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD);
                DrawRoundRect(scrollUi, cardRect, 12.0f, rowHov ? Theme::CHECKBOX_BORDER : Theme::BORDER_DEFAULT, 1.0f);
                DrawTopSpecular(scrollUi, cardRect, 12.0f);

                // Real WIC App Logo Container (36x36px, r=9px) — O(1) RAM-committed bitmap lookup ONLY (ZERO disk I/O!)
                const float iconTop = rowTop + (kRowHeight - 36.0f) * 0.5f;
                const D2D1_RECT_F iconBox = D2D1::RectF(cardRect.left + 12.0f, iconTop, cardRect.left + 48.0f, iconTop + 36.0f);
                FillRoundRect(scrollUi, iconBox, 9.0f, Theme::TURBO_FEAT_ICON_BG);
                DrawRoundRect(scrollUi, iconBox, 9.0f, Theme::TURBO_DIVIDER, 1.0f);

                ID2D1Bitmap* appBmp = iconCache_ ? iconCache_->GetCachedBitmapOnly(app.id) : nullptr;
                if (appBmp != nullptr) {
                    const D2D1_RECT_F bmpRect = D2D1::RectF(
                        iconBox.left + 3.0f, iconBox.top + 3.0f, iconBox.right - 3.0f, iconBox.bottom - 3.0f);
                    scrollUi.rt->DrawBitmap(appBmp, bmpRect, effectiveAlpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                } else {
                    DrawFallbackCubeIcon(scrollUi, iconBox, Theme::ACCENT_PRIMARY);
                }

                // Right-side controls
                D2D1_RECT_F folderBtn{}, uninstallBtn{}, sizeRect{};
                ComputeRowButtons(cardRect, folderBtn, uninstallBtn, sizeRect);

                // Middle: Pre-cached IDWriteTextLayout* (ZERO CreateTextLayout calls per frame!)
                const float midLeft = iconBox.right + 12.0f;
                if (sizeRect.left - 10.0f > midLeft + 8.0f) {
                    if (row.nameLayout) {
                        scrollUi.brush->SetColor(titleCol);
                        scrollUi.rt->DrawTextLayout(snapPt(midLeft, rowTop + 9.0f), row.nameLayout, scrollUi.brush, textOpts);
                    }
                    if (row.subLayout) {
                        scrollUi.brush->SetColor(subCol);
                        scrollUi.rt->DrawTextLayout(snapPt(midLeft, rowTop + 31.0f), row.subLayout, scrollUi.brush, textOpts);
                    }
                }

                // Size column (pre-cached layout)
                if (row.sizeLayout) {
                    scrollUi.brush->SetColor(app.sizeBytes > 0 ? sizePosCol : sizeZeroCol);
                    scrollUi.rt->DrawTextLayout(snapPt(sizeRect.left, sizeRect.top), row.sizeLayout, scrollUi.brush, textOpts);
                }

                // Compact Open Folder button
                const bool fHov = (!modalOpen_ && row.hasFolder && hover_.kind == HitKind::RowFolder && hover_.rowIndex == i);
                const bool fPress = (!modalOpen_ && row.hasFolder && pressed_.kind == HitKind::RowFolder && pressed_.rowIndex == i);
                FillRoundRect(scrollUi, folderBtn, 8.0f,
                              !row.hasFolder ? Theme::TURBO_ICONBOX_OFF_BG
                                             : (fPress ? Theme::BG_SURFACE_SUBTLE : (fHov ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD)));
                DrawRoundRect(scrollUi, folderBtn, 8.0f,
                              !row.hasFolder ? Theme::TURBO_ICONBOX_OFF_BORDER : (fHov ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT), 1.0f);
                DrawFolderIcon(scrollUi, folderBtn,
                               !row.hasFolder ? Theme::WithAlpha(Theme::TEXT_MUTED, 0.55f)
                                              : (fHov ? Theme::ACCENT_PRIMARY : Theme::TEXT_SECONDARY));

                // Uninstall button (soft coral Danger border/text + cached label layout)
                const bool uEnabled = !uninstalling_;
                const bool uHov = (!modalOpen_ && uEnabled && hover_.kind == HitKind::RowUninstall && hover_.rowIndex == i);
                const bool uPress = (!modalOpen_ && uEnabled && pressed_.kind == HitKind::RowUninstall && pressed_.rowIndex == i);
                const D2D1_COLOR_F uBg = (uHov || uPress) ? Theme::DANGER_SOFT_BG : Theme::BG_CARD;
                const D2D1_COLOR_F uBd = uEnabled ? (uHov ? Theme::DANGER_TEXT : Theme::DANGER_SOFT_BORDER) : Theme::TURBO_ICONBOX_OFF_BORDER;
                const D2D1_COLOR_F uFg = uEnabled ? Theme::DANGER_TEXT : Theme::WithAlpha(Theme::DANGER_TEXT, 0.45f);
                FillRoundRect(scrollUi, uninstallBtn, 8.0f, uBg);
                DrawRoundRect(scrollUi, uninstallBtn, 8.0f, uBd, 1.1f);
                if (uninstallBtnLayout_) {
                    scrollUi.brush->SetColor(draw::ApplyContentAlpha(scrollUi, uFg));
                    scrollUi.rt->DrawTextLayout(snapPt(uninstallBtn.left, uninstallBtn.top), uninstallBtnLayout_, scrollUi.brush, textOpts);
                }
            }

            // Bottom soft fade when scrolled above bottom
            if (lm.hasScrollbar && bottomFadeBrush_ && (lm.maxScroll - scrollY) > 2.0f) {
                const D2D1_RECT_F fadeRect = D2D1::RectF(lm.listRect.left, lm.listRect.bottom - 18.0f, lm.cardRight, lm.listRect.bottom);
                bottomFadeBrush_->SetStartPoint(D2D1::Point2F(fadeRect.left, fadeRect.top));
                bottomFadeBrush_->SetEndPoint(D2D1::Point2F(fadeRect.left, fadeRect.bottom));
                bottomFadeBrush_->SetOpacity(effectiveAlpha);
                scrollUi.rt->FillRectangle(fadeRect, bottomFadeBrush_);
            }
        }
    }

    // Slim scrollbar (5px idle -> 7px hover/drag, aligned to snapped scroll offset)
    if (lm.hasScrollbar) {
        const float trackH = (std::max)(1.0f, lm.scrollTrackRect.bottom - lm.scrollTrackRect.top);
        const float thumbH = (std::max)(24.0f, lm.scrollThumbRect.bottom - lm.scrollThumbRect.top);
        const float ratio = (lm.maxScroll > 0.5f) ? (std::clamp)(scrollY / lm.maxScroll, 0.0f, 1.0f) : 0.0f;
        const float thumbTop = lm.scrollTrackRect.top + (trackH - thumbH) * ratio;
        const bool sbActive = draggingScrollbar_ || hover_.kind == HitKind::ScrollbarThumb;
        const float halfW = sbActive ? 3.5f : 2.5f;
        const float cx = lm.listRect.right - 5.5f;
        const D2D1_RECT_F thumb = D2D1::RectF(cx - halfW, thumbTop, cx + halfW, thumbTop + thumbH);
        FillRoundRect(ui, thumb, halfW,
                      draggingScrollbar_ ? Theme::SCROLL_THUMB_DRAG
                                         : (sbActive ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB));
    }

    ui.rt->PopAxisAlignedClip();

    // -----------------------------------------------------------------------
    // 3. Centered Direct2D Confirm Uninstall Modal (ZERO PushLayer)
    // -----------------------------------------------------------------------
    if (modalOpen_) {
        DrawModal(ui, lm, bounds);
    }
}

void AppManagerSubView::DrawModal(const UiResources& ui,
                                  const LayoutMetrics& lm,
                                  const D2D1_RECT_F& bounds) const noexcept {
    // Scrim covering the SubView bounds cleanly
    FillRoundRect(ui, bounds, 12.0f, Theme::MODAL_SCRIM_LIGHT);

    DrawSoftCardShadow(ui, lm.modalCardRect, 16.0f);
    FillRoundRect(ui, lm.modalCardRect, 16.0f, Theme::BG_CARD);
    DrawRoundRect(ui, lm.modalCardRect, 16.0f, Theme::BORDER_DEFAULT, 1.2f);
    DrawTopSpecular(ui, lm.modalCardRect, 16.0f);

    const float pad = 20.0f;
    // Real 44x44 App Logo
    const D2D1_RECT_F iconBox = D2D1::RectF(
        lm.modalCardRect.left + pad,
        lm.modalCardRect.top + pad,
        lm.modalCardRect.left + pad + 44.0f,
        lm.modalCardRect.top + pad + 44.0f);
    FillRoundRect(ui, iconBox, 11.0f, Theme::TURBO_FEAT_ICON_BG);
    DrawRoundRect(ui, iconBox, 11.0f, Theme::TURBO_DIVIDER, 1.0f);

    ID2D1Bitmap* appBmp = iconCache_ ? iconCache_->GetCachedBitmapOnly(pendingApp_.id) : nullptr;
    if (appBmp != nullptr) {
        const D2D1_RECT_F bmpRect = D2D1::RectF(
            iconBox.left + 4.0f, iconBox.top + 4.0f, iconBox.right - 4.0f, iconBox.bottom - 4.0f);
        ui.rt->DrawBitmap(appBmp, bmpRect, (std::clamp)(ui.contentAlpha, 0.0f, 1.0f),
                          D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    } else {
        DrawFallbackCubeIcon(ui, iconBox, Theme::ACCENT_PRIMARY);
    }

    const D2D1_RECT_F titleRect = D2D1::RectF(
        iconBox.right + 14.0f, iconBox.top + 2.0f, lm.modalCardRect.right - pad, iconBox.top + 24.0f);
    draw::DrawTextEllipsis(ui, pendingApp_.displayName, fontModalTitle_ ? fontModalTitle_ : ui.fontHeading,
                           titleRect, Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    std::wstring meta = pendingApp_.publisher.empty() ? L"Ứng dụng đã cài đặt" : pendingApp_.publisher;
    if (pendingApp_.sizeBytes > 0) {
        meta += L"  •  " + AppManagerEngine::FormatSizeHuman(pendingApp_.sizeBytes);
    }
    const D2D1_RECT_F metaRect = D2D1::RectF(
        iconBox.right + 14.0f, iconBox.top + 25.0f, lm.modalCardRect.right - pad, iconBox.bottom);
    draw::DrawTextEllipsis(ui, meta, fontRowSub_ ? fontRowSub_ : ui.fontSmall,
                           metaRect, Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    // Warning note box
    const D2D1_RECT_F warnBox = D2D1::RectF(
        lm.modalCardRect.left + pad,
        iconBox.bottom + 16.0f,
        lm.modalCardRect.right - pad,
        lm.modalCancelRect.top - 16.0f);
    FillRoundRect(ui, warnBox, 10.0f, Theme::DANGER_SOFT_BG);
    DrawRoundRect(ui, warnBox, 10.0f, Theme::DANGER_SOFT_BORDER, 1.0f);
    const D2D1_RECT_F warnTextRect = D2D1::RectF(warnBox.left + 12.0f, warnBox.top + 8.0f, warnBox.right - 12.0f, warnBox.bottom - 8.0f);
    DrawTextClipped(ui,
                    L"Trình gỡ cài đặt gốc của ứng dụng sẽ được mở để gỡ bỏ hoàn toàn khỏi máy.",
                    ui.fontSmall,
                    warnTextRect,
                    Theme::DANGER_TEXT,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                    true);

    // Buttons: Hủy | Gỡ cài đặt ngay
    IDWriteTextFormat* btnFmt = fontBtnSemi_ ? fontBtnSemi_ : ui.fontSmall;
    const bool cHov = (hover_.kind == HitKind::ModalCancel);
    const bool cPress = (pressed_.kind == HitKind::ModalCancel);
    FillRoundRect(ui, lm.modalCancelRect, 9.0f, cPress ? Theme::BG_SURFACE_SUBTLE : (cHov ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD));
    DrawRoundRect(ui, lm.modalCancelRect, 9.0f, cHov ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT, 1.0f);
    DrawTextClipped(ui, L"Hủy", btnFmt, lm.modalCancelRect, Theme::TURBO_REFRESH_TEXT,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    const bool okHov = (hover_.kind == HitKind::ModalConfirm);
    const bool okPress = (pressed_.kind == HitKind::ModalConfirm);
    const D2D1_COLOR_F okBg = okPress ? Theme::TURBO_STOP_TEXT : (okHov ? Theme::TURBO_ORB_CORAL_EDGE : Theme::DANGER_TEXT);
    FillRoundRect(ui, lm.modalConfirmRect, 9.0f, okBg);
    DrawTextClipped(ui, L"Gỡ cài đặt ngay", btnFmt, lm.modalConfirmRect, Theme::TEXT_ON_ACCENT,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
}

bool AppManagerSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    if (draggingScrollbar_) {
        const LayoutMetrics lm = ComputeLayout(bounds);
        const float trackH = (std::max)(1.0f, lm.scrollTrackRect.bottom - lm.scrollTrackRect.top);
        const float thumbH = lm.scrollThumbRect.bottom - lm.scrollThumbRect.top;
        const float travel = (std::max)(1.0f, trackH - thumbH);
        const float dy = y - dragStartMouseY_;
        const float newY = dragStartScrollY_ + (dy / travel) * lm.maxScroll;
        const float prevY = scroll_.CurrentY();
        scroll_.SetDragTarget(newY);
        return std::fabs(scroll_.CurrentY() - prevY) > 0.05f;
    }

    const HitResult next = HitTest(x, y, bounds);
    if (next == hover_) {
        return false;
    }
    hover_ = next;
    return true;
}

bool AppManagerSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    const HitResult hit = HitTest(x, y, bounds);
    pressed_ = hit;

    if (modalOpen_) {
        return true;
    }

    if (hit.kind == HitKind::SearchBox) {
        const bool wasFocused = searchFocused_;
        searchFocused_ = true;
        searchAllSelected_ = false;
        return !wasFocused;
    }

    bool changed = false;
    if (searchFocused_) {
        searchFocused_ = false;
        searchAllSelected_ = false;
        changed = true;
    }

    if (hit.kind == HitKind::ScrollbarThumb) {
        const LayoutMetrics lm = ComputeLayout(bounds);
        draggingScrollbar_ = true;
        dragStartMouseY_ = y;
        if (!draw::PointInRect(x, y, lm.scrollThumbRect)) {
            const float trackTop = lm.scrollTrackRect.top;
            const float trackH = (std::max)(1.0f, lm.scrollTrackRect.bottom - trackTop);
            const float ratio = std::clamp((y - trackTop) / trackH, 0.0f, 1.0f);
            scroll_.SetDragTarget(ratio * lm.maxScroll);
        }
        dragStartScrollY_ = scroll_.CurrentY();
        return true;
    }

    return changed || (hit.kind != HitKind::None);
}

bool AppManagerSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    if (draggingScrollbar_) {
        draggingScrollbar_ = false;
        pressed_ = {};
        return true;
    }

    const HitResult hit = HitTest(x, y, bounds);
    const HitResult wasPressed = pressed_;
    pressed_ = {};

    if (modalOpen_) {
        if (hit.kind == HitKind::ModalCancel && wasPressed.kind == HitKind::ModalCancel) {
            modalOpen_ = false;
            hover_ = HitTest(x, y, bounds);
            return true;
        }
        if (hit.kind == HitKind::ModalBackdrop && wasPressed.kind == HitKind::ModalBackdrop) {
            modalOpen_ = false;
            hover_ = HitTest(x, y, bounds);
            return true;
        }
        if (hit.kind == HitKind::ModalConfirm && wasPressed.kind == HitKind::ModalConfirm) {
            const InstalledAppEntry target = pendingApp_;
            modalOpen_ = false;
            hover_ = HitTest(x, y, bounds);
            if (callbacks_.onUninstallApp) {
                callbacks_.onUninstallApp(target);
            }
            return true;
        }
        return true;
    }

    if (hit != wasPressed || hit.kind == HitKind::None) {
        return wasPressed.kind != HitKind::None;
    }

    switch (hit.kind) {
    case HitKind::SearchClear:
        if (!searchQuery_.empty()) {
            searchQuery_.clear();
            searchAllSelected_ = false;
            RebuildFilteredRows();
            scroll_.ResetToTop();
        }
        return true;

    case HitKind::BtnRefresh:
        if (!scanning_ && callbacks_.onRefresh) {
            callbacks_.onRefresh();
        }
        return true;

    case HitKind::SortBySize:
        if (!sortBySize_) {
            sortBySize_ = true;
            RebuildFilteredRows();
            scroll_.ResetToTop();
        }
        return true;

    case HitKind::SortByName:
        if (sortBySize_) {
            sortBySize_ = false;
            RebuildFilteredRows();
            scroll_.ResetToTop();
        }
        return true;

    case HitKind::RowFolder:
        if (hit.rowIndex >= 0 && hit.rowIndex < static_cast<int>(filteredRows_.size())) {
            const auto& row = filteredRows_[static_cast<size_t>(hit.rowIndex)];
            if (row.hasFolder && callbacks_.onOpenFolder) {
                callbacks_.onOpenFolder(apps_[row.appIndex]);
            }
        }
        return true;

    case HitKind::RowUninstall:
        if (!uninstalling_ && hit.rowIndex >= 0 && hit.rowIndex < static_cast<int>(filteredRows_.size())) {
            const auto& row = filteredRows_[static_cast<size_t>(hit.rowIndex)];
            pendingApp_ = apps_[row.appIndex];
            modalOpen_ = true;
            hover_ = {};
        }
        return true;

    default:
        return false;
    }
}

bool AppManagerSubView::OnMouseWheel(float delta, const D2D1_RECT_F& bounds) {
    if (modalOpen_) {
        return true;
    }
    ClampScroll(bounds);
    if (scroll_.MaxScroll() <= 0.5f) {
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

bool AppManagerSubView::OnChar(wchar_t ch) {
    if (modalOpen_ || !searchFocused_) {
        return false;
    }

    if (ch == L'\b') {
        if (searchAllSelected_) {
            searchQuery_.clear();
            searchAllSelected_ = false;
            RebuildFilteredRows();
            scroll_.ResetToTop();
            return true;
        }
        if (!searchQuery_.empty()) {
            searchQuery_.pop_back();
            RebuildFilteredRows();
            scroll_.ResetToTop();
            return true;
        }
        return false;
    }

    if (ch < 0x20 || ch == 0x7F) {
        return false;
    }

    if (searchAllSelected_) {
        searchQuery_.clear();
        searchAllSelected_ = false;
    }
    if (searchQuery_.size() < kMaxSearchChars) {
        searchQuery_.push_back(ch);
        RebuildFilteredRows();
        scroll_.ResetToTop();
        return true;
    }
    return false;
}

bool AppManagerSubView::OnKeyDown(WPARAM vk) {
    if (modalOpen_) {
        if (vk == VK_ESCAPE) {
            modalOpen_ = false;
            hover_ = {};
            pressed_ = {};
            return true;
        }
        return false;
    }

    if (!searchFocused_) {
        return false;
    }

    const bool ctrlDown = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (vk == VK_ESCAPE) {
        if (!searchQuery_.empty()) {
            searchQuery_.clear();
            searchAllSelected_ = false;
            RebuildFilteredRows();
            scroll_.ResetToTop();
        } else {
            searchFocused_ = false;
        }
        return true;
    }
    if (ctrlDown && (vk == 'A' || vk == 'a')) {
        if (!searchQuery_.empty()) {
            searchAllSelected_ = true;
            return true;
        }
    }
    if (ctrlDown && (vk == 'V' || vk == 'v')) {
        const std::wstring pasted = ReadClipboardTextShort(kMaxSearchChars);
        if (!pasted.empty()) {
            if (searchAllSelected_) {
                searchQuery_.clear();
                searchAllSelected_ = false;
            }
            const size_t avail = kMaxSearchChars - searchQuery_.size();
            if (avail > 0) {
                searchQuery_.append(pasted.substr(0, avail));
                RebuildFilteredRows();
                scroll_.ResetToTop();
                return true;
            }
        }
    }
    return false;
}

void AppManagerSubView::OnDeactivate() {
    hover_ = {};
    pressed_ = {};
    draggingScrollbar_ = false;
    searchFocused_ = false;
    searchAllSelected_ = false;
    modalOpen_ = false;
}

void AppManagerSubView::OnDiscardDeviceResources() noexcept {
    ClearIconBitmaps();
    ReleaseCachedResources();
}

bool AppManagerSubView::WantsHandCursor() const noexcept {
    if (draggingScrollbar_) {
        return true;
    }
    if (modalOpen_) {
        return hover_.kind == HitKind::ModalCancel || hover_.kind == HitKind::ModalConfirm;
    }
    switch (hover_.kind) {
    case HitKind::SearchClear:
    case HitKind::BtnRefresh:
    case HitKind::SortBySize:
    case HitKind::SortByName:
    case HitKind::RowFolder:
    case HitKind::RowUninstall:
    case HitKind::ScrollbarThumb:
        return true;
    default:
        return false;
    }
}

UiCursor AppManagerSubView::GetDesiredCursor() const noexcept {
    if (!modalOpen_ && hover_.kind == HitKind::SearchBox) {
        return UiCursor::IBeam;
    }
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

bool AppManagerSubView::HasFocusedSearch() const noexcept {
    return !modalOpen_ && searchFocused_;
}

bool AppManagerSubView::BlurFocusedSearch() noexcept {
    if (!searchFocused_) {
        return false;
    }
    searchFocused_ = false;
    searchAllSelected_ = false;
    return true;
}

bool AppManagerSubView::UpdateAnimation(float dtSeconds) {
    return scroll_.Update(dtSeconds);
}

bool AppManagerSubView::NeedsAnimation() const noexcept {
    return scroll_.IsAnimating();
}

} // namespace volt
