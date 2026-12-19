#include "views/StartupSubView.h"

#include "ui/IconRenderer.h"
#include "ui/Theme.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <string_view>

namespace volt {
namespace {

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

float EaseOutCubic(float t) noexcept {
    const float clamped = (std::clamp)(t, 0.0f, 1.0f);
    const float inv = 1.0f - clamped;
    return 1.0f - inv * inv * inv;
}

std::wstring ToLowerWide(std::wstring_view src) {
    std::wstring out;
    out.reserve(src.size());
    for (wchar_t ch : src) {
        out.push_back(static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch))));
    }
    return out;
}

const wchar_t* CompactSourceLabel(StartupSourceKind kind) noexcept {
    switch (kind) {
        case StartupSourceKind::RegistryHkcu:
            return L"Registry HKCU";
        case StartupSourceKind::RegistryHklm:
            return L"Registry HKLM";
        case StartupSourceKind::RegistryHklmWow64:
            return L"Registry HKLM";
        case StartupSourceKind::FolderUser:
        case StartupSourceKind::FolderCommon:
            return L"Thư mục Startup";
        default:
            return L"Khởi động";
    }
}

constexpr std::wstring_view kAutorunsDeepBadgeLabel = L"Autoruns Deep";

float GetCachedAutorunsDeepPillWidth(const UiResources& ui) noexcept {
    static IDWriteFactory* sLastDw = nullptr;
    static IDWriteTextFormat* sLastFmt = nullptr;
    static float sCachedW = 90.0f;

    if (ui.dw && ui.fontBadge && (ui.dw != sLastDw || ui.fontBadge != sLastFmt)) {
        const float w = draw::MeasureTextWidth(ui, kAutorunsDeepBadgeLabel, ui.fontBadge, 140.0f);
        sCachedW = (w > 14.0f) ? (w + 14.0f) : 90.0f;
        sLastDw = ui.dw;
        sLastFmt = ui.fontBadge;
    }
    return sCachedW;
}

std::wstring BuildDisplayPathLine(const StartupItemEntry& item) {
    const std::wstring& raw = !item.command.empty() ? item.command : item.exePath;
    if (raw.empty()) {
        return L"Không có đường dẫn thực thi";
    }
    // Trim leading/trailing whitespace and condense newlines/tabs cleanly
    std::wstring out;
    out.reserve(raw.size());
    for (wchar_t ch : raw) {
        if (ch == L'\r' || ch == L'\n' || ch == L'\t') {
            out.push_back(L' ');
        } else {
            out.push_back(ch);
        }
    }
    while (!out.empty() && std::iswspace(static_cast<wint_t>(out.front()))) {
        out.erase(out.begin());
    }
    while (!out.empty() && std::iswspace(static_cast<wint_t>(out.back()))) {
        out.pop_back();
    }
    return out.empty() ? L"Không có đường dẫn thực thi" : out;
}

} // namespace

StartupSubView::~StartupSubView() noexcept {
    OnDiscardDeviceResources();
}

void StartupSubView::SetCallbacks(StartupSubViewCallbacks cb) noexcept {
    callbacks_ = std::move(cb);
}

void StartupSubView::SetIconCache(IconBitmapCache* cache) noexcept {
    iconCache_ = cache;
    iconsNeedCommit_ = true;
}

void StartupSubView::ClearIconBitmaps() noexcept {
    if (iconCache_) {
        iconCache_->ClearBitmaps();
    }
    iconsNeedCommit_ = true;
}

void StartupSubView::SetItems(std::vector<StartupItemEntry> items) {
    items_ = std::move(items);
    iconsNeedCommit_ = true;
    headerLayoutsDirty_ = true;

    enabledCount_ = 0;
    disabledCount_ = 0;
    std::unordered_map<std::wstring, ToggleAnimState> nextAnims;
    nextAnims.reserve(items_.size());

    for (const auto& item : items_) {
        if (item.enabled) {
            ++enabledCount_;
        } else {
            ++disabledCount_;
        }

        const float desired = item.enabled ? 1.0f : 0.0f;
        auto it = toggleAnims_.find(item.id);
        if (it != toggleAnims_.end()) {
            ToggleAnimState st = it->second;
            if (std::fabs(st.targetT - desired) > 0.01f) {
                st.startT = st.currentT;
                st.targetT = desired;
                st.elapsedSec = 0.0f;
                st.animating = true;
            }
            nextAnims.emplace(item.id, st);
        } else {
            ToggleAnimState st{};
            st.currentT = desired;
            st.startT = desired;
            st.targetT = desired;
            st.elapsedSec = kToggleAnimDurSec;
            st.animating = false;
            nextAnims.emplace(item.id, st);
        }
    }
    toggleAnims_ = std::move(nextAnims);

    // If modal was open for an item that no longer exists, close it cleanly
    if (deleteModalOpen_) {
        const bool stillPresent = std::any_of(
            items_.begin(),
            items_.end(),
            [this](const StartupItemEntry& it) { return it.id == pendingDeleteItem_.id; });
        if (!stillPresent) {
            deleteModalOpen_ = false;
            pendingDeleteItem_ = {};
        }
    }

    RebuildFilteredIndices();
}

void StartupSubView::SetBusy(bool scanning) noexcept {
    busy_ = scanning;
}

void StartupSubView::ReleaseRowLayouts() noexcept {
    for (auto& row : filteredRows_) {
        SafeRelease(row.nameLayout);
        SafeRelease(row.pathLayout);
    }
    cachedRowTextWidth_ = -1.0f;
    rowLayoutsDirty_ = true;
}

void StartupSubView::ReleaseHeaderLayouts() noexcept {
    SafeRelease(headerTitleLayout_);
    SafeRelease(onPillLayout_);
    SafeRelease(offPillLayout_);
    SafeRelease(shieldTextLayout_);
    SafeRelease(srcHkcuLayout_);
    SafeRelease(srcHklmLayout_);
    SafeRelease(srcFolderLayout_);
    cachedHeaderTitleW_ = 0.0f;
    cachedOnPillW_ = 0.0f;
    cachedOffPillW_ = 0.0f;
    cachedSrcHkcuPillW_ = 0.0f;
    cachedSrcHklmPillW_ = 0.0f;
    cachedSrcFolderPillW_ = 0.0f;
    cachedShieldPillW_ = 0.0f;
    headerLayoutsDirty_ = true;
}

void StartupSubView::RebuildFilteredIndices() {
    ReleaseRowLayouts();
    filteredRows_.clear();
    filteredRows_.reserve(items_.size());

    const std::wstring needle = ToLowerWide(searchQuery_);
    for (size_t i = 0; i < items_.size(); ++i) {
        const auto& item = items_[i];
        const wchar_t* srcLabel = CompactSourceLabel(item.source);
        if (!needle.empty()) {
            const std::wstring nameLow = ToLowerWide(item.name);
            const std::wstring pathLow = ToLowerWide(item.exePath);
            const std::wstring cmdLow = ToLowerWide(item.command);
            const std::wstring srcLow = ToLowerWide(srcLabel);
            const bool matchDeep = item.isAutorunsDeep &&
                                   (std::wstring(L"autoruns deep").find(needle) != std::wstring::npos);
            if (!matchDeep &&
                nameLow.find(needle) == std::wstring::npos &&
                pathLow.find(needle) == std::wstring::npos &&
                cmdLow.find(needle) == std::wstring::npos &&
                srcLow.find(needle) == std::wstring::npos) {
                continue;
            }
        }
        CachedRow row{};
        row.itemIndex = i;
        row.isProtected = StartupManagerEngine::IsProtectedStartupItem(item);
        row.hasLocation = (!item.exePath.empty() || !item.shortcutFilePath.empty());
        row.srcLabel = srcLabel;
        row.pathLine = BuildDisplayPathLine(item);
        filteredRows_.push_back(std::move(row));
    }

    rowLayoutsDirty_ = true;

    if (hoveredFilteredRow_ >= static_cast<int>(filteredRows_.size())) {
        hoveredFilteredRow_ = -1;
        if (hoverKind_ == HoverKind::RowCard ||
            hoverKind_ == HoverKind::RowToggle ||
            hoverKind_ == HoverKind::RowOpenLoc ||
            hoverKind_ == HoverKind::RowDelete) {
            hoverKind_ = HoverKind::None;
        }
    }
}

