#include "views/CleanerSubView.h"

#include "ui/IconRenderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <utility>

namespace volt {
namespace {

constexpr float kHeaderH = 52.0f;
constexpr float kSummaryGap = 10.0f;
constexpr float kSummaryH = 62.0f;
constexpr float kScanVisualDurationSec = 3.0f;
constexpr float kViewportTopGap = 10.0f;
constexpr float kScrollbarLaneW = 12.0f;
constexpr float kScrollbarWidth = 5.0f;
constexpr float kScrollbarWidthHover = 7.0f;
constexpr float kBottomFadeHeight = 20.0f;
constexpr float kScrollBottomPad = 24.0f;

constexpr float kCardRadius = 14.0f;
constexpr float kGroupHeaderH = 38.0f;
constexpr float kGroupPadX = 12.0f;
constexpr float kGroupPadBottom = 12.0f;
constexpr float kGroupGap = 12.0f;

constexpr float kItemRowH = 46.0f;
constexpr float kItemColGap = 10.0f;
constexpr float kItemRowGap = 8.0f;

constexpr float kReportTopH = 186.0f;
constexpr float kReportColGap = 12.0f;
constexpr float kDetailRowH = 38.0f;

constexpr std::array<CleanCategoryGroup, 3> kOrderedGroups = {
    CleanCategoryGroup::WindowsSystem,
    CleanCategoryGroup::BrowsersAndApps,
    CleanCategoryGroup::AccountData,
};

std::wstring_view GroupTitle(CleanCategoryGroup g) noexcept {
    switch (g) {
    case CleanCategoryGroup::WindowsSystem:   return L"Hệ thống Windows";
    case CleanCategoryGroup::BrowsersAndApps: return L"Trình duyệt & Ứng dụng";
    case CleanCategoryGroup::AccountData:     return L"Dữ liệu tài khoản";
    default:                                  return L"Khác";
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
void SafeRelease(T*& p) noexcept {
    if (p) {
        p->Release();
        p = nullptr;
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

// 4 subtle VOLT Aero-Tech corner L-brackets inside a card
void DrawTechBrackets(const UiResources& ui,
                      const D2D1_RECT_F& rect,
                      float inset,
                      float legLen,
                      const D2D1_COLOR_F& color) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    const float l = rect.left + inset;
    const float t = rect.top + inset;
    const float r = rect.right - inset;
    const float b = rect.bottom - inset;
    if (r - l < legLen * 2.2f || b - t < legLen * 2.2f) {
        return;
    }
    ui.brush->SetColor(col);
    constexpr float sw = 1.2f;
    // Top-left
    ui.rt->DrawLine(D2D1::Point2F(l, t), D2D1::Point2F(l + legLen, t), ui.brush, sw);
    ui.rt->DrawLine(D2D1::Point2F(l, t), D2D1::Point2F(l, t + legLen), ui.brush, sw);
    // Top-right
    ui.rt->DrawLine(D2D1::Point2F(r - legLen, t), D2D1::Point2F(r, t), ui.brush, sw);
    ui.rt->DrawLine(D2D1::Point2F(r, t), D2D1::Point2F(r, t + legLen), ui.brush, sw);
    // Bottom-left
    ui.rt->DrawLine(D2D1::Point2F(l, b), D2D1::Point2F(l + legLen, b), ui.brush, sw);
    ui.rt->DrawLine(D2D1::Point2F(l, b - legLen), D2D1::Point2F(l, b), ui.brush, sw);
    // Bottom-right
    ui.rt->DrawLine(D2D1::Point2F(r - legLen, b), D2D1::Point2F(r, b), ui.brush, sw);
    ui.rt->DrawLine(D2D1::Point2F(r, b - legLen), D2D1::Point2F(r, b), ui.brush, sw);
}

void DrawCheckbox(const UiResources& ui,
                  const D2D1_RECT_F& rect,
                  bool checked,
                  bool hovered) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    if (checked) {
        draw::FillRoundRect(ui, rect, 4.5f, Theme::CHECKBOX_CHECKED_BG);
        const D2D1_COLOR_F chkCol = draw::ApplyContentAlpha(ui, Theme::TEXT_ON_ACCENT);
        if (chkCol.a > 0.001f) {
            const float cx = (rect.left + rect.right) * 0.5f;
            const float cy = (rect.top + rect.bottom) * 0.5f;
            ui.brush->SetColor(chkCol);
            ui.rt->DrawLine(D2D1::Point2F(cx - 3.6f, cy + 0.2f), D2D1::Point2F(cx - 1.0f, cy + 2.8f), ui.brush, 1.8f);
            ui.rt->DrawLine(D2D1::Point2F(cx - 1.0f, cy + 2.8f), D2D1::Point2F(cx + 3.8f, cy - 2.6f), ui.brush, 1.8f);
        }
    } else {
        draw::FillRoundRect(ui, rect, 4.5f, Theme::BG_CARD);
        draw::DrawRoundRect(ui, rect, 4.5f, hovered ? Theme::ACCENT_PRIMARY : Theme::CHECKBOX_BORDER, 1.3f);
    }
}

// Normalized 24x24 clean Trash Bin icon for sys_recycle
ID2D1PathGeometry* BuildTrashBinGeometry(ID2D1Factory* factory) noexcept {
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

    // Top bar
    sink.ptr->BeginFigure(D2D1::Point2F(4.0f, 6.5f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(20.0f, 6.5f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    // Lid handle
    sink.ptr->BeginFigure(D2D1::Point2F(9.0f, 6.5f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(9.0f, 4.2f));
    sink.ptr->AddLine(D2D1::Point2F(15.0f, 4.2f));
    sink.ptr->AddLine(D2D1::Point2F(15.0f, 6.5f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    // Tapered bin body
    sink.ptr->BeginFigure(D2D1::Point2F(6.2f, 6.5f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(7.4f, 19.6f));
    sink.ptr->AddLine(D2D1::Point2F(16.6f, 19.6f));
    sink.ptr->AddLine(D2D1::Point2F(17.8f, 6.5f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    // 2 vertical ribs
    sink.ptr->BeginFigure(D2D1::Point2F(10.0f, 10.2f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(10.3f, 16.4f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    sink.ptr->BeginFigure(D2D1::Point2F(14.0f, 10.2f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(13.7f, 16.4f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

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

std::wstring FormatGb1Dec(uint64_t bytes) {
    constexpr double kGB = 1024.0 * 1024.0 * 1024.0;
    std::wostringstream oss;
    oss << std::fixed << std::setprecision(1) << (static_cast<double>(bytes) / kGB) << L" GB";
    return oss.str();
}

std::wstring FormatCountWithCommas(uint64_t value) {
    const std::wstring raw = std::to_wstring(value);
    if (raw.size() <= 3) {
        return raw;
    }
    std::wstring out;
    out.reserve(raw.size() + raw.size() / 3);
    const size_t firstGroup = raw.size() % 3;
    for (size_t i = 0; i < raw.size(); ++i) {
        if (i > 0 && ((i >= firstGroup) && ((i - firstGroup) % 3 == 0))) {
            out.push_back(L',');
        }
        out.push_back(raw[i]);
    }
    return out;
}

} // namespace

CleanerSubView::CleanerSubView() {
    items_ = DeepCleanerEngine::GetDefaultItems();
}

CleanerSubView::~CleanerSubView() {
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

void CleanerSubView::SetCallbacks(CleanerSubViewCallbacks cb) {
    callbacks_ = std::move(cb);
}

void CleanerSubView::SetItems(std::vector<CleanItemSpec> items) {
    if (items.empty()) {
        items = DeepCleanerEngine::GetDefaultItems();
    }
    if (scanAnimActive_ && !scanCancelled_) {
        pendingItems_ = std::move(items);
        hasPendingItems_ = true;
        return;
    }
    items_ = std::move(items);
}

void CleanerSubView::SetReport(const DeepCleanReport& report) {
    report_ = report;
    hasReport_ = true;
    showReport_ = true;
    scroll_.ResetToTop();
    hover_ = {};
    pressed_ = {};
}

void CleanerSubView::SetCleanReminderEnabled(bool enabled) noexcept {
    cleanReminderEnabled_ = enabled;
}

bool CleanerSubView::IsVisualScanning() const noexcept {
    return scanning_ || scanAnimActive_;
}

void CleanerSubView::CommitPendingScanItems() noexcept {
    if (hasPendingItems_) {
        items_ = std::move(pendingItems_);
        pendingItems_.clear();
        hasPendingItems_ = false;
    }
}

void CleanerSubView::SetBusy(bool scanning, bool cleaning) noexcept {
    const bool wasScanning = scanning_;
    scanning_ = scanning;
    cleaning_ = cleaning;
    if (scanning && !wasScanning) {
        scanAnimActive_ = true;
        scanCancelled_ = false;
        scanAnimElapsed_ = 0.0f;
        hasPendingItems_ = false;
        pendingItems_.clear();
    } else if (!scanning && wasScanning) {
        if (scanCancelled_ || scanAnimElapsed_ >= kScanVisualDurationSec) {
            scanAnimActive_ = false;
            CommitPendingScanItems();
        }
    }
    if (IsVisualScanning() || cleaning_) {
        pressed_ = {};
    }
}

void CleanerSubView::ShowReport(bool show) noexcept {
    if (showReport_ != show) {
        showReport_ = show;
        scroll_.ResetToTop();
        hover_ = {};
        pressed_ = {};
    }
}

void CleanerSubView::EnsureDeviceResources(const UiResources& ui) noexcept {
    if (!ui.rt) {
        return;
    }
    if (cachedRt_ != ui.rt) {
        ReleaseDeviceResources();
        cachedRt_ = ui.rt;
        brCardBg_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PRO_CARD_TOP, Theme::TURBO_PRO_CARD_BOT);
        brIceBtn_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_TOP, Theme::TURBO_PURGE_ICE_BOT);
        brIceBtnHover_ = CreateVerticalLinearBrush(
            ui.rt, Theme::TURBO_PURGE_ICE_HOVER_TOP, Theme::TURBO_PURGE_ICE_HOVER_BOT);
        brPrimaryBtn_ = CreateVerticalLinearBrush(ui.rt, Theme::BTN_PRIMARY_TOP, Theme::BTN_PRIMARY_BOTTOM);
        brPrimaryBtnHover_ = CreateVerticalLinearBrush(
            ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
        brBottomFade_ = CreateVerticalLinearBrush(
            ui.rt, Theme::WithAlpha(Theme::VIEWPORT_FADE_COLOR, 0.0f), Theme::VIEWPORT_FADE_COLOR);
    }
}

void CleanerSubView::EnsureIndependentResources(const UiResources& ui) noexcept {
    if (ui.factory && cachedFactory_ != ui.factory) {
        SafeRelease(strokeRound_);
        SafeRelease(geoTrashBin_);
        cachedFactory_ = ui.factory;

        const D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND,
            4.0f,
            D2D1_DASH_STYLE_SOLID,
            0.0f
        );
        ui.factory->CreateStrokeStyle(sp, nullptr, 0, &strokeRound_);
        geoTrashBin_ = BuildTrashBinGeometry(ui.factory);
    }

    if (ui.dw && cachedDw_ != ui.dw) {
        SafeRelease(ellipsisItemTitle_);
        SafeRelease(fmtTitle20_);
        SafeRelease(fmtHero30_);
        SafeRelease(fmtGain22_);
        SafeRelease(fmtSum18_);
        SafeRelease(fmtSemi135_);
        SafeRelease(fmtSemi125_);
        SafeRelease(fmtSmall115_);
        cachedDw_ = ui.dw;

        fmtTitle20_ = CreateTextFormat(
            ui.dw, 20.0f, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtHero30_ = CreateTextFormat(
            ui.dw, 30.0f, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtGain22_ = CreateTextFormat(
            ui.dw, 22.0f, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtSum18_ = CreateTextFormat(
            ui.dw, 18.0f, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtSemi135_ = CreateTextFormat(
            ui.dw, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtSemi125_ = CreateTextFormat(
            ui.dw, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, &ellipsisItemTitle_);
        fmtSmall115_ = CreateTextFormat(
            ui.dw, 11.5f, DWRITE_FONT_WEIGHT_REGULAR,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }
}

void CleanerSubView::ReleaseDeviceResources() noexcept {
    SafeRelease(brCardBg_);
    SafeRelease(brIceBtn_);
    SafeRelease(brIceBtnHover_);
    SafeRelease(brPrimaryBtn_);
    SafeRelease(brPrimaryBtnHover_);
    SafeRelease(brBottomFade_);
    cachedRt_ = nullptr;
}

void CleanerSubView::ReleaseIndependentResources() noexcept {
    SafeRelease(strokeRound_);
    SafeRelease(geoTrashBin_);
    cachedFactory_ = nullptr;

    SafeRelease(ellipsisItemTitle_);
    SafeRelease(fmtTitle20_);
    SafeRelease(fmtHero30_);
    SafeRelease(fmtGain22_);
    SafeRelease(fmtSum18_);
    SafeRelease(fmtSemi135_);
    SafeRelease(fmtSemi125_);
    SafeRelease(fmtSmall115_);
    cachedDw_ = nullptr;
}

CleanerSubView::LayoutMetrics CleanerSubView::ComputeLayout(const D2D1_RECT_F& bounds) const {
    LayoutMetrics m{};

    const float x0 = bounds.left;
    const float x1 = bounds.right;
    const float y0 = bounds.top;
    const float y1 = bounds.bottom;

    // 1. Fixed Header (52px)
    m.headerRect = D2D1::RectF(x0, y0, x1, y0 + kHeaderH);
    const float btnH = 32.0f;
    const float btnTop = y0 + (kHeaderH - btnH) * 0.5f;
    const float scanBtnW = 116.0f;
    const float remBtnW = 96.0f;
    m.btnScanDeepRect = D2D1::RectF(x1 - scanBtnW, btnTop, x1, btnTop + btnH);
    m.btnReminderRect = D2D1::RectF(m.btnScanDeepRect.left - 8.0f - remBtnW, btnTop, m.btnScanDeepRect.left - 8.0f, btnTop + btnH);

    const float contentRight = (std::max)(x0 + 160.0f, x1 - kScrollbarLaneW);

    if (!showReport_) {
        // 2a. Fixed Summary Strip (62px)
        const float sumTop = m.headerRect.bottom + kSummaryGap;
        m.summaryRect = D2D1::RectF(x0, sumTop, contentRight, sumTop + kSummaryH);
        const float sBtnTop = sumTop + (kSummaryH - btnH) * 0.5f;
        const float cleanW = 118.0f;
        const float deselW = 72.0f;
        const float safeW = 122.0f;
        const float cancelW = 92.0f;
        m.btnCancelScanRect = IsVisualScanning()
            ? D2D1::RectF(m.summaryRect.right - 14.0f - cancelW, sBtnTop, m.summaryRect.right - 14.0f, sBtnTop + btnH)
            : D2D1_RECT_F{};
        m.btnCleanNowRect = D2D1::RectF(m.summaryRect.right - 14.0f - cleanW, sBtnTop, m.summaryRect.right - 14.0f, sBtnTop + btnH);
        m.btnDeselectAllRect = D2D1::RectF(m.btnCleanNowRect.left - 8.0f - deselW, sBtnTop, m.btnCleanNowRect.left - 8.0f, sBtnTop + btnH);
        m.btnSelectSafeRect = D2D1::RectF(m.btnDeselectAllRect.left - 8.0f - safeW, sBtnTop, m.btnDeselectAllRect.left - 8.0f, sBtnTop + btnH);

        const float vpTop = m.summaryRect.bottom + kViewportTopGap;
        m.scrollViewport = D2D1::RectF(x0, vpTop, contentRight, (std::max)(vpTop + 1.0f, y1));

        const float innerW = (std::max)(120.0f, (m.scrollViewport.right - m.scrollViewport.left) - kGroupPadX * 2.0f);
        const float colW = (std::max)(80.0f, (innerW - kItemColGap) * 0.5f);

        float cursorY = 2.0f;
        for (CleanCategoryGroup g : kOrderedGroups) {
            std::vector<size_t> groupIdx;
            uint64_t gBytes = 0;
            for (size_t i = 0; i < items_.size(); ++i) {
                if (items_[i].group == g) {
                    groupIdx.push_back(i);
                    gBytes += items_[i].scannedBytes;
                }
            }
            if (groupIdx.empty()) {
                continue;
            }
            if (!m.groups.empty()) {
                cursorY += kGroupGap;
            }

            const bool singleFullRow = (g == CleanCategoryGroup::AccountData && groupIdx.size() == 1u);
            const size_t rows = singleFullRow ? 1u : ((groupIdx.size() + 1u) / 2u);
            const float bodyH = static_cast<float>(rows) * kItemRowH +
                                static_cast<float>(rows > 0u ? (rows - 1u) : 0u) * kItemRowGap;
            const float cardH = kGroupHeaderH + 10.0f + bodyH + kGroupPadBottom;

            m.groups.push_back(GroupCardSlot{g, cursorY, cardH, gBytes, static_cast<int>(groupIdx.size())});

            const float itemsStartY = cursorY + kGroupHeaderH + 10.0f;
            for (size_t k = 0; k < groupIdx.size(); ++k) {
                const size_t row = singleFullRow ? 0u : (k / 2u);
                const size_t col = singleFullRow ? 0u : (k % 2u);
                ItemRowSlot slot{};
                slot.itemIndex = groupIdx[k];
                slot.contentX = kGroupPadX + static_cast<float>(col) * (colW + kItemColGap);
                slot.contentY = itemsStartY + static_cast<float>(row) * (kItemRowH + kItemRowGap);
                slot.width = singleFullRow ? innerW : colW;
                slot.height = kItemRowH;
                m.itemSlots.push_back(slot);
            }

            cursorY += cardH;
        }
        m.contentHeight = cursorY + kScrollBottomPad;
    } else {
        // 2b. State B Report Viewport (starts directly below header + 10px)
        const float vpTop = m.headerRect.bottom + kSummaryGap;
        m.scrollViewport = D2D1::RectF(x0, vpTop, contentRight, (std::max)(vpTop + 1.0f, y1));

        const float vpW = (std::max)(260.0f, m.scrollViewport.right - m.scrollViewport.left);
        const float leftW = std::floor((vpW - kReportColGap) * 0.47f);
        const float rightW = (std::max)(120.0f, vpW - kReportColGap - leftW);

        m.reportTopH = kReportTopH;
        m.reportLeftCardContent = D2D1::RectF(0.0f, 2.0f, leftW, 2.0f + kReportTopH);
        m.reportRightCardContent = D2D1::RectF(leftW + kReportColGap, 2.0f, leftW + kReportColGap + rightW, 2.0f + kReportTopH);

        const float rBtnY = m.reportLeftCardContent.bottom - 16.0f - 34.0f;
        const float rBtnW = (std::min)(116.0f, (leftW - 44.0f) * 0.5f);
        m.reportRescanBtnContent = D2D1::RectF(18.0f, rBtnY, 18.0f + rBtnW, rBtnY + 34.0f);
        m.reportDoneBtnContent = D2D1::RectF(18.0f + rBtnW + 10.0f, rBtnY, 18.0f + rBtnW * 2.0f + 10.0f, rBtnY + 34.0f);

        const float detTop = m.reportLeftCardContent.bottom + 12.0f;
        const size_t detCount = report_.details.size();
        const size_t detRows = detCount > 0u ? ((detCount + 1u) / 2u) : 1u;
        const float detBodyH = static_cast<float>(detRows) * kDetailRowH +
                               static_cast<float>(detRows > 0u ? (detRows - 1u) : 0u) * 8.0f;
        const float detH = 44.0f + detBodyH + 14.0f;
        m.reportDetailsCardContent = D2D1::RectF(0.0f, detTop, vpW, detTop + detH);

        m.contentHeight = m.reportDetailsCardContent.bottom + kScrollBottomPad;
    }

    const float vpH = m.scrollViewport.bottom - m.scrollViewport.top;
    m.maxScroll = (std::max)(0.0f, m.contentHeight - vpH);

    // 3. Slim Scrollbar aligned to right edge of contentBounds
    const float trackTop = m.scrollViewport.top + 2.0f;
    const float trackBottom = (std::max)(trackTop + 40.0f, m.scrollViewport.bottom - 4.0f);
    const float trackRight = x1 - 2.0f;
    const float trackLeft = trackRight - kScrollbarWidth;
    m.scrollTrackRect = D2D1::RectF(trackLeft, trackTop, trackRight, trackBottom);

    if (m.maxScroll > 0.5f) {
        const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float visRatio = (std::clamp)(vpH / (std::max)(1.0f, m.contentHeight), 0.14f, 1.0f);
        const float thumbH = (std::max)(34.0f, trackH * visRatio);
        const float ratio = (std::clamp)(scroll_.CurrentY() / m.maxScroll, 0.0f, 1.0f);
        const float thumbTop = m.scrollTrackRect.top + (trackH - thumbH) * ratio;
        m.scrollThumbRect = D2D1::RectF(trackLeft, thumbTop, trackRight, thumbTop + thumbH);
    }

    return m;
}

CleanerSubView::HitTarget CleanerSubView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (x < 0.0f || y < 0.0f) {
        return {};
    }

    if (draw::PointInRect(x, y, m.btnReminderRect)) {
        return {HitKind::BtnReminder, 0};
    }
    if (draw::PointInRect(x, y, m.btnScanDeepRect)) {
        return {HitKind::BtnScanDeep, 0};
    }

    if (!showReport_) {
        if (IsVisualScanning() && draw::PointInRect(x, y, m.btnCancelScanRect)) {
            return {HitKind::BtnCancelScan, 0};
        }
        if (draw::PointInRect(x, y, m.btnSelectSafeRect)) {
            return {HitKind::BtnSelectSafe, 0};
        }
        if (draw::PointInRect(x, y, m.btnDeselectAllRect)) {
            return {HitKind::BtnDeselectAll, 0};
        }
        if (draw::PointInRect(x, y, m.btnCleanNowRect)) {
            return {HitKind::BtnCleanNow, 0};
        }
    }

    if (m.maxScroll > 0.5f) {
        const D2D1_RECT_F hitThumb = D2D1::RectF(
            m.scrollThumbRect.left - 5.0f, m.scrollThumbRect.top, m.scrollThumbRect.right + 4.0f, m.scrollThumbRect.bottom);
        if (draw::PointInRect(x, y, hitThumb)) {
            return {HitKind::ScrollbarThumb, 0};
        }
        const D2D1_RECT_F hitTrack = D2D1::RectF(
            m.scrollTrackRect.left - 5.0f, m.scrollTrackRect.top, m.scrollTrackRect.right + 4.0f, m.scrollTrackRect.bottom);
        if (draw::PointInRect(x, y, hitTrack)) {
            return {HitKind::ScrollbarTrack, 0};
        }
    }

    if (draw::PointInRect(x, y, m.scrollViewport)) {
        const float scrollY = scroll_.CurrentY();
        if (!showReport_) {
            for (size_t i = 0; i < m.itemSlots.size(); ++i) {
                const ItemRowSlot& s = m.itemSlots[i];
                const D2D1_RECT_F r = D2D1::RectF(
                    m.scrollViewport.left + s.contentX,
                    m.scrollViewport.top + s.contentY - scrollY,
                    m.scrollViewport.left + s.contentX + s.width,
                    m.scrollViewport.top + s.contentY - scrollY + s.height
                );
                if (draw::PointInRect(x, y, r)) {
                    return {HitKind::ItemRow, static_cast<int>(s.itemIndex)};
                }
            }
        } else {
            auto toScreen = [&](const D2D1_RECT_F& c) {
                return D2D1::RectF(
                    m.scrollViewport.left + c.left,
                    m.scrollViewport.top + c.top - scrollY,
                    m.scrollViewport.left + c.right,
                    m.scrollViewport.top + c.bottom - scrollY
                );
            };
            if (draw::PointInRect(x, y, toScreen(m.reportRescanBtnContent))) {
                return {HitKind::ReportBtnRescan, 0};
            }
            if (draw::PointInRect(x, y, toScreen(m.reportDoneBtnContent))) {
                return {HitKind::ReportBtnDone, 0};
            }
        }
    }

    return {};
}

void CleanerSubView::Render(const UiResources& ui, const D2D1_RECT_F& contentBounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    lastBounds_ = contentBounds;
    hasLastBounds_ = true;

    EnsureDeviceResources(ui);
    EnsureIndependentResources(ui);
    icons::EnsureResources(ui.factory);

    LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);
    if (m.maxScroll > 0.5f) {
        const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float vpH = m.scrollViewport.bottom - m.scrollViewport.top;
        const float visRatio = (std::clamp)(vpH / (std::max)(1.0f, m.contentHeight), 0.14f, 1.0f);
        const float thumbH = (std::max)(34.0f, trackH * visRatio);
        const float ratio = (std::clamp)(scroll_.SnappedY(ui.dpiScale) / m.maxScroll, 0.0f, 1.0f);
        const float thumbTop = m.scrollTrackRect.top + (trackH - thumbH) * ratio;
        m.scrollThumbRect = D2D1::RectF(
            m.scrollTrackRect.left, thumbTop, m.scrollTrackRect.right, thumbTop + thumbH);
    }

    RenderHeader(ui, m);
    if (!showReport_) {
        RenderSummaryStrip(ui, m);
        RenderChecklistState(ui, m);
    } else {
        RenderReportState(ui, m);
    }
    RenderBottomFade(ui, m);
    RenderScrollbar(ui, m);
}

void CleanerSubView::RenderHeader(const UiResources& ui, const LayoutMetrics& m) const {
    const float textRight = (std::max)(m.headerRect.left + 180.0f, m.btnReminderRect.left - 12.0f);

    draw::DrawTextClipped(
        ui,
        L"Dọn dẹp chuyên sâu",
        fmtTitle20_ ? fmtTitle20_ : ui.fontTitle,
        D2D1::RectF(m.headerRect.left, m.headerRect.top, textRight, m.headerRect.top + 28.0f),
        Theme::TITLE_GENZ,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    draw::DrawTextEllipsis(
        ui,
        L"Quét tệp tạm, bộ nhớ đệm và giải phóng dung lượng ổ đĩa an toàn.",
        ui.fontSmall,
        D2D1::RectF(m.headerRect.left, m.headerRect.top + 29.0f, textRight, m.headerRect.bottom),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // Toggle pill: "Nhắc dọn"
    {
        const D2D1_RECT_F& r = m.btnReminderRect;
        const bool hov = (hover_.kind == HitKind::BtnReminder);
        const D2D1_COLOR_F bg = cleanReminderEnabled_
            ? (hov ? Theme::BTN_SEC_HOVER_BG : Theme::HEADER_PILL_BG)
            : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD);
        const D2D1_COLOR_F bd = cleanReminderEnabled_
            ? Theme::HEADER_PILL_BORDER
            : (hov ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);
        draw::FillRoundRect(ui, r, 9.0f, bg);
        draw::DrawRoundRect(ui, r, 9.0f, bd, 1.0f);

        const float cy = (r.top + r.bottom) * 0.5f;
        const D2D1_COLOR_F dotCol = cleanReminderEnabled_ ? Theme::TURBO_DOT_ACTIVE : Theme::EMU_DISCONNECTED_DOT;
        draw::FillCircle(ui, r.left + 14.0f, cy, 3.5f, dotCol);

        draw::DrawTextClipped(
            ui,
            L"Nhắc dọn",
            ui.fontSmall,
            D2D1::RectF(r.left + 22.0f, r.top, r.right - 6.0f, r.bottom),
            cleanReminderEnabled_ ? Theme::HEADER_PILL_TEXT : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // Button: "Quét sâu" (Tactile Ice-Blue with vector search icon)
    {
        const D2D1_RECT_F& r = m.btnScanDeepRect;
        const bool disabled = IsVisualScanning() || cleaning_;
        const bool hov = !disabled && (hover_.kind == HitKind::BtnScanDeep);
        const bool prs = !disabled && (pressed_.kind == HitKind::BtnScanDeep);

        D2D1_COLOR_F txtCol = Theme::TURBO_PURGE_ICE_TEXT;
        if (disabled) {
            draw::FillRoundRect(ui, r, 9.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, r, 9.0f, Theme::BORDER_DEFAULT, 1.0f);
            txtCol = Theme::TEXT_MUTED;
        } else if (prs) {
            draw::FillRoundRect(ui, r, 9.0f, Theme::TURBO_PURGE_ICE_PRESSED_BG);
            draw::DrawRoundRect(ui, r, 9.0f, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.2f);
            txtCol = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
        } else if (hov) {
            FillRoundRectVertCached(ui, brIceBtnHover_, r, 9.0f, Theme::TURBO_PURGE_ICE_HOVER_TOP);
            draw::DrawRoundRect(ui, r, 9.0f, Theme::TURBO_PURGE_ICE_HOVER_BORDER, 1.2f);
            draw::DrawLine(ui, r.left + 9.0f, r.top + 1.0f, r.right - 9.0f, r.top + 1.0f, Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
            txtCol = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
        } else {
            FillRoundRectVertCached(ui, brIceBtn_, r, 9.0f, Theme::TURBO_PURGE_ICE_TOP);
            draw::DrawRoundRect(ui, r, 9.0f, Theme::TURBO_PURGE_ICE_BORDER, 1.2f);
            draw::DrawLine(ui, r.left + 9.0f, r.top + 1.0f, r.right - 9.0f, r.top + 1.0f, Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
        }

        const float cyBtn = (r.top + r.bottom) * 0.5f;
        const D2D1_RECT_F iconR = D2D1::RectF(r.left + 11.0f, cyBtn - 6.5f, r.left + 24.0f, cyBtn + 6.5f);
        icons::DrawTweakIcon(ui, IconType::Search, iconR, txtCol, 1.55f);

        draw::DrawTextClipped(
            ui,
            IsVisualScanning() ? L"Đang quét..." : L"Quét sâu",
            ui.fontSmall,
            D2D1::RectF(r.left + 27.0f, r.top, r.right - 8.0f, r.bottom),
            txtCol,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }
}

void CleanerSubView::RenderSummaryStrip(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& sr = m.summaryRect;
    DrawCardElevationShadow(ui, sr, kCardRadius);
    FillRoundRectVertCached(ui, brCardBg_, sr, kCardRadius, Theme::BG_CARD);
    draw::DrawRoundRect(ui, sr, kCardRadius, Theme::TURBO_CARD20_BORDER, 1.0f);
    DrawTechBrackets(ui, sr, 6.0f, 7.0f, Theme::TECH_BRACKET_IDLE);

    uint64_t selBytes = 0;
    uint64_t selFiles = 0;
    int selCount = 0;
    for (const auto& it : items_) {
        if (it.selected) {
            selBytes += it.scannedBytes;
            selFiles += it.scannedFiles;
            ++selCount;
        }
    }

    const float leftX = sr.left + 16.0f;
    const bool visualScan = IsVisualScanning();
    const float leftRight = visualScan
        ? (std::max)(leftX + 120.0f, m.btnCancelScanRect.left - 14.0f)
        : (std::max)(leftX + 120.0f, m.btnSelectSafeRect.left - 12.0f);

    if (visualScan) {
        const float rawPct = std::clamp(scanAnimElapsed_ / kScanVisualDurationSec, 0.04f, 1.0f);
        const float progress = (!scanning_ && hasPendingItems_)
            ? rawPct
            : (std::min)(0.94f, rawPct);
        const int pctInt = static_cast<int>(std::lround(progress * 100.0f));
        static constexpr std::array<const wchar_t*, 4> kPhaseLabels = {
            L"Hệ thống Windows & Tệp tạm",
            L"Trình duyệt & Dữ liệu ứng dụng",
            L"Shader & Bộ nhớ đệm GPU",
            L"Nhật ký & Tệp Dump lỗi"
        };
        const size_t phaseIdx = (std::min<size_t>)(3u, static_cast<size_t>(progress * 4.0f));
        const std::wstring headline =
            std::wstring(L"Đang quét: ") + kPhaseLabels[phaseIdx] + L" (" + std::to_wstring(pctInt) + L"%)";
        draw::DrawTextEllipsis(
            ui,
            headline,
            fmtSemi135_ ? fmtSemi135_ : ui.fontCardTitle,
            D2D1::RectF(leftX, sr.top + 9.0f, leftRight, sr.top + 31.0f),
            Theme::CLEAN_FREED_BLUE,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        const D2D1_RECT_F trackR = D2D1::RectF(leftX, sr.top + 38.0f, leftRight, sr.top + 46.0f);
        draw::FillRoundRect(ui, trackR, 4.0f, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, trackR, 4.0f, Theme::BORDER_DEFAULT, 1.0f);
        const float fillW = (std::max)(8.0f, (trackR.right - trackR.left) * progress);
        const D2D1_RECT_F fillR = D2D1::RectF(trackR.left, trackR.top, (std::min)(trackR.right, trackR.left + fillW), trackR.bottom);
        draw::FillRoundRect(ui, fillR, 4.0f, Theme::GetActiveTheme().accent);

        draw::DrawSecondaryButton(
            ui,
            m.btnCancelScanRect,
            L"Hủy quét",
            hover_.kind == HitKind::BtnCancelScan,
            pressed_.kind == HitKind::BtnCancelScan,
            9.0f
        );
        return;
    } else if (cleaning_) {
        draw::DrawTextClipped(
            ui,
            L"Đang dọn dẹp an toàn...",
            fmtSum18_ ? fmtSum18_ : ui.fontHeading,
            D2D1::RectF(leftX, sr.top + 10.0f, leftRight, sr.top + 34.0f),
            Theme::CLEAN_FREED_BLUE,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        draw::DrawTextEllipsis(
            ui,
            L"Đang xóa các mục đã chọn — tệp đang được mở sẽ tự động bỏ qua.",
            fmtSmall115_ ? fmtSmall115_ : ui.fontSmall,
            D2D1::RectF(leftX, sr.top + 36.0f, leftRight, sr.bottom - 8.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    } else {
        const std::wstring sizeStr = DeepCleanerEngine::FormatBytesHuman(selBytes);
        const float sizeW = draw::MeasureTextWidth(ui, sizeStr, fmtSum18_ ? fmtSum18_ : ui.fontHeading, 180.0f);
        draw::DrawTextClipped(
            ui,
            sizeStr,
            fmtSum18_ ? fmtSum18_ : ui.fontHeading,
            D2D1::RectF(leftX, sr.top + 10.0f, (std::min)(leftRight, leftX + sizeW + 4.0f), sr.top + 34.0f),
            Theme::CLEAN_FREED_BLUE,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        if (leftX + sizeW + 14.0f < leftRight) {
            draw::DrawTextEllipsis(
                ui,
                L"có thể giải phóng",
                ui.fontSmall,
                D2D1::RectF(leftX + sizeW + 10.0f, sr.top + 12.0f, leftRight, sr.top + 34.0f),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        }

        const std::wstring meta =
            FormatCountWithCommas(selFiles) + L" tệp • Đã chọn " +
            std::to_wstring(selCount) + L"/" + std::to_wstring(items_.size()) + L" mục";
        draw::DrawTextEllipsis(
            ui,
            meta,
            fmtSmall115_ ? fmtSmall115_ : ui.fontSmall,
            D2D1::RectF(leftX, sr.top + 36.0f, leftRight, sr.bottom - 8.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    const bool busy = IsVisualScanning() || cleaning_;

    // Secondary buttons: "Chọn mục an toàn" & "Bỏ chọn"
    draw::DrawSecondaryButton(
        ui,
        m.btnSelectSafeRect,
        L"Chọn mục an toàn",
        !busy && hover_.kind == HitKind::BtnSelectSafe,
        !busy && pressed_.kind == HitKind::BtnSelectSafe,
        9.0f
    );
    draw::DrawSecondaryButton(
        ui,
        m.btnDeselectAllRect,
        L"Bỏ chọn",
        !busy && hover_.kind == HitKind::BtnDeselectAll,
        !busy && pressed_.kind == HitKind::BtnDeselectAll,
        9.0f
    );

    // Primary Sky-Blue CTA: "Dọn dẹp ngay"
    {
        const D2D1_RECT_F& br = m.btnCleanNowRect;
        const bool canClean = !busy && (selCount > 0);
        const bool hov = canClean && (hover_.kind == HitKind::BtnCleanNow);
        const bool prs = canClean && (pressed_.kind == HitKind::BtnCleanNow);

        if (!canClean) {
            draw::FillRoundRect(ui, br, 9.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, br, 9.0f, Theme::BORDER_DEFAULT, 1.0f);
            draw::DrawTextClipped(
                ui,
                cleaning_ ? L"Đang dọn..." : L"Dọn dẹp ngay",
                ui.fontSmall,
                br,
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        } else {
            if (prs) {
                draw::FillRoundRect(ui, br, 9.0f, Theme::BTN_PRIMARY_PRESSED_BOTTOM);
            } else {
                FillRoundRectVertCached(
                    ui,
                    hov ? brPrimaryBtnHover_ : brPrimaryBtn_,
                    br,
                    9.0f,
                    hov ? Theme::BTN_PRIMARY_HOVER_TOP : Theme::BTN_PRIMARY_TOP
                );
            }
            draw::DrawLine(ui, br.left + 9.0f, br.top + 1.0f, br.right - 9.0f, br.top + 1.0f, Theme::TURBO_BTN_TOP_SHEEN, 1.0f);
            draw::DrawTextClipped(
                ui,
                L"Dọn dẹp ngay",
                ui.fontSmall,
                br,
                Theme::TEXT_ON_ACCENT,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        }
    }
}

void CleanerSubView::RenderItemIcon(const UiResources& ui,
                                    const CleanItemSpec& item,
                                    const D2D1_RECT_F& iconRect,
                                    const D2D1_COLOR_F& color) const noexcept {
    if (item.id == "sys_recycle") {
        if (geoTrashBin_) {
            DrawNormalizedGeo(ui, geoTrashBin_, strokeRound_, iconRect, color, 1.55f);
        } else {
            icons::DrawTweakIcon(ui, IconType::Wrench, iconRect, color, 1.55f);
        }
        return;
    }
    if (item.id == "sys_prefetch") {
        // Explicit rule: Clock/Chip icon, NEVER lightning!
        icons::DrawTweakIcon(ui, IconType::Clock, iconRect, color, 1.55f);
        return;
    }
    if (item.id == "sys_temp") {
        icons::DrawTweakIcon(ui, IconType::HardDrive, iconRect, color, 1.55f);
    } else if (item.id == "sys_wu_cache") {
        icons::DrawTweakIcon(ui, IconType::Layers, iconRect, color, 1.55f);
    } else if (item.id == "sys_thumbs") {
        icons::DrawTweakIcon(ui, IconType::Monitor, iconRect, color, 1.55f);
    } else if (item.id == "sys_win_logs") {
        icons::DrawTweakIcon(ui, IconType::Layout, iconRect, color, 1.55f);
    } else if (item.id == "sys_minidump") {
        icons::DrawTweakIcon(ui, IconType::Cpu, iconRect, color, 1.55f);
    } else if (item.id == "sys_wer") {
        icons::DrawTweakIcon(ui, IconType::Shield, iconRect, color, 1.55f);
    } else if (item.id == "app_shader") {
        icons::DrawTweakIcon(ui, IconType::Gauge, iconRect, color, 1.55f);
    } else if (item.id == "app_browsers") {
        icons::DrawTweakIcon(ui, IconType::Globe, iconRect, color, 1.55f);
    } else if (item.id == "app_popular") {
        icons::DrawTweakIcon(ui, IconType::Apps, iconRect, color, 1.55f);
    } else if (item.id == "app_3p_logs") {
        icons::DrawTweakIcon(ui, IconType::Sliders, iconRect, color, 1.55f);
    } else {
        icons::DrawTweakIcon(ui, IconType::EyeOff, iconRect, color, 1.55f);
    }
}

void CleanerSubView::RenderChecklistState(const UiResources& ui, const LayoutMetrics& m) const {
    const float scrollY = scroll_.SnappedY(ui.dpiScale);
    ui.rt->PushAxisAlignedClip(m.scrollViewport, D2D1_ANTIALIAS_MODE_ALIASED);
    {
        draw::ScopedScrollTextMode scrollMode(ui, scroll_.IsAnimating());
        const UiResources scrollUi = scrollMode.MakeUi(ui);

        // 1. Render the 3 white Group Cards (viewport-culled)
        for (const auto& grp : m.groups) {
            const float top = m.scrollViewport.top + grp.contentY - scrollY;
            const float bottom = top + grp.height;
            if (bottom < m.scrollViewport.top - 4.0f || top > m.scrollViewport.bottom + 4.0f) {
                continue;
            }
            const D2D1_RECT_F cardR = D2D1::RectF(m.scrollViewport.left, top, m.scrollViewport.right, bottom);
            DrawCardElevationShadow(scrollUi, cardR, kCardRadius);
            FillRoundRectVertCached(scrollUi, brCardBg_, cardR, kCardRadius, Theme::BG_CARD);
            draw::DrawRoundRect(scrollUi, cardR, kCardRadius, Theme::TURBO_CARD20_BORDER, 1.0f);

            // Group card header
            const float divY = top + kGroupHeaderH;
            draw::DrawLine(scrollUi, cardR.left + 1.0f, divY, cardR.right - 1.0f, divY, Theme::ROW_DIVIDER, 1.0f);

            const std::wstring_view title = GroupTitle(grp.group);
            const float titleW = draw::MeasureTextWidth(scrollUi, title, fmtSemi135_ ? fmtSemi135_ : scrollUi.fontCardTitle, 260.0f);
            draw::DrawTextEllipsis(
                scrollUi,
                title,
                fmtSemi135_ ? fmtSemi135_ : scrollUi.fontCardTitle,
                D2D1::RectF(cardR.left + 14.0f, top, (std::min)(cardR.right - 180.0f, cardR.left + 14.0f + titleW + 6.0f), divY),
                Theme::TITLE_GENZ,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );

            // Subtle item count pill next to group title
            const std::wstring cntText = std::to_wstring(grp.itemCount) + L" mục";
            const D2D1_RECT_F cntPill = D2D1::RectF(
                cardR.left + 22.0f + titleW, top + 9.0f, cardR.left + 22.0f + titleW + 48.0f, divY - 9.0f);
            draw::DrawPastelBadge(
                scrollUi,
                cntPill,
                cntText,
                Theme::BG_SURFACE_SUBTLE,
                Theme::TEXT_SECONDARY,
                6.0f
            );

            // Group total scanned size on right
            const std::wstring grpSizeStr = IsVisualScanning() ? L"..." : DeepCleanerEngine::FormatBytesHuman(grp.groupBytes);
            draw::DrawTextClipped(
                scrollUi,
                grpSizeStr,
                scrollUi.fontSmall,
                D2D1::RectF(cardR.right - 120.0f, top, cardR.right - 14.0f, divY),
                grp.groupBytes > 0 ? Theme::ACCENT_TEXT : Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_TRAILING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        }

        // 2. Render all 13 compact selectable Item Rows (viewport-culled)
        for (const auto& slot : m.itemSlots) {
            const float top = m.scrollViewport.top + slot.contentY - scrollY;
            const float bottom = top + slot.height;
            if (bottom < m.scrollViewport.top - 4.0f || top > m.scrollViewport.bottom + 4.0f) {
                continue;
            }
            const CleanItemSpec& item = items_[slot.itemIndex];
            const D2D1_RECT_F rowR = D2D1::RectF(
                m.scrollViewport.left + slot.contentX,
                top,
                m.scrollViewport.left + slot.contentX + slot.width,
                bottom
            );
            const bool hov = (!IsVisualScanning() && !cleaning_ &&
                              hover_.kind == HitKind::ItemRow &&
                              hover_.index == static_cast<int>(slot.itemIndex));

            const D2D1_COLOR_F rowBg = item.selected
                ? Theme::POWER_SEL_BG
                : (hov ? Theme::ROW_HOVER : Theme::BG_CARD);
            const D2D1_COLOR_F rowBd = item.selected
                ? Theme::HEADER_PILL_BORDER
                : (hov ? Theme::BORDER_ACTIVE : Theme::ROW_DIVIDER);
            draw::FillRoundRect(scrollUi, rowR, 10.0f, rowBg);
            draw::DrawRoundRect(scrollUi, rowR, 10.0f, rowBd, 1.0f);

            // VOLT AERO-TECH 3px rounded vertical indicator bar on left when checked
            if (item.selected) {
                const D2D1_RECT_F barR = D2D1::RectF(rowR.left + 2.0f, rowR.top + 8.0f, rowR.left + 5.0f, rowR.bottom - 8.0f);
                draw::FillRoundRect(scrollUi, barR, 1.5f, Theme::VERTICAL_BAR_ACTIVE);
            }

            const float cy = (rowR.top + rowR.bottom) * 0.5f;

            // Checkbox (16x16)
            const D2D1_RECT_F chkR = D2D1::RectF(rowR.left + 12.0f, cy - 8.0f, rowR.left + 28.0f, cy + 8.0f);
            DrawCheckbox(scrollUi, chkR, item.selected, hov);

            // Vector icon (16x16, ZERO lightning)
            const D2D1_RECT_F icoR = D2D1::RectF(chkR.right + 10.0f, cy - 8.0f, chkR.right + 26.0f, cy + 8.0f);
            const D2D1_COLOR_F icoCol = item.selected ? Theme::TURBO_PURGE_ICE_ICON : Theme::TEXT_SECONDARY;
            RenderItemIcon(scrollUi, item, icoR, icoCol);

            // Right-aligned scanned size
            const std::wstring sizeStr = IsVisualScanning() ? L"..." : DeepCleanerEngine::FormatBytesHuman(item.scannedBytes);
            const float sizeBoxW = 74.0f;
            const D2D1_RECT_F sizeR = D2D1::RectF(rowR.right - 12.0f - sizeBoxW, rowR.top, rowR.right - 12.0f, rowR.bottom);
            draw::DrawTextClipped(
                scrollUi,
                sizeStr,
                scrollUi.fontSmall,
                sizeR,
                (!IsVisualScanning() && item.scannedBytes > 0) ? Theme::CLEAN_FREED_BLUE : Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_TRAILING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );

            // Optional caution pill (for acct_sessions) placed to the left of sizeR
            float titleRight = sizeR.left - 8.0f;
            if (item.hasCautionBadge && !item.cautionText.empty()) {
                const float textW = draw::MeasureTextWidth(scrollUi, item.cautionText, scrollUi.fontBadge, 200.0f);
                const float pillW = (std::min)(196.0f, (std::max)(118.0f, textW + 28.0f));
                const D2D1_RECT_F pillR = D2D1::RectF(titleRight - pillW, cy - 10.5f, titleRight, cy + 10.5f);
                if (pillR.left > icoR.right + 120.0f) {
                    draw::FillRoundRect(scrollUi, pillR, 6.0f, Theme::RISK_WARN_BG);
                    draw::DrawRoundRect(scrollUi, pillR, 6.0f, Theme::VSS_BADGE_BORDER, 1.0f);
                    icons::DrawWarnTriangleMini(
                        scrollUi,
                        D2D1::RectF(pillR.left + 6.0f, cy - 5.5f, pillR.left + 17.0f, cy + 5.5f),
                        Theme::RISK_WARN_TEXT
                    );
                    draw::DrawTextEllipsis(
                        scrollUi,
                        item.cautionText,
                        scrollUi.fontBadge,
                        D2D1::RectF(pillR.left + 19.0f, pillR.top, pillR.right - 6.0f, pillR.bottom),
                        Theme::RISK_WARN_TEXT,
                        DWRITE_TEXT_ALIGNMENT_CENTER,
                        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                    );
                    titleRight = pillR.left - 10.0f;
                }
            }

            // Title (fmtSemi125_ has ellipsis trimming sign attached)
            const D2D1_RECT_F titleR = D2D1::RectF(icoR.right + 9.0f, rowR.top, (std::max)(icoR.right + 40.0f, titleRight), rowR.bottom);
            draw::DrawTextClipped(
                scrollUi,
                item.title,
                fmtSemi125_ ? fmtSemi125_ : scrollUi.fontBody,
                titleR,
                Theme::CARD_BENTO_TITLE,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        }
    }

    ui.rt->PopAxisAlignedClip();
}

void CleanerSubView::RenderReportState(const UiResources& ui, const LayoutMetrics& m) const {
    const float scrollY = scroll_.SnappedY(ui.dpiScale);
    auto toScreen = [&](const D2D1_RECT_F& c) {
        return D2D1::RectF(
            m.scrollViewport.left + c.left,
            m.scrollViewport.top + c.top - scrollY,
            m.scrollViewport.left + c.right,
            m.scrollViewport.top + c.bottom - scrollY
        );
    };
    auto inVp = [&](const D2D1_RECT_F& r) noexcept {
        return r.bottom >= m.scrollViewport.top - 4.0f && r.top <= m.scrollViewport.bottom + 4.0f;
    };

    ui.rt->PushAxisAlignedClip(m.scrollViewport, D2D1_ANTIALIAS_MODE_ALIASED);
    {
        draw::ScopedScrollTextMode scrollMode(ui, scroll_.IsAnimating());
        const UiResources scrollUi = scrollMode.MakeUi(ui);

        // 1. Left Summary Card ("Bạn vừa giải phóng")
        const D2D1_RECT_F lc = toScreen(m.reportLeftCardContent);
        if (inVp(lc)) {
            DrawCardElevationShadow(scrollUi, lc, kCardRadius);
            FillRoundRectVertCached(scrollUi, brCardBg_, lc, kCardRadius, Theme::BG_CARD);
            draw::DrawRoundRect(scrollUi, lc, kCardRadius, Theme::TURBO_CARD20_BORDER, 1.0f);
            DrawTechBrackets(scrollUi, lc, 8.0f, 10.0f, Theme::TECH_BRACKET_IDLE);

            const float lx = lc.left + 18.0f;
            const float lr = lc.right - 18.0f;

            draw::DrawTextClipped(
                scrollUi,
                L"Bạn vừa giải phóng",
                fmtSemi135_ ? fmtSemi135_ : scrollUi.fontCardTitle,
                D2D1::RectF(lx, lc.top + 16.0f, lr, lc.top + 36.0f),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );

            const std::wstring heroVal = DeepCleanerEngine::FormatBytesHuman(report_.totalFreedBytes);
            draw::DrawTextClipped(
                scrollUi,
                heroVal,
                fmtHero30_ ? fmtHero30_ : scrollUi.fontHeroNum,
                D2D1::RectF(lx, lc.top + 40.0f, lr, lc.top + 80.0f),
                Theme::CLEAN_FREED_BLUE,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );

            const std::wstring sub =
                L"Đã dọn " + std::to_wstring(report_.itemsCleanedCount) +
                L" mục đã chọn • Tệp đang dùng được bỏ qua an toàn.";
            draw::DrawTextEllipsis(
                scrollUi,
                sub,
                scrollUi.fontSmall,
                D2D1::RectF(lx, lc.top + 84.0f, lr, lc.top + 124.0f),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
                true
            );

            // "Quét lại" (Tactile Ice-Blue) + "Xong" (Secondary)
            const D2D1_RECT_F rRescan = toScreen(m.reportRescanBtnContent);
            const bool resHov = !scanning_ && hover_.kind == HitKind::ReportBtnRescan;
            const bool resPrs = !scanning_ && pressed_.kind == HitKind::ReportBtnRescan;
            if (resPrs) {
                draw::FillRoundRect(scrollUi, rRescan, 9.0f, Theme::TURBO_PURGE_ICE_PRESSED_BG);
                draw::DrawRoundRect(scrollUi, rRescan, 9.0f, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.2f);
            } else {
                FillRoundRectVertCached(
                    scrollUi,
                    resHov ? brIceBtnHover_ : brIceBtn_,
                    rRescan,
                    9.0f,
                    resHov ? Theme::TURBO_PURGE_ICE_HOVER_TOP : Theme::TURBO_PURGE_ICE_TOP
                );
                draw::DrawRoundRect(
                    scrollUi, rRescan, 9.0f,
                    resHov ? Theme::TURBO_PURGE_ICE_HOVER_BORDER : Theme::TURBO_PURGE_ICE_BORDER, 1.2f);
                draw::DrawLine(
                    scrollUi, rRescan.left + 9.0f, rRescan.top + 1.0f, rRescan.right - 9.0f, rRescan.top + 1.0f,
                    Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
            }
            draw::DrawTextClipped(
                scrollUi,
                L"Quét lại",
                scrollUi.fontSmall,
                rRescan,
                resHov ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );

            const D2D1_RECT_F rDone = toScreen(m.reportDoneBtnContent);
            draw::DrawSecondaryButton(
                scrollUi,
                rDone,
                L"Xong",
                hover_.kind == HitKind::ReportBtnDone,
                pressed_.kind == HitKind::ReportBtnDone,
                9.0f
            );
        }

        // 2. Right Disk Comparison Card ("Ổ đĩa OS (C:)")
        const D2D1_RECT_F rc = toScreen(m.reportRightCardContent);
        if (inVp(rc)) {
            DrawCardElevationShadow(scrollUi, rc, kCardRadius);
            FillRoundRectVertCached(scrollUi, brCardBg_, rc, kCardRadius, Theme::BG_CARD);
            draw::DrawRoundRect(scrollUi, rc, kCardRadius, Theme::TURBO_CARD20_BORDER, 1.0f);

            const float rx = rc.left + 18.0f;
            const float rr = rc.right - 18.0f;

            draw::DrawTextClipped(
                scrollUi,
                L"Ổ đĩa OS (C:)",
                fmtSemi135_ ? fmtSemi135_ : scrollUi.fontCardTitle,
                D2D1::RectF(rx, rc.top + 16.0f, rr, rc.top + 36.0f),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );

            const uint64_t osDelta = (report_.osFreeAfterBytes > report_.osFreeBeforeBytes)
                ? (report_.osFreeAfterBytes - report_.osFreeBeforeBytes)
                : report_.totalFreedBytes;
            const std::wstring gainStr = L"+" + DeepCleanerEngine::FormatBytesHuman(osDelta);
            const float gainW = draw::MeasureTextWidth(scrollUi, gainStr, fmtGain22_ ? fmtGain22_ : scrollUi.fontMetric, 160.0f);
            draw::DrawTextClipped(
                scrollUi,
                gainStr,
                fmtGain22_ ? fmtGain22_ : scrollUi.fontMetric,
                D2D1::RectF(rx, rc.top + 38.0f, (std::min)(rr, rx + gainW + 4.0f), rc.top + 68.0f),
                Theme::CLEAN_GAIN_GREEN,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
            if (rx + gainW + 12.0f < rr) {
                draw::DrawTextEllipsis(
                    scrollUi,
                    L"dung lượng trống tăng thêm sau khi dọn",
                    fmtSmall115_ ? fmtSmall115_ : scrollUi.fontSmall,
                    D2D1::RectF(rx + gainW + 10.0f, rc.top + 43.0f, rr, rc.top + 66.0f),
                    Theme::TEXT_SECONDARY,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
            }

            const double totalD = (report_.osTotalBytes > 0) ? static_cast<double>(report_.osTotalBytes) : 1.0;
            const float usedBeforeRatio = static_cast<float>((std::clamp)(
                (report_.osTotalBytes > report_.osFreeBeforeBytes)
                    ? (static_cast<double>(report_.osTotalBytes - report_.osFreeBeforeBytes) / totalD)
                    : 0.0,
                0.0, 1.0));
            const float usedAfterRatio = static_cast<float>((std::clamp)(
                (report_.osTotalBytes > report_.osFreeAfterBytes)
                    ? (static_cast<double>(report_.osTotalBytes - report_.osFreeAfterBytes) / totalD)
                    : 0.0,
                0.0, 1.0));

            auto drawCompBar = [&](float topY, std::wstring_view label, uint64_t freeBytes, float usedRatio) {
                draw::DrawTextClipped(
                    scrollUi, label, fmtSmall115_ ? fmtSmall115_ : scrollUi.fontSmall,
                    D2D1::RectF(rx, topY, rx + 140.0f, topY + 16.0f),
                    Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                draw::DrawTextClipped(
                    scrollUi, L"Còn trống " + FormatGb1Dec(freeBytes), fmtSmall115_ ? fmtSmall115_ : scrollUi.fontSmall,
                    D2D1::RectF(rx + 140.0f, topY, rr, topY + 16.0f),
                    Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

                const D2D1_RECT_F track = D2D1::RectF(rx, topY + 20.0f, rr, topY + 30.0f);
                draw::FillRoundRect(scrollUi, track, 5.0f, Theme::CLEAN_BAR_FREE);
                const float usedW = (track.right - track.left) * usedRatio;
                if (usedW > 2.0f) {
                    const D2D1_RECT_F usedR = D2D1::RectF(track.left, track.top, track.left + usedW, track.bottom);
                    draw::FillRoundRect(scrollUi, usedR, 5.0f, Theme::CLEAN_BAR_USED);
                }
            };

            drawCompBar(rc.top + 78.0f, L"Trước khi dọn", report_.osFreeBeforeBytes, usedBeforeRatio);
            drawCompBar(rc.top + 118.0f, L"Sau khi dọn", report_.osFreeAfterBytes, usedAfterRatio);

            // Compact legend at card bottom
            const float legY = rc.bottom - 18.0f;
            draw::FillCircle(scrollUi, rx + 5.0f, legY, 4.0f, Theme::CLEAN_BAR_USED);
            draw::DrawTextClipped(
                scrollUi, L"Đã dùng", fmtSmall115_ ? fmtSmall115_ : scrollUi.fontSmall,
                D2D1::RectF(rx + 14.0f, legY - 8.0f, rx + 82.0f, legY + 8.0f),
                Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            draw::FillCircle(scrollUi, rx + 92.0f, legY, 4.0f, Theme::CLEAN_BAR_FREE);
            draw::DrawTextClipped(
                scrollUi, L"Còn trống", fmtSmall115_ ? fmtSmall115_ : scrollUi.fontSmall,
                D2D1::RectF(rx + 101.0f, legY - 8.0f, rx + 184.0f, legY + 8.0f),
                Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        // 3. Bottom Card ("Chi tiết đã dọn", viewport-culled)
        const D2D1_RECT_F dc = toScreen(m.reportDetailsCardContent);
        if (inVp(dc)) {
            DrawCardElevationShadow(scrollUi, dc, kCardRadius);
            FillRoundRectVertCached(scrollUi, brCardBg_, dc, kCardRadius, Theme::BG_CARD);
            draw::DrawRoundRect(scrollUi, dc, kCardRadius, Theme::TURBO_CARD20_BORDER, 1.0f);

            const float divY = dc.top + 38.0f;
            draw::DrawLine(scrollUi, dc.left + 1.0f, divY, dc.right - 1.0f, divY, Theme::ROW_DIVIDER, 1.0f);

            draw::DrawTextClipped(
                scrollUi,
                L"Chi tiết đã dọn",
                fmtSemi135_ ? fmtSemi135_ : scrollUi.fontCardTitle,
                D2D1::RectF(dc.left + 16.0f, dc.top, dc.left + 220.0f, divY),
                Theme::TITLE_GENZ,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );

            const std::wstring filesMeta = FormatCountWithCommas(report_.totalFilesDeleted) + L" tệp đã xóa";
            draw::DrawTextClipped(
                scrollUi,
                filesMeta,
                scrollUi.fontSmall,
                D2D1::RectF(dc.right - 180.0f, dc.top, dc.right - 16.0f, divY),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_TRAILING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );

            const float innerW = (std::max)(120.0f, (dc.right - dc.left) - 28.0f);
            const float colW = (std::max)(80.0f, (innerW - 10.0f) * 0.5f);
            const float startY = divY + 10.0f;

            if (report_.details.empty()) {
                draw::DrawTextEllipsis(
                    scrollUi,
                    L"Không có mục nào được dọn trong phiên này.",
                    scrollUi.fontSmall,
                    D2D1::RectF(dc.left + 16.0f, startY, dc.right - 16.0f, startY + 32.0f),
                    Theme::TEXT_SECONDARY,
                    DWRITE_TEXT_ALIGNMENT_CENTER,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
            } else {
                for (size_t i = 0; i < report_.details.size(); ++i) {
                    const auto& d = report_.details[i];
                    const size_t row = i / 2u;
                    const size_t col = i % 2u;
                    const float rx = dc.left + 14.0f + static_cast<float>(col) * (colW + 10.0f);
                    const float ry = startY + static_cast<float>(row) * (kDetailRowH + 8.0f);
                    const D2D1_RECT_F itemR = D2D1::RectF(rx, ry, rx + colW, ry + kDetailRowH);
                    if (!inVp(itemR)) {
                        continue;
                    }

                    draw::FillRoundRect(scrollUi, itemR, 9.0f, Theme::BG_CARD_TINT);
                    draw::DrawRoundRect(scrollUi, itemR, 9.0f, Theme::ROW_DIVIDER, 1.0f);

                    const float cy = (itemR.top + itemR.bottom) * 0.5f;
                    draw::FillCircle(scrollUi, itemR.left + 13.0f, cy, 3.5f,
                                     d.freedBytes > 0 ? Theme::CLEAN_GAIN_GREEN : Theme::TEXT_MUTED);

                    const std::wstring fStr = DeepCleanerEngine::FormatBytesHuman(d.freedBytes);
                    draw::DrawTextClipped(
                        scrollUi,
                        fStr,
                        scrollUi.fontSmall,
                        D2D1::RectF(itemR.right - 84.0f, itemR.top, itemR.right - 12.0f, itemR.bottom),
                        d.freedBytes > 0 ? Theme::CLEAN_FREED_BLUE : Theme::TEXT_MUTED,
                        DWRITE_TEXT_ALIGNMENT_TRAILING,
                        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                    );

                    draw::DrawTextClipped(
                        scrollUi,
                        d.title,
                        fmtSemi125_ ? fmtSemi125_ : scrollUi.fontSmall,
                        D2D1::RectF(itemR.left + 24.0f, itemR.top, itemR.right - 88.0f, itemR.bottom),
                        Theme::CARD_BENTO_TITLE,
                        DWRITE_TEXT_ALIGNMENT_LEADING,
                        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                    );
                }
            }
        }
    }

    ui.rt->PopAxisAlignedClip();
}

void CleanerSubView::RenderBottomFade(const UiResources& ui, const LayoutMetrics& m) const {
    if (!ui.rt || !brBottomFade_ || m.maxScroll <= 0.5f) {
        return;
    }
    const float remaining = m.maxScroll - scroll_.SnappedY(ui.dpiScale);
    if (remaining <= 1.0f) {
        return;
    }
    const float fadeStrength = (std::clamp)(remaining / 20.0f, 0.0f, 1.0f);
    const float alphaScale = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f) * fadeStrength;
    if (alphaScale <= 0.005f) {
        return;
    }

    const D2D1_RECT_F fadeRect = D2D1::RectF(
        m.scrollViewport.left,
        (std::max)(m.scrollViewport.top, m.scrollViewport.bottom - kBottomFadeHeight),
        m.scrollViewport.right,
        m.scrollViewport.bottom
    );
    brBottomFade_->SetStartPoint(D2D1::Point2F(fadeRect.left, fadeRect.top));
    brBottomFade_->SetEndPoint(D2D1::Point2F(fadeRect.left, fadeRect.bottom));
    brBottomFade_->SetOpacity(alphaScale);
    ui.rt->FillRectangle(fadeRect, brBottomFade_);
}

void CleanerSubView::RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const {
    if (m.maxScroll <= 0.5f) {
        return;
    }
    const bool expanded = draggingScrollbar_ || (hover_.kind == HitKind::ScrollbarThumb);
    const float barW = expanded ? kScrollbarWidthHover : kScrollbarWidth;
    const D2D1_RECT_F thumbR = D2D1::RectF(
        m.scrollThumbRect.right - barW,
        m.scrollThumbRect.top,
        m.scrollThumbRect.right,
        m.scrollThumbRect.bottom
    );
    const D2D1_COLOR_F thumbCol = draggingScrollbar_
        ? Theme::SCROLL_THUMB_DRAG
        : (hover_.kind == HitKind::ScrollbarThumb ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
    draw::FillRoundRect(ui, thumbR, barW * 0.5f, thumbCol);
}

bool CleanerSubView::OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    if (draggingScrollbar_) {
        if (m.maxScroll <= 0.5f) {
            draggingScrollbar_ = false;
            return true;
        }
        const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float avail = (std::max)(1.0f, trackH - thumbH);
        const float desiredTop = (std::clamp)(y - dragGrabOffsetY_, m.scrollTrackRect.top, m.scrollTrackRect.bottom - thumbH);
        const float ratio = (desiredTop - m.scrollTrackRect.top) / avail;
        scroll_.SetDragTarget(ratio * m.maxScroll);
        return true;
    }

    const HitTarget next = HitTest(x, y, m);
    if (next != hover_) {
        hover_ = next;
        return true;
    }
    return false;
}

bool CleanerSubView::OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    const HitTarget hit = HitTest(x, y, m);
    hover_ = hit;
    pressed_ = hit;

    if (hit.kind == HitKind::ScrollbarThumb && m.maxScroll > 0.5f) {
        draggingScrollbar_ = true;
        dragGrabOffsetY_ = y - m.scrollThumbRect.top;
        return true;
    }
    if (hit.kind == HitKind::ScrollbarTrack && m.maxScroll > 0.5f) {
        const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float avail = (std::max)(1.0f, trackH - thumbH);
        const float desiredTop = (std::clamp)(y - thumbH * 0.5f, m.scrollTrackRect.top, m.scrollTrackRect.bottom - thumbH);
        const float ratio = (desiredTop - m.scrollTrackRect.top) / avail;
        scroll_.SetDragTarget(ratio * m.maxScroll);
        draggingScrollbar_ = true;
        dragGrabOffsetY_ = thumbH * 0.5f;
        return true;
    }

    return hit.kind != HitKind::None;
}

bool CleanerSubView::OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds) {
    lastBounds_ = contentBounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const bool wasDragging = draggingScrollbar_;
    draggingScrollbar_ = false;

    const LayoutMetrics m = ComputeLayout(contentBounds);
    scroll_.SetMaxScroll(m.maxScroll);

    const HitTarget upHit = HitTest(x, y, m);
    const HitTarget downHit = pressed_;
    pressed_ = {};
    hover_ = upHit;

    if (wasDragging) {
        return true;
    }
    if (downHit.kind == HitKind::None || downHit != upHit) {
        return true;
    }

    const bool busy = IsVisualScanning() || cleaning_;

    switch (upHit.kind) {
    case HitKind::BtnCancelScan:
        if (IsVisualScanning()) {
            DeepCleanerEngine::RequestCancel();
            scanCancelled_ = true;
            scanAnimActive_ = false;
            CommitPendingScanItems();
        }
        break;

    case HitKind::BtnReminder:
        cleanReminderEnabled_ = !cleanReminderEnabled_;
        if (callbacks_.onToggleCleanReminder) {
            callbacks_.onToggleCleanReminder(cleanReminderEnabled_);
        }
        break;

    case HitKind::BtnScanDeep:
        if (!busy) {
            showReport_ = false;
            scroll_.ResetToTop();
            if (callbacks_.onScanDeep) {
                callbacks_.onScanDeep();
            }
        }
        break;

    case HitKind::BtnSelectSafe:
        if (!busy) {
            for (auto& it : items_) {
                it.selected = it.defaultSelected;
            }
        }
        break;

    case HitKind::BtnDeselectAll:
        if (!busy) {
            for (auto& it : items_) {
                it.selected = false;
            }
        }
        break;

    case HitKind::BtnCleanNow:
        if (!busy && callbacks_.onCleanSelected) {
            const bool anySelected = std::any_of(
                items_.begin(), items_.end(), [](const CleanItemSpec& it) { return it.selected; });
            if (anySelected) {
                callbacks_.onCleanSelected(items_);
            }
        }
        break;

    case HitKind::ItemRow:
        if (!busy && upHit.index >= 0 && static_cast<size_t>(upHit.index) < items_.size()) {
            items_[static_cast<size_t>(upHit.index)].selected =
                !items_[static_cast<size_t>(upHit.index)].selected;
        }
        break;

    case HitKind::ReportBtnRescan:
        if (!busy) {
            showReport_ = false;
            scroll_.ResetToTop();
            if (callbacks_.onScanDeep) {
                callbacks_.onScanDeep();
            }
        }
        break;

    case HitKind::ReportBtnDone:
        showReport_ = false;
        scroll_.ResetToTop();
        break;

    default:
        break;
    }

    return true;
}

bool CleanerSubView::OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds) {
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

    const float prevTarget = scroll_.TargetY();
    const float prevCur = scroll_.CurrentY();
    scroll_.OnWheelDelta(delta);
    return scroll_.IsAnimating() ||
           (std::fabs(scroll_.TargetY() - prevTarget) >= 0.05f) ||
           (std::fabs(scroll_.CurrentY() - prevCur) >= 0.05f);
}

void CleanerSubView::OnDeactivate() {
    draggingScrollbar_ = false;
    scroll_.JumpTo(scroll_.CurrentY());
    lastMouseX_ = -1.0f;
    lastMouseY_ = -1.0f;
    hover_ = {};
    pressed_ = {};
}

void CleanerSubView::OnDiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
}

bool CleanerSubView::WantsHandCursor() const noexcept {
    if (draggingScrollbar_) {
        return true;
    }
    const bool busy = IsVisualScanning() || cleaning_;
    switch (hover_.kind) {
    case HitKind::BtnReminder:
    case HitKind::BtnCancelScan:
    case HitKind::ReportBtnDone:
    case HitKind::ScrollbarThumb:
    case HitKind::ScrollbarTrack:
        return true;
    case HitKind::BtnScanDeep:
    case HitKind::BtnSelectSafe:
    case HitKind::BtnDeselectAll:
    case HitKind::ItemRow:
    case HitKind::ReportBtnRescan:
        return !busy;
    case HitKind::BtnCleanNow:
        if (busy) {
            return false;
        }
        return std::any_of(items_.begin(), items_.end(), [](const CleanItemSpec& it) { return it.selected; });
    default:
        return false;
    }
}

bool CleanerSubView::UpdateAnimation(float dtSeconds) {
    bool updated = false;
    if (scanAnimActive_) {
        const float dt = (std::clamp)(dtSeconds, 0.0f, 0.1f);
        scanAnimElapsed_ += dt;
        updated = true;
        if (!scanning_ && scanAnimElapsed_ >= kScanVisualDurationSec) {
            scanAnimActive_ = false;
            CommitPendingScanItems();
        }
    }
    if (scroll_.IsAnimating()) {
        if (scroll_.Update(dtSeconds)) {
            updated = true;
            if (hasLastBounds_ && lastMouseX_ >= 0.0f && lastMouseY_ >= 0.0f) {
                const LayoutMetrics m = ComputeLayout(lastBounds_);
                hover_ = HitTest(lastMouseX_, lastMouseY_, m);
            }
        }
    }
    return updated;
}

bool CleanerSubView::NeedsAnimation() const noexcept {
    return scroll_.IsAnimating() || scanAnimActive_;
}

} // namespace volt