void StartupSubView::EnsureHeaderLayouts(const UiResources& ui) noexcept {
    if (!ui.dw) {
        return;
    }
    if (!headerLayoutsDirty_ && headerTitleLayout_ && onPillLayout_ && offPillLayout_ &&
        shieldTextLayout_ && srcHkcuLayout_ && srcHklmLayout_ && srcFolderLayout_) {
        return;
    }

    ReleaseHeaderLayouts();

    auto makeMeasuredLayout = [&](std::wstring_view txt,
                                  IDWriteTextFormat* fmt,
                                  float maxW,
                                  float maxH,
                                  DWRITE_TEXT_ALIGNMENT hAlign,
                                  IDWriteTextLayout*& outLayout,
                                  float& outTextW) noexcept {
        if (!fmt || txt.empty()) {
            return;
        }
        if (SUCCEEDED(ui.dw->CreateTextLayout(
                txt.data(), static_cast<UINT32>(txt.size()), fmt, maxW, maxH, &outLayout)) && outLayout) {
            outLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            outLayout->SetTextAlignment(hAlign);
            outLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DWRITE_TEXT_METRICS m{};
            if (SUCCEEDED(outLayout->GetMetrics(&m))) {
                outTextW = std::ceil(m.widthIncludingTrailingWhitespace);
            }
        }
    };

    makeMeasuredLayout(L"Ứng dụng khởi động", ui.fontTitle, 320.0f, 34.0f,
                       DWRITE_TEXT_ALIGNMENT_LEADING, headerTitleLayout_, cachedHeaderTitleW_);
    draw::ApplyEllipsisTrimming(ui.dw, headerTitleLayout_);

    const std::wstring onText = L"Đang bật: " + std::to_wstring(enabledCount_);
    float onTextW = 0.0f;
    makeMeasuredLayout(onText, ui.fontBadge, 140.0f, 24.0f,
                       DWRITE_TEXT_ALIGNMENT_LEADING, onPillLayout_, onTextW);
    cachedOnPillW_ = onTextW + 26.0f;

    const std::wstring offText = L"Đã tắt: " + std::to_wstring(disabledCount_);
    float offTextW = 0.0f;
    makeMeasuredLayout(offText, ui.fontBadge, 140.0f, 24.0f,
                       DWRITE_TEXT_ALIGNMENT_CENTER, offPillLayout_, offTextW);
    cachedOffPillW_ = offTextW + 18.0f;
    if (offPillLayout_) {
        offPillLayout_->SetMaxWidth(cachedOffPillW_);
    }

    float shTextW = 0.0f;
    makeMeasuredLayout(L"Hệ thống", ui.fontBadge, 90.0f, 18.0f,
                       DWRITE_TEXT_ALIGNMENT_LEADING, shieldTextLayout_, shTextW);
    cachedShieldPillW_ = shTextW + 24.0f;

    float wHkcu = 0.0f;
    makeMeasuredLayout(L"Registry HKCU", ui.fontBadge, 140.0f, 18.0f,
                       DWRITE_TEXT_ALIGNMENT_CENTER, srcHkcuLayout_, wHkcu);
    cachedSrcHkcuPillW_ = wHkcu + 14.0f;
    if (srcHkcuLayout_) {
        srcHkcuLayout_->SetMaxWidth(cachedSrcHkcuPillW_);
    }

    float wHklm = 0.0f;
    makeMeasuredLayout(L"Registry HKLM", ui.fontBadge, 140.0f, 18.0f,
                       DWRITE_TEXT_ALIGNMENT_CENTER, srcHklmLayout_, wHklm);
    cachedSrcHklmPillW_ = wHklm + 14.0f;
    if (srcHklmLayout_) {
        srcHklmLayout_->SetMaxWidth(cachedSrcHklmPillW_);
    }

    float wFolder = 0.0f;
    makeMeasuredLayout(L"Thư mục Startup", ui.fontBadge, 140.0f, 18.0f,
                       DWRITE_TEXT_ALIGNMENT_CENTER, srcFolderLayout_, wFolder);
    cachedSrcFolderPillW_ = wFolder + 14.0f;
    if (srcFolderLayout_) {
        srcFolderLayout_->SetMaxWidth(cachedSrcFolderPillW_);
    }

    headerLayoutsDirty_ = false;
}

void StartupSubView::EnsureRowLayouts(const UiResources& ui, float textAvailWidth) noexcept {
    if (!ui.dw) {
        return;
    }
    const float clampedW = (std::max)(40.0f, textAvailWidth);
    if (!rowLayoutsDirty_ && std::fabs(clampedW - cachedRowTextWidth_) <= 0.5f) {
        return;
    }

    DWRITE_TRIMMING trim{};
    trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;

    for (auto& row : filteredRows_) {
        SafeRelease(row.nameLayout);
        SafeRelease(row.pathLayout);

        const auto& item = items_[row.itemIndex];
        float srcW = cachedSrcFolderPillW_;
        if (item.source == StartupSourceKind::RegistryHkcu) {
            srcW = cachedSrcHkcuPillW_;
        } else if (item.source == StartupSourceKind::RegistryHklm ||
                   item.source == StartupSourceKind::RegistryHklmWow64) {
            srcW = cachedSrcHklmPillW_;
        }
        row.srcPillW = (srcW > 14.0f) ? srcW : 94.0f;
        const float deepPillW = item.isAutorunsDeep ? GetCachedAutorunsDeepPillWidth(ui) : 0.0f;
        row.shieldPillW = row.isProtected ? ((cachedShieldPillW_ > 24.0f) ? cachedShieldPillW_ : 74.0f) : 0.0f;

        const float pillsTotalW =
            row.srcPillW +
            (item.isAutorunsDeep ? (6.0f + deepPillW) : 0.0f) +
            (row.isProtected ? (6.0f + row.shieldPillW) : 0.0f);
        row.showPills = (clampedW > pillsTotalW + 100.0f);
        const float maxTitleW = row.showPills
            ? (std::max)(80.0f, clampedW - pillsTotalW - 8.0f)
            : clampedW;

        if (ui.fontCardTitle && !item.name.empty()) {
            if (SUCCEEDED(ui.dw->CreateTextLayout(
                    item.name.data(), static_cast<UINT32>(item.name.size()),
                    ui.fontCardTitle, maxTitleW, 21.0f, &row.nameLayout)) && row.nameLayout) {
                row.nameLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                row.nameLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                row.nameLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                if (!draw::ApplyEllipsisTrimming(ui.dw, row.nameLayout)) {
                    row.nameLayout->SetTrimming(&trim, cachedEllipsisSign_);
                }
                DWRITE_TEXT_METRICS m{};
                if (SUCCEEDED(row.nameLayout->GetMetrics(&m))) {
                    row.actualTitleW = (std::min)(maxTitleW, std::ceil(m.widthIncludingTrailingWhitespace));
                } else {
                    row.actualTitleW = maxTitleW;
                }
            }
        }

        if (ui.fontBadge && !row.pathLine.empty()) {
            if (SUCCEEDED(ui.dw->CreateTextLayout(
                    row.pathLine.data(), static_cast<UINT32>(row.pathLine.size()),
                    ui.fontBadge, clampedW, 20.0f, &row.pathLayout)) && row.pathLayout) {
                row.pathLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                row.pathLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                row.pathLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                if (!draw::ApplyEllipsisTrimming(ui.dw, row.pathLayout)) {
                    row.pathLayout->SetTrimming(&trim, cachedEllipsisSign_);
                }
            }
        }
    }

    cachedRowTextWidth_ = clampedW;
    rowLayoutsDirty_ = false;
}

StartupSubView::LayoutMetrics StartupSubView::ComputeLayout(const D2D1_RECT_F& contentBounds) const noexcept {
    LayoutMetrics lm{};
    lm.headerRect = D2D1::RectF(
        contentBounds.left,
        contentBounds.top,
        contentBounds.right,
        (std::min)(contentBounds.bottom, contentBounds.top + kHeaderHeight)
    );

    const float boundsW = (std::max)(320.0f, contentBounds.right - contentBounds.left);
    const float row1Top = contentBounds.top + 4.0f;
    constexpr float kCtrlH = 34.0f;
    constexpr float kRefreshW = 98.0f;
    const float searchW = (std::clamp)(boundsW * 0.26f, 180.0f, 268.0f);
    constexpr float kCtrlGap = 10.0f;

    lm.refreshBtnRect = D2D1::RectF(
        contentBounds.right - kRefreshW,
        row1Top,
        contentBounds.right,
        row1Top + kCtrlH
    );

    const float searchRight = lm.refreshBtnRect.left - kCtrlGap;
    const float searchLeft = (std::max)(contentBounds.left + 220.0f, searchRight - searchW);
    lm.searchRect = D2D1::RectF(searchLeft, row1Top, (std::max)(searchLeft + 90.0f, searchRight), row1Top + kCtrlH);

    lm.searchClearRect = D2D1::RectF(
        lm.searchRect.right - 26.0f,
        lm.searchRect.top + 7.0f,
        lm.searchRect.right - 6.0f,
        lm.searchRect.bottom - 7.0f
    );

    lm.viewportRect = D2D1::RectF(
        contentBounds.left,
        lm.headerRect.bottom,
        contentBounds.right,
        contentBounds.bottom
    );

    const float viewH = (std::max)(1.0f, lm.viewportRect.bottom - lm.viewportRect.top);
    const size_t n = filteredRows_.size();
    if (n > 0) {
        lm.contentHeight = kListTopPad +
                           static_cast<float>(n) * kRowHeight +
                           static_cast<float>(n - 1) * kRowGap +
                           kListBottomPad;
    } else {
        lm.contentHeight = 0.0f;
    }

    lm.maxScroll = (std::max)(0.0f, lm.contentHeight - viewH);
    lm.hasScrollbar = (lm.maxScroll > 0.5f);

    lm.cardLeft = lm.viewportRect.left;
    lm.cardRight = lm.viewportRect.right - (lm.hasScrollbar ? kScrollbarHitW : 0.0f);

    if (lm.hasScrollbar) {
        const float trackTop = lm.viewportRect.top + 4.0f;
        const float trackBot = lm.viewportRect.bottom - 8.0f;
        const float trackH = (std::max)(24.0f, trackBot - trackTop);
        lm.scrollTrackRect = D2D1::RectF(
            lm.viewportRect.right - kScrollbarHitW,
            trackTop,
            lm.viewportRect.right,
            trackBot
        );

        const float ratio = (std::clamp)(viewH / (std::max)(viewH, lm.contentHeight), 0.12f, 1.0f);
        const float thumbH = (std::max)(30.0f, trackH * ratio);
        const float travel = (std::max)(0.0f, trackH - thumbH);
        const float scrollFrac = (lm.maxScroll > 0.01f)
            ? (std::clamp)(scroll_.CurrentY() / lm.maxScroll, 0.0f, 1.0f)
            : 0.0f;
        const float thumbTop = trackTop + travel * scrollFrac;
        lm.scrollThumbRect = D2D1::RectF(
            lm.scrollTrackRect.left,
            thumbTop,
            lm.scrollTrackRect.right,
            thumbTop + thumbH
        );
    }

    return lm;
}

StartupSubView::RowButtonRects StartupSubView::ComputeRowRects(
    const LayoutMetrics& lm,
    size_t filteredPos) const noexcept {
    RowButtonRects r{};
    const float y = lm.viewportRect.top + kListTopPad +
                    static_cast<float>(filteredPos) * (kRowHeight + kRowGap) -
                    scroll_.CurrentY();
    r.cardRect = D2D1::RectF(lm.cardLeft, y, lm.cardRight, y + kRowHeight);

    const float cy = (r.cardRect.top + r.cardRect.bottom) * 0.5f;
    r.iconBoxRect = D2D1::RectF(
        r.cardRect.left + 14.0f,
        cy - 17.0f,
        r.cardRect.left + 48.0f,
        cy + 17.0f
    );

    constexpr float kIconBtnSz = 30.0f;
    constexpr float kBtnGap = 6.0f;
    constexpr float kToggleW = 42.0f;
    constexpr float kToggleH = 22.0f;

    const float delRight = r.cardRect.right - 12.0f;
    r.deleteRect = D2D1::RectF(
        delRight - kIconBtnSz,
        cy - kIconBtnSz * 0.5f,
        delRight,
        cy + kIconBtnSz * 0.5f
    );

    const float openRight = r.deleteRect.left - kBtnGap;
    r.openLocRect = D2D1::RectF(
        openRight - kIconBtnSz,
        cy - kIconBtnSz * 0.5f,
        openRight,
        cy + kIconBtnSz * 0.5f
    );

    const float togRight = r.openLocRect.left - 12.0f;
    r.toggleRect = D2D1::RectF(
        togRight - kToggleW,
        cy - kToggleH * 0.5f,
        togRight,
        cy + kToggleH * 0.5f
    );

    return r;
}

StartupSubView::ModalRects StartupSubView::ComputeModalRects(const D2D1_RECT_F& contentBounds) const noexcept {
    ModalRects m{};
    const float availW = (std::max)(300.0f, contentBounds.right - contentBounds.left - 32.0f);
    const float availH = (std::max)(176.0f, contentBounds.bottom - contentBounds.top - 24.0f);
    const float modalW = (std::min)(446.0f, availW);
    const float modalH = (std::min)(220.0f, availH);

    const float cx = (contentBounds.left + contentBounds.right) * 0.5f;
    const float cy = (contentBounds.top + contentBounds.bottom) * 0.5f;
    m.cardRect = D2D1::RectF(
        cx - modalW * 0.5f,
        cy - modalH * 0.5f,
        cx + modalW * 0.5f,
        cy + modalH * 0.5f
    );

    constexpr float kBtnH = 34.0f;
    const float btnBot = m.cardRect.bottom - 18.0f;
    const float btnTop = btnBot - kBtnH;

    constexpr float kConfirmW = 158.0f;
    constexpr float kCancelW = 86.0f;
    m.confirmRect = D2D1::RectF(
        m.cardRect.right - 20.0f - kConfirmW,
        btnTop,
        m.cardRect.right - 20.0f,
        btnBot
    );
    m.cancelRect = D2D1::RectF(
        m.confirmRect.left - 10.0f - kCancelW,
        btnTop,
        m.confirmRect.left - 10.0f,
        btnBot
    );

    return m;
}

void StartupSubView::EnsureCachedResources(const UiResources& ui) noexcept {
    if (ui.rt && ui.rt != cachedRt_) {
        cachedRt_ = ui.rt;
        iconsNeedCommit_ = true;
    }

    ID2D1Factory* factory = ui.factory;
    if (factory && factory != cachedFactory_) {
        SafeRelease(cachedRoundStroke_);
        cachedFactory_ = factory;
        const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND
        );
        (void)factory->CreateStrokeStyle(props, nullptr, 0, &cachedRoundStroke_);
    }

    if (ui.dw && ui.fontBody && ui.dw != cachedDw_) {
        ReleaseRowLayouts();
        ReleaseHeaderLayouts();
        SafeRelease(cachedEllipsisSign_);
        cachedDw_ = ui.dw;
        (void)ui.dw->CreateEllipsisTrimmingSign(ui.fontBody, &cachedEllipsisSign_);
    }
}

void StartupSubView::OnDiscardDeviceResources() noexcept {
    ClearIconBitmaps();
    ReleaseRowLayouts();
    ReleaseHeaderLayouts();
    SafeRelease(cachedRoundStroke_);
    SafeRelease(cachedEllipsisSign_);
    cachedFactory_ = nullptr;
    cachedRt_ = nullptr;
    cachedDw_ = nullptr;
    iconsNeedCommit_ = true;
}

void StartupSubView::DrawTextEllipsis(
    const UiResources& ui,
    std::wstring_view text,
    IDWriteTextFormat* format,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color,
    DWRITE_TEXT_ALIGNMENT hAlign,
    DWRITE_PARAGRAPH_ALIGNMENT vAlign) const noexcept {
    draw::DrawTextEllipsis(ui, text, format, rect, color, hAlign, vAlign, false);
}

void StartupSubView::DrawTechBrackets(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) const noexcept {
    constexpr float kInset = 9.0f;
    constexpr float kLen = 10.0f;
    constexpr float kStroke = 1.2f;
    const float l = rect.left + kInset;
    const float t = rect.top + kInset;
    const float r = rect.right - kInset;
    const float b = rect.bottom - kInset;

    // Top-left
    draw::DrawLine(ui, l, t, l + kLen, t, color, kStroke);
    draw::DrawLine(ui, l, t, l, t + kLen, color, kStroke);
    // Top-right
    draw::DrawLine(ui, r - kLen, t, r, t, color, kStroke);
    draw::DrawLine(ui, r, t, r, t + kLen, color, kStroke);
    // Bottom-left
    draw::DrawLine(ui, l, b, l + kLen, b, color, kStroke);
    draw::DrawLine(ui, l, b - kLen, l, b, color, kStroke);
    // Bottom-right
    draw::DrawLine(ui, r - kLen, b, r, b, color, kStroke);
    draw::DrawLine(ui, r, b - kLen, r, b, color, kStroke);
}

void StartupSubView::DrawRefreshIcon(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) const noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float r = (std::min)(rect.right - rect.left, rect.bottom - rect.top) * 0.36f;

    ui.brush->SetColor(eff);
    // Draw a crisp circular arrow using 12-segment open loop (290 deg) + arrowhead
    constexpr int kSegs = 12;
    constexpr float kStartAng = -0.55f;
    constexpr float kSweep = 5.05f;
    D2D1_POINT_2F prev = D2D1::Point2F(cx + std::cos(kStartAng) * r, cy + std::sin(kStartAng) * r);
    for (int i = 1; i <= kSegs; ++i) {
        const float ang = kStartAng + kSweep * (static_cast<float>(i) / static_cast<float>(kSegs));
        const D2D1_POINT_2F cur = D2D1::Point2F(cx + std::cos(ang) * r, cy + std::sin(ang) * r);
        ui.rt->DrawLine(prev, cur, ui.brush, 1.45f, cachedRoundStroke_);
        prev = cur;
    }
    // Arrowhead near top-right start
    const D2D1_POINT_2F tip = D2D1::Point2F(cx + std::cos(kStartAng) * r, cy + std::sin(kStartAng) * r);
    ui.rt->DrawLine(tip, D2D1::Point2F(tip.x - 3.4f, tip.y - 0.6f), ui.brush, 1.45f, cachedRoundStroke_);
    ui.rt->DrawLine(tip, D2D1::Point2F(tip.x - 0.5f, tip.y - 3.5f), ui.brush, 1.45f, cachedRoundStroke_);
}

void StartupSubView::DrawFolderIcon(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) const noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float l = cx - 6.5f;
    const float r = cx + 6.5f;
    const float t = cy - 5.0f;
    const float b = cy + 5.2f;

    ui.brush->SetColor(eff);
    // Folder body with top-left tab
    ui.rt->DrawLine(D2D1::Point2F(l, t + 1.2f), D2D1::Point2F(l + 4.4f, t + 1.2f), ui.brush, 1.4f, cachedRoundStroke_);
    ui.rt->DrawLine(D2D1::Point2F(l + 4.4f, t + 1.2f), D2D1::Point2F(l + 6.0f, t + 2.8f), ui.brush, 1.4f, cachedRoundStroke_);
    ui.rt->DrawLine(D2D1::Point2F(l + 6.0f, t + 2.8f), D2D1::Point2F(r, t + 2.8f), ui.brush, 1.4f, cachedRoundStroke_);
    ui.rt->DrawLine(D2D1::Point2F(r, t + 2.8f), D2D1::Point2F(r, b), ui.brush, 1.4f, cachedRoundStroke_);
    ui.rt->DrawLine(D2D1::Point2F(r, b), D2D1::Point2F(l, b), ui.brush, 1.4f, cachedRoundStroke_);
    ui.rt->DrawLine(D2D1::Point2F(l, b), D2D1::Point2F(l, t + 1.2f), ui.brush, 1.4f, cachedRoundStroke_);
}

void StartupSubView::DrawTrashIcon(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) const noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }
    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;

    ui.brush->SetColor(eff);
    // Lid bar + small top handle
    ui.rt->DrawLine(D2D1::Point2F(cx - 5.5f, cy - 3.6f), D2D1::Point2F(cx + 5.5f, cy - 3.6f), ui.brush, 1.4f, cachedRoundStroke_);
    ui.rt->DrawLine(D2D1::Point2F(cx - 2.0f, cy - 5.6f), D2D1::Point2F(cx + 2.0f, cy - 5.6f), ui.brush, 1.4f, cachedRoundStroke_);
    ui.rt->DrawLine(D2D1::Point2F(cx - 2.0f, cy - 5.6f), D2D1::Point2F(cx - 2.0f, cy - 3.6f), ui.brush, 1.4f, cachedRoundStroke_);
    ui.rt->DrawLine(D2D1::Point2F(cx + 2.0f, cy - 5.6f), D2D1::Point2F(cx + 2.0f, cy - 3.6f), ui.brush, 1.4f, cachedRoundStroke_);

    // Tapered bin walls + bottom
    ui.rt->DrawLine(D2D1::Point2F(cx - 4.4f, cy - 3.6f), D2D1::Point2F(cx - 3.7f, cy + 5.6f), ui.brush, 1.4f, cachedRoundStroke_);
    ui.rt->DrawLine(D2D1::Point2F(cx + 4.4f, cy - 3.6f), D2D1::Point2F(cx + 3.7f, cy + 5.6f), ui.brush, 1.4f, cachedRoundStroke_);
    ui.rt->DrawLine(D2D1::Point2F(cx - 3.7f, cy + 5.6f), D2D1::Point2F(cx + 3.7f, cy + 5.6f), ui.brush, 1.4f, cachedRoundStroke_);

    // Two subtle vertical interior slats
    ui.rt->DrawLine(D2D1::Point2F(cx - 1.5f, cy - 1.2f), D2D1::Point2F(cx - 1.3f, cy + 3.4f), ui.brush, 1.25f, cachedRoundStroke_);
    ui.rt->DrawLine(D2D1::Point2F(cx + 1.5f, cy - 1.2f), D2D1::Point2F(cx + 1.3f, cy + 3.4f), ui.brush, 1.25f, cachedRoundStroke_);
}

void StartupSubView::DrawFallbackAppIcon(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) const noexcept {
    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    const D2D1_RECT_F winBox = D2D1::RectF(cx - 7.0f, cy - 6.0f, cx + 7.0f, cy + 6.0f);
    draw::DrawRoundRect(ui, winBox, 2.8f, color, 1.45f);
    draw::DrawLine(ui, winBox.left + 1.0f, winBox.top + 3.8f, winBox.right - 1.0f, winBox.top + 3.8f, color, 1.25f);
    draw::FillCircle(ui, winBox.left + 3.5f, winBox.top + 2.0f, 0.8f, color);
    draw::FillCircle(ui, winBox.left + 6.0f, winBox.top + 2.0f, 0.8f, color);
}

void StartupSubView::DrawAnimatedToggle(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    float t,
    bool hovered,
    bool enabled) const noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float k = (std::clamp)(t, 0.0f, 1.0f);
    const float h = rect.bottom - rect.top;
    const float radius = h * 0.5f;

    const D2D1_COLOR_F onBg = hovered ? Theme::ACCENT_HOVER : Theme::ACCENT_PRIMARY;
    const D2D1_COLOR_F offBg = Theme::TOGGLE_OFF_BG;
    const D2D1_COLOR_F offBorder = hovered ? Theme::BORDER_ACTIVE : Theme::TOGGLE_OFF_BORDER;

    D2D1_COLOR_F trackBg = Theme::LerpColor(offBg, onBg, k);
    D2D1_COLOR_F trackBorder = Theme::LerpColor(offBorder, onBg, k);
    if (!enabled) {
        trackBg = Theme::WithAlpha(trackBg, 0.55f);
        trackBorder = Theme::WithAlpha(trackBorder, 0.55f);
    }

    draw::FillRoundRect(ui, rect, radius, trackBg);
    draw::DrawRoundRect(ui, rect, radius, trackBorder, 1.0f);

    const float thumbR = (std::max)(2.0f, (h - 6.0f) * 0.5f);
    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float leftCx = rect.left + radius;
    const float rightCx = rect.right - radius;
    const float cx = leftCx + (rightCx - leftCx) * k;

    draw::FillCircle(ui, cx, cy, thumbR, Theme::TEXT_ON_ACCENT);
    if (k < 0.5f) {
        draw::DrawCircle(ui, cx, cy, thumbR, Theme::WithAlpha(Theme::BORDER_DEFAULT, 1.0f - k * 2.0f), 1.0f);
    }
}

float StartupSubView::GetToggleProgress(const StartupItemEntry& item) const noexcept {
    auto it = toggleAnims_.find(item.id);
    if (it != toggleAnims_.end()) {
        return it->second.currentT;
    }
    return item.enabled ? 1.0f : 0.0f;
}

void StartupSubView::StartToggleAnim(const std::wstring& id, bool targetEnabled) {
    const float target = targetEnabled ? 1.0f : 0.0f;
    auto& st = toggleAnims_[id];
    st.startT = st.currentT;
    st.targetT = target;
    st.elapsedSec = 0.0f;
    st.animating = (std::fabs(st.currentT - target) > 0.005f);
}

void StartupSubView::DrawHeader(const UiResources& ui, const LayoutMetrics& lm) const {
    const float row1Top = lm.headerRect.top + 4.0f;
    const float row1Bot = row1Top + 34.0f;

    // Title (pre-cached IDWriteTextLayout)
    const float titleW = (cachedHeaderTitleW_ > 0.0f) ? cachedHeaderTitleW_ : 196.0f;
    const D2D1_RECT_F titleRect = D2D1::RectF(
        lm.headerRect.left,
        row1Top,
        (std::min)(lm.searchRect.left - 12.0f, lm.headerRect.left + titleW + 4.0f),
        row1Bot
    );
    if (headerTitleLayout_) {
        ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::HEADER_TITLE_DEEP));
        ui.rt->DrawTextLayout(D2D1::Point2F(titleRect.left, titleRect.top), headerTitleLayout_, ui.brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    // Stat pills: "Đang bật: X" (emerald) & "Đã tắt: Y" (neutral) — pre-cached layouts!
    float pillX = titleRect.right + 10.0f;
    const float pillCy = (row1Top + row1Bot) * 0.5f;
    constexpr float kPillH = 24.0f;
    const float maxPillRight = lm.searchRect.left - 12.0f;

    const float onPillW = (cachedOnPillW_ > 0.0f) ? cachedOnPillW_ : 88.0f;
    if (pillX + onPillW <= maxPillRight) {
        const D2D1_RECT_F onPill = D2D1::RectF(pillX, pillCy - kPillH * 0.5f, pillX + onPillW, pillCy + kPillH * 0.5f);
        draw::FillRoundRect(ui, onPill, 12.0f, Theme::STATUS_OK_BG);
        draw::DrawRoundRect(ui, onPill, 12.0f, Theme::BTN_OK_BORDER, 1.0f);
        draw::FillCircle(ui, onPill.left + 10.0f, pillCy, 3.0f, Theme::STATUS_OK);
        if (onPillLayout_) {
            ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::STATUS_OK));
            ui.rt->DrawTextLayout(D2D1::Point2F(onPill.left + 17.0f, onPill.top), onPillLayout_, ui.brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
        pillX = onPill.right + 8.0f;
    }

    const float offPillW = (cachedOffPillW_ > 0.0f) ? cachedOffPillW_ : 74.0f;
    if (pillX + offPillW <= maxPillRight) {
        const D2D1_RECT_F offPill = D2D1::RectF(pillX, pillCy - kPillH * 0.5f, pillX + offPillW, pillCy + kPillH * 0.5f);
        draw::FillRoundRect(ui, offPill, 12.0f, Theme::BADGE_DISABLED_BG);
        draw::DrawRoundRect(ui, offPill, 12.0f, Theme::BORDER_DEFAULT, 1.0f);
        if (offPillLayout_) {
            ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::BADGE_DISABLED_TEXT));
            ui.rt->DrawTextLayout(D2D1::Point2F(offPill.left, offPill.top), offPillLayout_, ui.brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    }

    // Search input box
    const bool searchHover = (!deleteModalOpen_ && (hoverKind_ == HoverKind::SearchBox || hoverKind_ == HoverKind::SearchClear));
    const D2D1_COLOR_F searchBorder = searchFocused_
        ? Theme::ACCENT_PRIMARY
        : (searchHover ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);
    draw::FillRoundRect(ui, lm.searchRect, 9.0f, Theme::BG_CARD);
    draw::DrawRoundRect(ui, lm.searchRect, 9.0f, searchBorder, searchFocused_ ? 1.4f : 1.0f);

    const D2D1_RECT_F glassRect = D2D1::RectF(
        lm.searchRect.left + 9.0f,
        lm.searchRect.top + 10.0f,
        lm.searchRect.left + 23.0f,
        lm.searchRect.bottom - 10.0f
    );
    icons::DrawSearchGlass(ui, glassRect, searchFocused_ ? Theme::ACCENT_PRIMARY : Theme::TEXT_MUTED);

    const float textRight = searchQuery_.empty() ? (lm.searchRect.right - 10.0f) : (lm.searchClearRect.left - 4.0f);
    const D2D1_RECT_F searchTextRect = D2D1::RectF(
        lm.searchRect.left + 28.0f,
        lm.searchRect.top + 2.0f,
        (std::max)(lm.searchRect.left + 32.0f, textRight),
        lm.searchRect.bottom - 2.0f
    );

    if (searchQuery_.empty()) {
        DrawTextEllipsis(
            ui,
            L"Tìm mục khởi động...",
            ui.fontSmall,
            searchTextRect,
            Theme::TEXT_MUTED
        );
    } else {
        const float qW = draw::MeasureTextWidth(ui, searchQuery_, ui.fontSmall, searchTextRect.right - searchTextRect.left);
        if (searchFocused_ && searchSelectAll_) {
            const D2D1_RECT_F selBg = D2D1::RectF(
                searchTextRect.left - 1.0f,
                lm.searchRect.top + 7.0f,
                (std::min)(searchTextRect.right, searchTextRect.left + qW + 2.0f),
                lm.searchRect.bottom - 7.0f
            );
            draw::FillRoundRect(ui, selBg, 3.0f, Theme::ACCENT_SOFT_BG);
        }
        DrawTextEllipsis(ui, searchQuery_, ui.fontSmall, searchTextRect, Theme::TEXT_PRIMARY);
    }

    // Static crisp caret when focused (ZERO blink timer -> 0.0% CPU idle)
    if (searchFocused_ && !searchSelectAll_) {
        const float qW = searchQuery_.empty()
            ? 0.0f
            : draw::MeasureTextWidth(ui, searchQuery_, ui.fontSmall, searchTextRect.right - searchTextRect.left);
        const float caretX = (std::min)(searchTextRect.right - 1.0f, searchTextRect.left + qW + 1.0f);
        draw::DrawLine(
            ui,
            caretX,
            lm.searchRect.top + 8.0f,
            caretX,
            lm.searchRect.bottom - 8.0f,
            Theme::ACCENT_PRIMARY,
            1.4f
        );
    }

    // Clear "×" button inside search box
    if (!searchQuery_.empty()) {
        const bool clrHover = (!deleteModalOpen_ && hoverKind_ == HoverKind::SearchClear);
        if (clrHover) {
            draw::FillCircle(
                ui,
                (lm.searchClearRect.left + lm.searchClearRect.right) * 0.5f,
                (lm.searchClearRect.top + lm.searchClearRect.bottom) * 0.5f,
                9.0f,
                Theme::BG_SURFACE_HOVER
            );
        }
        const float cx = (lm.searchClearRect.left + lm.searchClearRect.right) * 0.5f;
        const float cy = (lm.searchClearRect.top + lm.searchClearRect.bottom) * 0.5f;
        const D2D1_COLOR_F xCol = clrHover ? Theme::TEXT_PRIMARY : Theme::TEXT_MUTED;
        draw::DrawLine(ui, cx - 3.5f, cy - 3.5f, cx + 3.5f, cy + 3.5f, xCol, 1.4f);
        draw::DrawLine(ui, cx + 3.5f, cy - 3.5f, cx - 3.5f, cy + 3.5f, xCol, 1.4f);
    }

    // Refresh button
    const bool refHover = (!deleteModalOpen_ && !busy_ && hoverKind_ == HoverKind::RefreshBtn);
    const D2D1_COLOR_F refBg = busy_
        ? Theme::BG_SURFACE_SUBTLE
        : (refreshPressed_ ? Theme::ACCENT_SOFT_BG : (refHover ? Theme::BTN_SEC_HOVER_BG : Theme::BTN_SEC_BG));
    const D2D1_COLOR_F refBorder = (refHover || refreshPressed_) ? Theme::BORDER_ACTIVE : Theme::BTN_SEC_BORDER;
    const D2D1_COLOR_F refText = busy_ ? Theme::TEXT_MUTED : Theme::BTN_SEC_TEXT;

    draw::FillRoundRect(ui, lm.refreshBtnRect, 9.0f, refBg);
    draw::DrawRoundRect(ui, lm.refreshBtnRect, 9.0f, refBorder, 1.0f);

    const D2D1_RECT_F refIconRect = D2D1::RectF(
        lm.refreshBtnRect.left + 10.0f,
        lm.refreshBtnRect.top + 9.0f,
        lm.refreshBtnRect.left + 26.0f,
        lm.refreshBtnRect.bottom - 9.0f
    );
    DrawRefreshIcon(ui, refIconRect, refText);
    draw::DrawTextClipped(
        ui,
        busy_ ? L"Đang quét" : L"Làm mới",
        ui.fontSmall,
        D2D1::RectF(lm.refreshBtnRect.left + 26.0f, lm.refreshBtnRect.top, lm.refreshBtnRect.right - 6.0f, lm.refreshBtnRect.bottom),
        refText,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // Subtitle
    draw::DrawTextEllipsis(
        ui,
        L"Đồng bộ trực tiếp với Task Manager — tắt an toàn không làm mất mục gốc.",
        ui.fontSmall,
        D2D1::RectF(lm.headerRect.left, row1Bot + 5.0f, lm.headerRect.right, row1Bot + 27.0f),
        Theme::HEADER_SUBTITLE,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // Subtle header divider
    draw::DrawLine(
        ui,
        lm.headerRect.left,
        lm.headerRect.bottom - 7.0f,
        lm.headerRect.right,
        lm.headerRect.bottom - 7.0f,
        Theme::SUBTAB_DIVIDER,
        1.0f
    );
}

void StartupSubView::DrawStartupRow(
    const UiResources& ui,
    const LayoutMetrics& lm,
    size_t filteredPos,
    const CachedRow& row,
    const StartupItemEntry& item) const {
    RowButtonRects r = ComputeRowRects(lm, filteredPos);
    const float dy = scroll_.CurrentY() - scroll_.SnappedY(ui.dpiScale);
    if (std::fabs(dy) > 0.0001f) {
        auto shiftY = [dy](D2D1_RECT_F& rect) noexcept {
            rect.top += dy;
            rect.bottom += dy;
        };
        shiftY(r.cardRect);
        shiftY(r.iconBoxRect);
        shiftY(r.toggleRect);
        shiftY(r.openLocRect);
        shiftY(r.deleteRect);
    }
    const D2D1_DRAW_TEXT_OPTIONS textOpts = ui.isScrolling
        ? D2D1_DRAW_TEXT_OPTIONS_CLIP
        : (D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
    auto snapPt = [&](float x, float y) noexcept -> D2D1_POINT_2F {
        return ui.isScrolling
            ? D2D1::Point2F(draw::SnapDip(ui, x), draw::SnapDip(ui, y))
            : D2D1::Point2F(x, y);
    };
    const bool rowHovered = (!deleteModalOpen_ && hoveredFilteredRow_ == static_cast<int>(filteredPos));
    const float toggleT = GetToggleProgress(item);

    // Card surface (Ice-White + subtle sky-blue tint on hover)
    const D2D1_COLOR_F cardBg = rowHovered ? Theme::ROW_HOVER : Theme::BG_CARD;
    const D2D1_COLOR_F cardBorder = rowHovered
        ? Theme::CARD_HOVER_BORDER
        : (item.enabled ? Theme::BORDER_DEFAULT : Theme::CARD_OFF_BORDER);
    draw::FillRoundRect(ui, r.cardRect, 12.0f, cardBg);
    draw::DrawRoundRect(ui, r.cardRect, 12.0f, cardBorder, 1.0f);

    // Left 3px rounded vertical blue active indicator bar (fades smoothly with toggleT)
    if (toggleT > 0.02f) {
        const D2D1_RECT_F barRect = D2D1::RectF(
            r.cardRect.left + 1.5f,
            r.cardRect.top + 11.0f,
            r.cardRect.left + 4.5f,
            r.cardRect.bottom - 11.0f
        );
        draw::FillRoundRect(ui, barRect, 1.5f, Theme::WithAlpha(Theme::VERTICAL_BAR_ACTIVE, toggleT));
    }

    // Real App Logo Container (34x34, r=9px) — O(1) RAM-committed bitmap lookup ONLY (ZERO disk I/O!)
    draw::FillRoundRect(ui, r.iconBoxRect, 9.0f, Theme::BG_CARD_TINT);
    draw::DrawRoundRect(ui, r.iconBoxRect, 9.0f, Theme::ICON_BOX_BORDER, 1.0f);

    ID2D1Bitmap* iconBmp = iconCache_ ? iconCache_->GetCachedBitmapOnly(item.id) : nullptr;
    if (iconBmp) {
        const float cx = (r.iconBoxRect.left + r.iconBoxRect.right) * 0.5f;
        const float cy = (r.iconBoxRect.top + r.iconBoxRect.bottom) * 0.5f;
        const D2D1_RECT_F dst = D2D1::RectF(cx - 14.0f, cy - 14.0f, cx + 14.0f, cy + 14.0f);
        const float opacity = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f) * (item.enabled ? 1.0f : 0.72f);
        ui.rt->DrawBitmap(iconBmp, dst, opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    } else {
        DrawFallbackAppIcon(
            ui,
            r.iconBoxRect,
            item.enabled ? Theme::ICON_STROKE : Theme::TEXT_MUTED
        );
    }

    // Middle text zone — 100% pre-cached IDWriteTextLayout* (ZERO CreateTextLayout / MeasureTextWidth per frame!)
    const float textLeft = r.iconBoxRect.right + 12.0f;
    const float textRight = r.toggleRect.left - 14.0f;
    if (textRight > textLeft + 40.0f) {
        const float topRowTop = r.cardRect.top + 10.0f;
        const float topRowBot = r.cardRect.top + 31.0f;
        const float topRowCy = (topRowTop + topRowBot) * 0.5f;

        if (row.nameLayout) {
            ui.brush->SetColor(draw::ApplyContentAlpha(ui, item.enabled ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY));
            ui.rt->DrawTextLayout(
                snapPt(textLeft, topRowTop),
                row.nameLayout,
                ui.brush,
                textOpts
            );
        }

        if (row.showPills) {
            float px = textLeft + row.actualTitleW + 8.0f;
            constexpr float kBadgeH = 18.0f;

            const D2D1_RECT_F srcRect = D2D1::RectF(px, topRowCy - kBadgeH * 0.5f, px + row.srcPillW, topRowCy + kBadgeH * 0.5f);
            draw::FillRoundRect(ui, srcRect, 6.0f, Theme::BADGE_SYS_BG);

            IDWriteTextLayout* srcLayout = srcFolderLayout_;
            if (item.source == StartupSourceKind::RegistryHkcu) {
                srcLayout = srcHkcuLayout_;
            } else if (item.source == StartupSourceKind::RegistryHklm ||
                       item.source == StartupSourceKind::RegistryHklmWow64) {
                srcLayout = srcHklmLayout_;
            }
            if (srcLayout) {
                ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::BADGE_SYS_TEXT));
                ui.rt->DrawTextLayout(snapPt(srcRect.left, srcRect.top), srcLayout, ui.brush, textOpts);
            }
            px = srcRect.right + 6.0f;

            if (item.isAutorunsDeep) {
                const float deepMaxRight = row.isProtected
                    ? (textRight - row.shieldPillW - 6.0f)
                    : textRight;
                const float fullDeepW = GetCachedAutorunsDeepPillWidth(ui);
                const float deepW = (std::min)((std::max)(0.0f, deepMaxRight - px), fullDeepW);
                if (deepW >= 42.0f) {
                    const D2D1_RECT_F deepRect = D2D1::RectF(
                        px,
                        topRowCy - kBadgeH * 0.5f,
                        px + deepW,
                        topRowCy + kBadgeH * 0.5f
                    );
                    if (deepW + 0.5f >= fullDeepW) {
                        draw::DrawPastelBadge(
                            ui,
                            deepRect,
                            kAutorunsDeepBadgeLabel,
                            Theme::HEADER_PILL_BG,
                            Theme::HEADER_PILL_BORDER,
                            Theme::HEADER_PILL_TEXT,
                            6.0f
                        );
                    } else {
                        draw::FillRoundRect(ui, deepRect, 6.0f, Theme::HEADER_PILL_BG);
                        draw::DrawRoundRect(ui, deepRect, 6.0f, Theme::HEADER_PILL_BORDER, 1.0f);
                        draw::DrawTextEllipsis(
                            ui,
                            kAutorunsDeepBadgeLabel,
                            ui.fontBadge,
                            D2D1::RectF(deepRect.left + 4.0f, deepRect.top, deepRect.right - 4.0f, deepRect.bottom),
                            Theme::HEADER_PILL_TEXT,
                            DWRITE_TEXT_ALIGNMENT_CENTER,
                            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                        );
                    }
                    px = deepRect.right + 6.0f;
                }
            }

            if (row.isProtected) {
                const D2D1_RECT_F shRect = D2D1::RectF(px, topRowCy - kBadgeH * 0.5f, px + row.shieldPillW, topRowCy + kBadgeH * 0.5f);
                draw::FillRoundRect(ui, shRect, 6.0f, Theme::HEADER_PILL_BG);
                draw::DrawRoundRect(ui, shRect, 6.0f, Theme::HEADER_PILL_BORDER, 1.0f);
                icons::DrawShieldCheckMini(
                    ui,
                    D2D1::RectF(shRect.left + 5.0f, topRowCy - 5.5f, shRect.left + 16.0f, topRowCy + 5.5f),
                    Theme::HEADER_PILL_TEXT
                );
                if (shieldTextLayout_) {
                    ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::HEADER_PILL_TEXT));
                    ui.rt->DrawTextLayout(snapPt(shRect.left + 18.0f, shRect.top), shieldTextLayout_, ui.brush, textOpts);
                }
            }
        }

        if (row.pathLayout) {
            ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::TEXT_SECONDARY));
            ui.rt->DrawTextLayout(
                snapPt(textLeft, r.cardRect.top + 33.0f),
                row.pathLayout,
                ui.brush,
                textOpts
            );
        }
    }

    // Animated Toggle Switch
    const bool toggleHover = (rowHovered && hoverKind_ == HoverKind::RowToggle);
    DrawAnimatedToggle(ui, r.toggleRect, toggleT, toggleHover, !busy_);

    // Open Location Icon Button
    const bool openHover = (rowHovered && row.hasLocation && hoverKind_ == HoverKind::RowOpenLoc);
    draw::FillRoundRect(
        ui,
        r.openLocRect,
        8.0f,
        row.hasLocation ? (openHover ? Theme::BTN_SEC_HOVER_BG : Theme::BTN_SEC_BG) : Theme::BG_SURFACE_SUBTLE
    );
    draw::DrawRoundRect(
        ui,
        r.openLocRect,
        8.0f,
        row.hasLocation ? (openHover ? Theme::BORDER_ACTIVE : Theme::BTN_SEC_BORDER) : Theme::BORDER_DEFAULT,
        1.0f
    );
    DrawFolderIcon(ui, r.openLocRect, row.hasLocation ? Theme::BTN_SEC_TEXT : Theme::TEXT_MUTED);

    // Delete Icon Button (disabled on protected OS/Security/Audio items)
    const bool canDelete = (!row.isProtected && !busy_);
    const bool delHover = (rowHovered && canDelete && hoverKind_ == HoverKind::RowDelete);
    draw::FillRoundRect(
        ui,
        r.deleteRect,
        8.0f,
        canDelete ? (delHover ? Theme::DANGER_SOFT_BG : Theme::BG_CARD) : Theme::BG_SURFACE_SUBTLE
    );
    draw::DrawRoundRect(
        ui,
        r.deleteRect,
        8.0f,
        canDelete ? (delHover ? Theme::DANGER_BTN_BORDER : Theme::DANGER_SOFT_BORDER) : Theme::BORDER_DEFAULT,
        1.0f
    );
    DrawTrashIcon(ui, r.deleteRect, canDelete ? Theme::DANGER_TEXT : Theme::TEXT_MUTED);
}

void StartupSubView::DrawDeleteModal(const UiResources& ui, const D2D1_RECT_F& contentBounds) const {
    // Solid translucent scrim covering contentBounds (ZERO PushLayer!)
    draw::FillRoundRect(ui, contentBounds, 14.0f, Theme::MODAL_SCRIM_LIGHT);

    const ModalRects m = ComputeModalRects(contentBounds);
    draw::FillCardSurface(ui, m.cardRect, 14.0f);
    DrawTechBrackets(ui, m.cardRect, Theme::TECH_BRACKET_IDLE);

    // Header row inside modal
    const D2D1_RECT_F iconBox = D2D1::RectF(
        m.cardRect.left + 20.0f,
        m.cardRect.top + 18.0f,
        m.cardRect.left + 54.0f,
        m.cardRect.top + 52.0f
    );
    draw::FillRoundRect(ui, iconBox, 9.0f, Theme::DANGER_SOFT_BG);
    draw::DrawRoundRect(ui, iconBox, 9.0f, Theme::DANGER_SOFT_BORDER, 1.0f);
    DrawTrashIcon(ui, iconBox, Theme::DANGER_TEXT);

    draw::DrawTextClipped(
        ui,
        L"Xóa mục khởi động?",
        ui.fontHeading,
        D2D1::RectF(iconBox.right + 12.0f, m.cardRect.top + 18.0f, m.cardRect.right - 20.0f, m.cardRect.top + 40.0f),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
    draw::DrawTextClipped(
        ui,
        CompactSourceLabel(pendingDeleteItem_.source),
        ui.fontBadge,
        D2D1::RectF(iconBox.right + 12.0f, m.cardRect.top + 39.0f, m.cardRect.right - 20.0f, m.cardRect.top + 54.0f),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // Target item summary box
    const D2D1_RECT_F targetBox = D2D1::RectF(
        m.cardRect.left + 20.0f,
        m.cardRect.top + 64.0f,
        m.cardRect.right - 20.0f,
        m.cardRect.top + 114.0f
    );
    draw::FillRoundRect(ui, targetBox, 10.0f, Theme::BG_CARD_TINT);
    draw::DrawRoundRect(ui, targetBox, 10.0f, Theme::BORDER_DEFAULT, 1.0f);

    DrawTextEllipsis(
        ui,
        pendingDeleteItem_.name,
        ui.fontCardTitle,
        D2D1::RectF(targetBox.left + 12.0f, targetBox.top + 6.0f, targetBox.right - 12.0f, targetBox.top + 27.0f),
        Theme::TEXT_PRIMARY
    );
    DrawTextEllipsis(
        ui,
        BuildDisplayPathLine(pendingDeleteItem_),
        ui.fontBadge,
        D2D1::RectF(targetBox.left + 12.0f, targetBox.top + 28.0f, targetBox.right - 12.0f, targetBox.bottom - 6.0f),
        Theme::TEXT_SECONDARY
    );

    // Warning text
    draw::DrawTextClipped(
        ui,
        L"Xóa hoàn toàn mục khởi động này khỏi Windows? (Bạn có thể chỉ gạt tắt công tắc nếu muốn giữ lại.)",
        ui.fontSmall,
        D2D1::RectF(m.cardRect.left + 20.0f, m.cardRect.top + 122.0f, m.cardRect.right - 20.0f, m.cancelRect.top - 10.0f),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
        true
    );

    // Buttons: Hủy & Xóa khỏi khởi động
    const bool cancelHover = (hoverKind_ == HoverKind::ModalCancel);
    draw::DrawSecondaryButton(ui, m.cancelRect, L"Hủy", cancelHover, modalCancelPressed_, 9.0f);

    const bool confirmHover = (hoverKind_ == HoverKind::ModalConfirm);
    const D2D1_COLOR_F confirmBg = modalConfirmPressed_
        ? Theme::DANGER_BTN_TEXT
        : (confirmHover ? Theme::DANGER_BTN_TEXT : Theme::DANGER_TEXT);
    draw::FillRoundRect(ui, m.confirmRect, 9.0f, confirmBg);
    draw::DrawTextClipped(
        ui,
        L"Xóa khỏi khởi động",
        ui.fontSmall,
        m.confirmRect,
        Theme::TEXT_ON_ACCENT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
}

void StartupSubView::Render(const UiResources& ui, const D2D1_RECT_F& contentBounds) {
    if (!ui.rt || !ui.brush ||
        contentBounds.right <= contentBounds.left || contentBounds.bottom <= contentBounds.top) {
        return;
    }

    EnsureCachedResources(ui);
    if (iconCache_ && (iconsNeedCommit_ || iconCache_->HasPendingCommits())) {
        iconCache_->CommitPreloadedBitmaps(ui.rt);
        iconsNeedCommit_ = false;
    }

    LayoutMetrics lm = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(lm.maxScroll);
    lm = ComputeLayout(contentBounds);

    EnsureHeaderLayouts(ui);
    if (!filteredRows_.empty()) {
        const RowButtonRects sample = ComputeRowRects(lm, 0);
        const float textAvailW = (sample.toggleRect.left - 14.0f) - (sample.iconBoxRect.right + 12.0f);
        EnsureRowLayouts(ui, textAvailW);
    }

    DrawHeader(ui, lm);

    // Scrollable card list clipped cleanly above BottomDock (ALIASED clip + ScopedScrollTextMode, ZERO PushLayer!)
    const float scrollY = scroll_.SnappedY(ui.dpiScale);
    ui.rt->PushAxisAlignedClip(lm.viewportRect, D2D1_ANTIALIAS_MODE_ALIASED);
    {
        draw::ScopedScrollTextMode scrollMode(ui, scroll_.IsAnimating());
        const UiResources scrollUi = scrollMode.MakeUi(ui);

        if (busy_ && items_.empty()) {
            const D2D1_RECT_F card = D2D1::RectF(
                lm.cardLeft,
                lm.viewportRect.top + 8.0f,
                lm.cardRight,
                lm.viewportRect.top + 96.0f
            );
            draw::FillCardSurface(scrollUi, card, 12.0f);
            draw::DrawTextEllipsis(
                scrollUi,
                L"Đang quét các nguồn ứng dụng khởi động Windows...",
                scrollUi.fontBody,
                D2D1::RectF(card.left + 16.0f, card.top, card.right - 16.0f, card.bottom),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        } else if (filteredRows_.empty()) {
            const D2D1_RECT_F card = D2D1::RectF(
                lm.cardLeft,
                lm.viewportRect.top + 8.0f,
                lm.cardRight,
                lm.viewportRect.top + 96.0f
            );
            draw::FillCardSurface(scrollUi, card, 12.0f);
            draw::DrawTextEllipsis(
                scrollUi,
                searchQuery_.empty()
                    ? L"Không phát hiện ứng dụng khởi động nào trên máy."
                    : L"Không tìm thấy mục khởi động phù hợp với từ khóa.",
                scrollUi.fontBody,
                D2D1::RectF(card.left + 16.0f, card.top, card.right - 16.0f, card.bottom),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        } else {
            // Strict viewport culling: only render visible rows (ZERO allocations per frame!)
            const float viewH = (std::max)(1.0f, lm.viewportRect.bottom - lm.viewportRect.top);
            const float pitch = kRowHeight + kRowGap;
            const int firstVis = (std::max)(0, static_cast<int>(std::floor((scrollY - kListTopPad) / pitch)));
            const int lastVis = (std::min)(
                static_cast<int>(filteredRows_.size()) - 1,
                static_cast<int>(std::ceil((scrollY + viewH - kListTopPad) / pitch))
            );

            for (int pos = firstVis; pos <= lastVis; ++pos) {
                const CachedRow& row = filteredRows_[static_cast<size_t>(pos)];
                const StartupItemEntry& item = items_[row.itemIndex];
                DrawStartupRow(scrollUi, lm, static_cast<size_t>(pos), row, item);
            }
        }
    }

    // Slim scrollbar (5px idle -> 7px hover/drag, aligned to snapped scroll offset)
    if (!filteredRows_.empty() && lm.hasScrollbar) {
        const float trackH = (std::max)(1.0f, lm.scrollTrackRect.bottom - lm.scrollTrackRect.top);
        const float thumbH = (std::max)(24.0f, lm.scrollThumbRect.bottom - lm.scrollThumbRect.top);
        const float ratio = (lm.maxScroll > 0.5f) ? (std::clamp)(scrollY / lm.maxScroll, 0.0f, 1.0f) : 0.0f;
        const float thumbTop = lm.scrollTrackRect.top + (trackH - thumbH) * ratio;
        const bool sbActive = draggingScrollbar_ || (hoverKind_ == HoverKind::ScrollThumb);
        const float halfW = sbActive ? 3.5f : 2.5f;
        const float cx = lm.viewportRect.right - 5.5f;
        const D2D1_RECT_F thumb = D2D1::RectF(
            cx - halfW,
            thumbTop,
            cx + halfW,
            thumbTop + thumbH
        );
        const D2D1_COLOR_F thumbCol = draggingScrollbar_
            ? Theme::SCROLL_THUMB_DRAG
            : (sbActive ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
        draw::FillRoundRect(ui, thumb, halfW, thumbCol);
    }

    ui.rt->PopAxisAlignedClip();

    if (deleteModalOpen_) {
        DrawDeleteModal(ui, contentBounds);
    }
}

bool StartupSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds) {
    if (deleteModalOpen_) {
        const ModalRects m = ComputeModalRects(contentBounds);
        HoverKind next = HoverKind::None;
        if (draw::PointInRect(x, y, m.cancelRect)) {
            next = HoverKind::ModalCancel;
        } else if (draw::PointInRect(x, y, m.confirmRect)) {
            next = HoverKind::ModalConfirm;
        }
        const bool changed = (next != hoverKind_ || hoveredFilteredRow_ != -1);
        hoverKind_ = next;
        hoveredFilteredRow_ = -1;
        return changed;
    }

    const LayoutMetrics lm = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(lm.maxScroll);

    if (draggingScrollbar_ && lm.hasScrollbar) {
        const float trackH = (std::max)(1.0f, lm.scrollTrackRect.bottom - lm.scrollTrackRect.top);
        const float thumbH = lm.scrollThumbRect.bottom - lm.scrollThumbRect.top;
        const float travel = (std::max)(1.0f, trackH - thumbH);
        const float newThumbTop = (std::clamp)(
            y - scrollDragGrabOffsetY_,
            lm.scrollTrackRect.top,
            lm.scrollTrackRect.bottom - thumbH
        );
        const float frac = (newThumbTop - lm.scrollTrackRect.top) / travel;
        scroll_.SetDragTarget(frac * lm.maxScroll);
        return true;
    }

    HoverKind nextKind = HoverKind::None;
    int nextRow = -1;

    if (!searchQuery_.empty() && draw::PointInRect(x, y, lm.searchClearRect)) {
        nextKind = HoverKind::SearchClear;
    } else if (draw::PointInRect(x, y, lm.searchRect)) {
        nextKind = HoverKind::SearchBox;
    } else if (!busy_ && draw::PointInRect(x, y, lm.refreshBtnRect)) {
        nextKind = HoverKind::RefreshBtn;
    } else if (lm.hasScrollbar && draw::PointInRect(x, y, lm.scrollTrackRect)) {
        nextKind = HoverKind::ScrollThumb;
    } else if (draw::PointInRect(x, y, lm.viewportRect) && !filteredRows_.empty()) {
        const float relY = (y - lm.viewportRect.top) + scroll_.CurrentY() - kListTopPad;
        const float pitch = kRowHeight + kRowGap;
        if (relY >= 0.0f) {
            const int pos = static_cast<int>(std::floor(relY / pitch));
            if (pos >= 0 && pos < static_cast<int>(filteredRows_.size())) {
                const RowButtonRects r = ComputeRowRects(lm, static_cast<size_t>(pos));
                if (draw::PointInRect(x, y, r.cardRect)) {
                    nextRow = pos;
                    const CachedRow& row = filteredRows_[static_cast<size_t>(pos)];
                    if (!busy_ && draw::PointInRect(x, y, r.toggleRect)) {
                        nextKind = HoverKind::RowToggle;
                    } else if (row.hasLocation && draw::PointInRect(x, y, r.openLocRect)) {
                        nextKind = HoverKind::RowOpenLoc;
                    } else if (!row.isProtected && !busy_ && draw::PointInRect(x, y, r.deleteRect)) {
                        nextKind = HoverKind::RowDelete;
                    } else {
                        nextKind = HoverKind::RowCard;
                    }
                }
            }
        }
    }

    const bool changed = (nextKind != hoverKind_ || nextRow != hoveredFilteredRow_);
    hoverKind_ = nextKind;
    hoveredFilteredRow_ = nextRow;
    return changed;
}

bool StartupSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds) {
    if (deleteModalOpen_) {
        const ModalRects m = ComputeModalRects(contentBounds);
        if (draw::PointInRect(x, y, m.cancelRect)) {
            modalCancelPressed_ = true;
            return true;
        }
        if (draw::PointInRect(x, y, m.confirmRect)) {
            modalConfirmPressed_ = true;
            return true;
        }
        if (!draw::PointInRect(x, y, m.cardRect)) {
            deleteModalOpen_ = false;
            pendingDeleteItem_ = {};
            modalCancelPressed_ = false;
            modalConfirmPressed_ = false;
            return true;
        }
        return true; // Block background clicks cleanly
    }

    const LayoutMetrics lm = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(lm.maxScroll);

    // Search clear button
    if (!searchQuery_.empty() && draw::PointInRect(x, y, lm.searchClearRect)) {
        searchQuery_.clear();
        searchSelectAll_ = false;
        searchFocused_ = true;
        RebuildFilteredIndices();
        scroll_.ResetToTop();
        return true;
    }

    // Search box focus
    if (draw::PointInRect(x, y, lm.searchRect)) {
        searchFocused_ = true;
        searchSelectAll_ = false;
        return true;
    }

    bool dirty = false;
    if (searchFocused_) {
        searchFocused_ = false;
        searchSelectAll_ = false;
        dirty = true;
    }

    // Refresh button
    if (!busy_ && draw::PointInRect(x, y, lm.refreshBtnRect)) {
        refreshPressed_ = true;
        return true;
    }

    // Scrollbar thumb / track click
    if (lm.hasScrollbar && draw::PointInRect(x, y, lm.scrollTrackRect)) {
        if (draw::PointInRect(x, y, lm.scrollThumbRect)) {
            draggingScrollbar_ = true;
            scrollDragGrabOffsetY_ = y - lm.scrollThumbRect.top;
        } else {
            const float thumbH = lm.scrollThumbRect.bottom - lm.scrollThumbRect.top;
            const float trackH = (std::max)(1.0f, lm.scrollTrackRect.bottom - lm.scrollTrackRect.top);
            const float travel = (std::max)(1.0f, trackH - thumbH);
            const float targetTop = (std::clamp)(
                y - thumbH * 0.5f,
                lm.scrollTrackRect.top,
                lm.scrollTrackRect.bottom - thumbH
            );
            scroll_.SetDragTarget(((targetTop - lm.scrollTrackRect.top) / travel) * lm.maxScroll);
            draggingScrollbar_ = true;
            scrollDragGrabOffsetY_ = thumbH * 0.5f;
        }
        return true;
    }

    // Row actions inside viewport
    if (draw::PointInRect(x, y, lm.viewportRect) && !filteredRows_.empty()) {
        const float relY = (y - lm.viewportRect.top) + scroll_.CurrentY() - kListTopPad;
        const float pitch = kRowHeight + kRowGap;
        if (relY >= 0.0f) {
            const int pos = static_cast<int>(std::floor(relY / pitch));
            if (pos >= 0 && pos < static_cast<int>(filteredRows_.size())) {
                const RowButtonRects r = ComputeRowRects(lm, static_cast<size_t>(pos));
                if (draw::PointInRect(x, y, r.cardRect)) {
                    const CachedRow& row = filteredRows_[static_cast<size_t>(pos)];
                    const StartupItemEntry item = items_[row.itemIndex];

                    if (!busy_ && draw::PointInRect(x, y, r.toggleRect)) {
                        const bool nextState = !item.enabled;
                        StartToggleAnim(item.id, nextState);
                        if (callbacks_.onToggleEnabled) {
                            callbacks_.onToggleEnabled(item, nextState);
                        }
                        return true;
                    }
                    if (row.hasLocation && draw::PointInRect(x, y, r.openLocRect)) {
                        if (callbacks_.onOpenLocation) {
                            callbacks_.onOpenLocation(item);
                        }
                        return true;
                    }
                    if (!row.isProtected && !busy_ && draw::PointInRect(x, y, r.deleteRect)) {
                        pendingDeleteItem_ = item;
                        deleteModalOpen_ = true;
                        hoverKind_ = HoverKind::None;
                        hoveredFilteredRow_ = -1;
                        return true;
                    }
                }
            }
        }
    }

    return dirty;
}

bool StartupSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds) {
    bool dirty = false;

    if (draggingScrollbar_) {
        draggingScrollbar_ = false;
        dirty = true;
    }

    if (deleteModalOpen_) {
        const ModalRects m = ComputeModalRects(contentBounds);
        const bool fireCancel = (modalCancelPressed_ && draw::PointInRect(x, y, m.cancelRect));
        const bool fireConfirm = (modalConfirmPressed_ && draw::PointInRect(x, y, m.confirmRect));
        modalCancelPressed_ = false;
        modalConfirmPressed_ = false;

        if (fireCancel) {
            deleteModalOpen_ = false;
            pendingDeleteItem_ = {};
            return true;
        }
        if (fireConfirm) {
            const StartupItemEntry victim = pendingDeleteItem_;
            deleteModalOpen_ = false;
            pendingDeleteItem_ = {};
            if (callbacks_.onDeleteItem) {
                callbacks_.onDeleteItem(victim);
            }
            return true;
        }
        return true;
    }

    if (refreshPressed_) {
        const LayoutMetrics lm = ComputeLayout(contentBounds);
        refreshPressed_ = false;
        dirty = true;
        if (!busy_ && draw::PointInRect(x, y, lm.refreshBtnRect)) {
            if (callbacks_.onRefresh) {
                callbacks_.onRefresh();
            }
        }
    }

    return dirty;
}

bool StartupSubView::OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds) {
    if (deleteModalOpen_) {
        return true; // Block background scroll behind modal
    }
    const LayoutMetrics lm = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(lm.maxScroll);
    if (!lm.hasScrollbar) {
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

void StartupSubView::PasteFromClipboard() {
    if (!::OpenClipboard(nullptr)) {
        return;
    }
    HANDLE hData = ::GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const auto* raw = static_cast<const wchar_t*>(::GlobalLock(hData));
        if (raw) {
            if (searchSelectAll_) {
                searchQuery_.clear();
                searchSelectAll_ = false;
            }
            for (const wchar_t* p = raw; *p != L'\0' && searchQuery_.size() < 64; ++p) {
                if (*p >= 0x20 && *p != L'\r' && *p != L'\n' && *p != L'\t') {
                    searchQuery_.push_back(*p);
                }
            }
            ::GlobalUnlock(hData);
        }
    }
    ::CloseClipboard();
}

bool StartupSubView::OnChar(wchar_t ch) {
    if (deleteModalOpen_) {
        return true;
    }
    if (!searchFocused_) {
        return false;
    }
    if (ch < 0x20 || ch == 0x7F) {
        return false;
    }
    if (searchSelectAll_) {
        searchQuery_.clear();
        searchSelectAll_ = false;
    }
    if (searchQuery_.size() < 64) {
        searchQuery_.push_back(ch);
        RebuildFilteredIndices();
        scroll_.ResetToTop();
    }
    return true;
}

bool StartupSubView::OnKeyDown(WPARAM vk) {
    if (deleteModalOpen_) {
        if (vk == VK_ESCAPE) {
            deleteModalOpen_ = false;
            pendingDeleteItem_ = {};
            modalCancelPressed_ = false;
            modalConfirmPressed_ = false;
            return true;
        }
        return true;
    }

    if (!searchFocused_) {
        return false;
    }

    const bool ctrlHeld = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (ctrlHeld && (vk == 'A' || vk == 'a')) {
        searchSelectAll_ = !searchQuery_.empty();
        return true;
    }
    if (ctrlHeld && (vk == 'V' || vk == 'v')) {
        PasteFromClipboard();
        RebuildFilteredIndices();
        scroll_.ResetToTop();
        return true;
    }
    if (vk == VK_BACK) {
        if (searchSelectAll_) {
            searchQuery_.clear();
            searchSelectAll_ = false;
        } else if (!searchQuery_.empty()) {
            searchQuery_.pop_back();
        }
        RebuildFilteredIndices();
        scroll_.ResetToTop();
        return true;
    }
    if (vk == VK_DELETE) {
        if (searchSelectAll_ && !searchQuery_.empty()) {
            searchQuery_.clear();
            searchSelectAll_ = false;
            RebuildFilteredIndices();
            scroll_.ResetToTop();
        }
        return true;
    }
    if (vk == VK_ESCAPE) {
        if (!searchQuery_.empty()) {
            searchQuery_.clear();
            searchSelectAll_ = false;
            RebuildFilteredIndices();
            scroll_.ResetToTop();
        } else {
            searchFocused_ = false;
            searchSelectAll_ = false;
        }
        return true;
    }
    if (vk == VK_RETURN) {
        searchFocused_ = false;
        searchSelectAll_ = false;
        return true;
    }

    return false;
}

void StartupSubView::OnDeactivate() {
    searchFocused_ = false;
    searchSelectAll_ = false;
    draggingScrollbar_ = false;
    refreshPressed_ = false;
    modalCancelPressed_ = false;
    modalConfirmPressed_ = false;
    deleteModalOpen_ = false;
    pendingDeleteItem_ = {};
    hoverKind_ = HoverKind::None;
    hoveredFilteredRow_ = -1;
}

bool StartupSubView::WantsHandCursor() const noexcept {
    if (draggingScrollbar_) {
        return true;
    }
    switch (hoverKind_) {
        case HoverKind::SearchClear:
        case HoverKind::RefreshBtn:
        case HoverKind::RowToggle:
        case HoverKind::RowOpenLoc:
        case HoverKind::RowDelete:
        case HoverKind::ScrollThumb:
        case HoverKind::ModalCancel:
        case HoverKind::ModalConfirm:
            return true;
        default:
            return false;
    }
}

UiCursor StartupSubView::GetDesiredCursor() const noexcept {
    if (!deleteModalOpen_ && hoverKind_ == HoverKind::SearchBox) {
        return UiCursor::IBeam;
    }
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

bool StartupSubView::HasFocusedSearch() const noexcept {
    return !deleteModalOpen_ && searchFocused_;
}

bool StartupSubView::BlurFocusedSearch() noexcept {
    if (!searchFocused_) {
        return false;
    }
    searchFocused_ = false;
    searchSelectAll_ = false;
    return true;
}

bool StartupSubView::UpdateAnimation(float dtSeconds) {
    bool moved = scroll_.Update(dtSeconds);

    const float dt = (std::clamp)(dtSeconds, 0.0005f, 0.033f);
    for (auto& kv : toggleAnims_) {
        auto& st = kv.second;
        if (!st.animating) {
            continue;
        }
        st.elapsedSec += dt;
        if (st.elapsedSec >= kToggleAnimDurSec) {
            st.elapsedSec = kToggleAnimDurSec;
            st.currentT = st.targetT;
            st.animating = false;
        } else {
            const float u = EaseOutCubic(st.elapsedSec / kToggleAnimDurSec);
            st.currentT = st.startT + (st.targetT - st.startT) * u;
        }
        moved = true;
    }
    return moved;
}

bool StartupSubView::NeedsAnimation() const noexcept {
    if (scroll_.IsAnimating()) {
        return true;
    }
    for (const auto& kv : toggleAnims_) {
        if (kv.second.animating) {
            return true;
        }
    }
    return false;
}

} // namespace volt
