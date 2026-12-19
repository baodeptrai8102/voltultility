#include "ui/DeepCleanerModal.h"

#include "core/AppBrand.h"
#include "ui/BrandAssets.h"
#include "ui/IconRenderer.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <utility>

namespace volt {
namespace {

constexpr float kModalMaxW = 720.0f;
constexpr float kModalMaxH = 540.0f;
constexpr float kModalRadius = 16.0f;
constexpr float kHeaderH = 56.0f;
constexpr float kFooterH = 62.0f;
constexpr float kScrollbarLaneW = 10.0f;
constexpr float kScrollbarWidth = 5.0f;
constexpr float kScrollbarWidthHover = 6.5f;

constexpr float kItemH = 46.0f;
constexpr float kItemColGap = 10.0f;
constexpr float kItemRowGap = 8.0f;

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

void DrawModalElevationShadow(const UiResources& ui,
                              const D2D1_RECT_F& rect,
                              float radius) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F s2 = draw::ApplyContentAlpha(ui, Theme::TURBO_ELEV_SHADOW_2);
    if (s2.a > 0.0005f) {
        ui.brush->SetColor(s2);
        const D2D1_RECT_F r2 = D2D1::RectF(rect.left - 1.0f, rect.top + 3.0f, rect.right + 1.0f, rect.bottom + 4.0f);
        ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(r2, radius + 1.0f, radius + 1.0f), ui.brush, 3.0f);
    }
    const D2D1_COLOR_F s1 = draw::ApplyContentAlpha(ui, Theme::TURBO_ELEV_SHADOW_1);
    if (s1.a > 0.0005f) {
        ui.brush->SetColor(s1);
        const D2D1_RECT_F r1 = D2D1::RectF(rect.left, rect.top + 1.5f, rect.right, rect.bottom + 2.0f);
        ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(r1, radius, radius), ui.brush, 2.0f);
    }
}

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
    ui.brush->SetColor(col);
    constexpr float sw = 1.2f;
    ui.rt->DrawLine(D2D1::Point2F(l, t), D2D1::Point2F(l + legLen, t), ui.brush, sw);
    ui.rt->DrawLine(D2D1::Point2F(l, t), D2D1::Point2F(l, t + legLen), ui.brush, sw);
    ui.rt->DrawLine(D2D1::Point2F(r - legLen, t), D2D1::Point2F(r, t), ui.brush, sw);
    ui.rt->DrawLine(D2D1::Point2F(r, t), D2D1::Point2F(r, t + legLen), ui.brush, sw);
    ui.rt->DrawLine(D2D1::Point2F(l, b), D2D1::Point2F(l + legLen, b), ui.brush, sw);
    ui.rt->DrawLine(D2D1::Point2F(l, b - legLen), D2D1::Point2F(l, b), ui.brush, sw);
    ui.rt->DrawLine(D2D1::Point2F(r - legLen, b), D2D1::Point2F(r, b), ui.brush, sw);
    ui.rt->DrawLine(D2D1::Point2F(r, b - legLen), D2D1::Point2F(r, b), ui.brush, sw);
}

void DrawCloseX(const UiResources& ui, float cx, float cy, const D2D1_COLOR_F& color) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);
    ui.rt->DrawLine(D2D1::Point2F(cx - 4.2f, cy - 4.2f), D2D1::Point2F(cx + 4.2f, cy + 4.2f), ui.brush, 1.6f);
    ui.rt->DrawLine(D2D1::Point2F(cx + 4.2f, cy - 4.2f), D2D1::Point2F(cx - 4.2f, cy + 4.2f), ui.brush, 1.6f);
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
    sink.ptr->BeginFigure(D2D1::Point2F(4.0f, 6.5f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(20.0f, 6.5f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    sink.ptr->BeginFigure(D2D1::Point2F(9.0f, 6.5f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(9.0f, 4.2f));
    sink.ptr->AddLine(D2D1::Point2F(15.0f, 4.2f));
    sink.ptr->AddLine(D2D1::Point2F(15.0f, 6.5f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    sink.ptr->BeginFigure(D2D1::Point2F(6.2f, 6.5f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(7.4f, 19.6f));
    sink.ptr->AddLine(D2D1::Point2F(16.6f, 19.6f));
    sink.ptr->AddLine(D2D1::Point2F(17.8f, 6.5f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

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

} // namespace

DeepCleanerModal::DeepCleanerModal() {
    items_ = DeepCleanerEngine::GetDefaultItems();
}

DeepCleanerModal::~DeepCleanerModal() {
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

void DeepCleanerModal::SetCallbacks(DeepCleanerModalCallbacks cb) {
    callbacks_ = std::move(cb);
}

void DeepCleanerModal::Open() {
    open_ = true;
    showReport_ = false;
    draggingScrollbar_ = false;
    scroll_.ResetToTop();
    hover_ = {};
    pressed_ = {};
}

void DeepCleanerModal::Close() {
    open_ = false;
    draggingScrollbar_ = false;
    scroll_.JumpTo(scroll_.CurrentY());
    hover_ = {};
    pressed_ = {};
}

void DeepCleanerModal::SetItems(std::vector<CleanItemSpec> items) {
    if (items.empty()) {
        items_ = DeepCleanerEngine::GetDefaultItems();
    } else {
        items_ = std::move(items);
    }
}

void DeepCleanerModal::SetReport(const DeepCleanReport& report) {
    report_ = report;
    showReport_ = true;
    scroll_.ResetToTop();
    hover_ = {};
    pressed_ = {};
}

void DeepCleanerModal::SetBusy(bool scanning, bool cleaning) noexcept {
    scanning_ = scanning;
    cleaning_ = cleaning;
    if (scanning_ || cleaning_) {
        pressed_ = {};
    }
}

void DeepCleanerModal::EnsureDeviceResources(const UiResources& ui) noexcept {
    if (!ui.rt) {
        return;
    }
    if (cachedRt_ != ui.rt) {
        ReleaseDeviceResources();
        cachedRt_ = ui.rt;
        brModalBg_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PRO_CARD_TOP, Theme::TURBO_PRO_CARD_BOT);
        brIceBtn_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_TOP, Theme::TURBO_PURGE_ICE_BOT);
        brIceBtnHover_ = CreateVerticalLinearBrush(
            ui.rt, Theme::TURBO_PURGE_ICE_HOVER_TOP, Theme::TURBO_PURGE_ICE_HOVER_BOT);
        brPrimaryBtn_ = CreateVerticalLinearBrush(ui.rt, Theme::BTN_PRIMARY_TOP, Theme::BTN_PRIMARY_BOTTOM);
        brPrimaryBtnHover_ = CreateVerticalLinearBrush(
            ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
    }
}

void DeepCleanerModal::EnsureIndependentResources(const UiResources& ui) noexcept {
    if (ui.factory && cachedFactory_ != ui.factory) {
        SafeRelease(strokeRound_);
        SafeRelease(geoTrashBin_);
        cachedFactory_ = ui.factory;

        const D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 4.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
        ui.factory->CreateStrokeStyle(sp, nullptr, 0, &strokeRound_);
        geoTrashBin_ = BuildTrashBinGeometry(ui.factory);
    }

    if (ui.dw && cachedDw_ != ui.dw) {
        SafeRelease(ellipsisItem_);
        SafeRelease(fmtTitle17_);
        SafeRelease(fmtHero28_);
        SafeRelease(fmtSemi125_);
        SafeRelease(fmtSmall115_);
        cachedDw_ = ui.dw;

        fmtTitle17_ = CreateTextFormat(
            ui.dw, 17.0f, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtHero28_ = CreateTextFormat(
            ui.dw, 28.0f, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtSemi125_ = CreateTextFormat(
            ui.dw, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false, &ellipsisItem_);
        fmtSmall115_ = CreateTextFormat(
            ui.dw, 11.5f, DWRITE_FONT_WEIGHT_REGULAR,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }
}

void DeepCleanerModal::ReleaseDeviceResources() noexcept {
    SafeRelease(brModalBg_);
    SafeRelease(brIceBtn_);
    SafeRelease(brIceBtnHover_);
    SafeRelease(brPrimaryBtn_);
    SafeRelease(brPrimaryBtnHover_);
    cachedRt_ = nullptr;
}

void DeepCleanerModal::ReleaseIndependentResources() noexcept {
    SafeRelease(strokeRound_);
    SafeRelease(geoTrashBin_);
    cachedFactory_ = nullptr;

    SafeRelease(ellipsisItem_);
    SafeRelease(fmtTitle17_);
    SafeRelease(fmtHero28_);
    SafeRelease(fmtSemi125_);
    SafeRelease(fmtSmall115_);
    cachedDw_ = nullptr;
}

DeepCleanerModal::LayoutMetrics DeepCleanerModal::ComputeLayout(float clientW, float clientH) const {
    LayoutMetrics m{};

    const float topSafe = Theme::TOPBAR_HEIGHT + 12.0f;
    const float dockSafeMargin = 86.0f;
    const float maxAvailH = (std::min)(clientH - 130.0f, clientH - topSafe - dockSafeMargin);
    const float mw = (std::max)(420.0f, (std::min)(kModalMaxW, clientW - 80.0f));
    const float mh = (std::max)(340.0f, (std::min)(kModalMaxH, maxAvailH));
    const float mx = std::floor((clientW - mw) * 0.5f);
    const float availVert = (std::max)(mh, clientH - topSafe - dockSafeMargin);
    const float my = std::floor(topSafe + (availVert - mh) * 0.5f);
    m.modalRect = D2D1::RectF(mx, my, mx + mw, my + mh);

    // Header (56px)
    m.headerRect = D2D1::RectF(mx, my, mx + mw, my + kHeaderH);
    const float closeTop = my + (kHeaderH - 30.0f) * 0.5f;
    m.btnCloseRect = D2D1::RectF(m.headerRect.right - 16.0f - 30.0f, closeTop, m.headerRect.right - 16.0f, closeTop + 30.0f);
    const float openFullW = 190.0f;
    m.btnOpenFullRect = D2D1::RectF(
        m.btnCloseRect.left - 8.0f - openFullW, closeTop, m.btnCloseRect.left - 8.0f, closeTop + 30.0f);

    // Footer (62px)
    m.footerRect = D2D1::RectF(mx, m.modalRect.bottom - kFooterH, mx + mw, m.modalRect.bottom);
    const float fBtnH = 34.0f;
    const float fBtnY = m.footerRect.top + (kFooterH - fBtnH) * 0.5f;
    m.btnSelectSafeRect = D2D1::RectF(mx + 18.0f, fBtnY, mx + 18.0f + 100.0f, fBtnY + fBtnH);
    m.btnDeselectAllRect = D2D1::RectF(m.btnSelectSafeRect.right + 8.0f, fBtnY, m.btnSelectSafeRect.right + 8.0f + 72.0f, fBtnY + fBtnH);
    m.btnRescanRect = D2D1::RectF(m.btnDeselectAllRect.right + 8.0f, fBtnY, m.btnDeselectAllRect.right + 8.0f + 78.0f, fBtnY + fBtnH);
    const float quickW = 178.0f;
    m.btnCleanQuickRect = D2D1::RectF(m.footerRect.right - 18.0f - quickW, fBtnY, m.footerRect.right - 18.0f, fBtnY + fBtnH);

    m.reportBtnRescanRect = D2D1::RectF(mx + 18.0f, fBtnY, mx + 18.0f + 104.0f, fBtnY + fBtnH);
    m.reportBtnDoneRect = D2D1::RectF(m.footerRect.right - 18.0f - 108.0f, fBtnY, m.footerRect.right - 18.0f, fBtnY + fBtnH);

    // Body scrollable viewport
    const float bodyLeft = mx + 18.0f;
    const float bodyRight = m.modalRect.right - 18.0f - kScrollbarLaneW;
    m.bodyViewport = D2D1::RectF(bodyLeft, m.headerRect.bottom + 12.0f, bodyRight, m.footerRect.top - 12.0f);

    const float vpW = (std::max)(180.0f, m.bodyViewport.right - m.bodyViewport.left);
    const float colW = (std::max)(100.0f, (vpW - kItemColGap) * 0.5f);

    if (!showReport_) {
        std::vector<size_t> standardIdx;
        std::vector<size_t> cautionIdx;
        for (size_t i = 0; i < items_.size(); ++i) {
            if (items_[i].group == CleanCategoryGroup::AccountData) {
                cautionIdx.push_back(i);
            } else {
                standardIdx.push_back(i);
            }
        }

        float cursorY = 0.0f;
        for (size_t k = 0; k < standardIdx.size(); ++k) {
            const size_t row = k / 2u;
            const size_t col = k % 2u;
            ItemSlot s{};
            s.itemIndex = standardIdx[k];
            s.contentX = static_cast<float>(col) * (colW + kItemColGap);
            s.contentY = static_cast<float>(row) * (kItemH + kItemRowGap);
            s.width = colW;
            s.height = kItemH;
            m.itemSlots.push_back(s);
        }
        const size_t stdRows = (standardIdx.size() + 1u) / 2u;
        if (stdRows > 0u) {
            cursorY = static_cast<float>(stdRows) * kItemH +
                      static_cast<float>(stdRows - 1u) * kItemRowGap;
        }
        for (size_t idx : cautionIdx) {
            if (cursorY > 0.0f) {
                cursorY += kItemRowGap;
            }
            ItemSlot s{};
            s.itemIndex = idx;
            s.contentX = 0.0f;
            s.contentY = cursorY;
            s.width = vpW;
            s.height = kItemH;
            m.itemSlots.push_back(s);
            cursorY += kItemH;
        }
        m.contentHeight = cursorY + 8.0f;
    } else {
        const size_t detRows = report_.details.empty() ? 1u : ((report_.details.size() + 1u) / 2u);
        const float bannerH = 148.0f;
        m.contentHeight = bannerH + 14.0f + static_cast<float>(detRows) * 42.0f + 12.0f;
    }

    const float vpH = m.bodyViewport.bottom - m.bodyViewport.top;
    m.maxScroll = (std::max)(0.0f, m.contentHeight - vpH);

    // Scrollbar
    const float trackRight = m.modalRect.right - 12.0f;
    const float trackLeft = trackRight - kScrollbarWidth;
    m.scrollTrackRect = D2D1::RectF(trackLeft, m.bodyViewport.top + 2.0f, trackRight, m.bodyViewport.bottom - 2.0f);
    if (m.maxScroll > 0.5f) {
        const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float visRatio = (std::clamp)(vpH / (std::max)(1.0f, m.contentHeight), 0.16f, 1.0f);
        const float thumbH = (std::max)(32.0f, trackH * visRatio);
        const float ratio = (std::clamp)(scroll_.CurrentY() / m.maxScroll, 0.0f, 1.0f);
        const float thumbTop = m.scrollTrackRect.top + (trackH - thumbH) * ratio;
        m.scrollThumbRect = D2D1::RectF(trackLeft, thumbTop, trackRight, thumbTop + thumbH);
    }

    return m;
}

DeepCleanerModal::HitTarget DeepCleanerModal::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (x < 0.0f || y < 0.0f) {
        return {};
    }

    if (!draw::PointInRect(x, y, m.modalRect)) {
        return {HitKind::Backdrop, 0};
    }

    if (draw::PointInRect(x, y, m.btnCloseRect)) {
        return {HitKind::BtnClose, 0};
    }
    if (draw::PointInRect(x, y, m.btnOpenFullRect)) {
        return {HitKind::BtnOpenFull, 0};
    }

    if (!showReport_) {
        if (draw::PointInRect(x, y, m.btnSelectSafeRect)) {
            return {HitKind::BtnSelectSafe, 0};
        }
        if (draw::PointInRect(x, y, m.btnDeselectAllRect)) {
            return {HitKind::BtnDeselectAll, 0};
        }
        if (draw::PointInRect(x, y, m.btnRescanRect)) {
            return {HitKind::BtnRescan, 0};
        }
        if (draw::PointInRect(x, y, m.btnCleanQuickRect)) {
            return {HitKind::BtnCleanQuick, 0};
        }
    } else {
        if (draw::PointInRect(x, y, m.reportBtnRescanRect)) {
            return {HitKind::ReportBtnRescan, 0};
        }
        if (draw::PointInRect(x, y, m.reportBtnDoneRect)) {
            return {HitKind::ReportBtnDone, 0};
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

    if (!showReport_ && draw::PointInRect(x, y, m.bodyViewport)) {
        const float scrollY = scroll_.CurrentY();
        for (const auto& s : m.itemSlots) {
            const D2D1_RECT_F r = D2D1::RectF(
                m.bodyViewport.left + s.contentX,
                m.bodyViewport.top + s.contentY - scrollY,
                m.bodyViewport.left + s.contentX + s.width,
                m.bodyViewport.top + s.contentY - scrollY + s.height
            );
            if (draw::PointInRect(x, y, r)) {
                return {HitKind::ItemRow, static_cast<int>(s.itemIndex)};
            }
        }
    }

    return {};
}

void DeepCleanerModal::RenderItemIcon(const UiResources& ui,
                                      const CleanItemSpec& item,
                                      const D2D1_RECT_F& iconRect,
                                      const D2D1_COLOR_F& color) const noexcept {
    if (item.id == "sys_recycle") {
        if (geoTrashBin_) {
            DrawNormalizedGeo(ui, geoTrashBin_, strokeRound_, iconRect, color, 1.5f);
        } else {
            icons::DrawTweakIcon(ui, IconType::Wrench, iconRect, color, 1.5f);
        }
        return;
    }
    if (item.id == "sys_prefetch") {
        // Explicit rule: Clock/Chip icon, NEVER lightning!
        icons::DrawTweakIcon(ui, IconType::Clock, iconRect, color, 1.5f);
        return;
    }
    if (item.id == "sys_temp") {
        icons::DrawTweakIcon(ui, IconType::HardDrive, iconRect, color, 1.5f);
    } else if (item.id == "sys_wu_cache") {
        icons::DrawTweakIcon(ui, IconType::Layers, iconRect, color, 1.5f);
    } else if (item.id == "sys_thumbs") {
        icons::DrawTweakIcon(ui, IconType::Monitor, iconRect, color, 1.5f);
    } else if (item.id == "sys_win_logs") {
        icons::DrawTweakIcon(ui, IconType::Layout, iconRect, color, 1.5f);
    } else if (item.id == "sys_minidump") {
        icons::DrawTweakIcon(ui, IconType::Cpu, iconRect, color, 1.5f);
    } else if (item.id == "sys_wer") {
        icons::DrawTweakIcon(ui, IconType::Shield, iconRect, color, 1.5f);
    } else if (item.id == "app_shader") {
        icons::DrawTweakIcon(ui, IconType::Gauge, iconRect, color, 1.5f);
    } else if (item.id == "app_browsers") {
        icons::DrawTweakIcon(ui, IconType::Globe, iconRect, color, 1.5f);
    } else if (item.id == "app_popular") {
        icons::DrawTweakIcon(ui, IconType::Apps, iconRect, color, 1.5f);
    } else if (item.id == "app_3p_logs") {
        icons::DrawTweakIcon(ui, IconType::Sliders, iconRect, color, 1.5f);
    } else {
        icons::DrawTweakIcon(ui, IconType::EyeOff, iconRect, color, 1.5f);
    }
}

void DeepCleanerModal::Render(const UiResources& ui, float clientW, float clientH) {
    if (!open_ || !ui.rt || !ui.brush) {
        return;
    }

    lastClientW_ = clientW;
    lastClientH_ = clientH;

    EnsureDeviceResources(ui);
    EnsureIndependentResources(ui);
    icons::EnsureResources(ui.factory);

    LayoutMetrics m = ComputeLayout(clientW, clientH);
    scroll_.SetMaxScroll(m.maxScroll);
    if (m.maxScroll > 0.5f) {
        const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float vpH = m.bodyViewport.bottom - m.bodyViewport.top;
        const float visRatio = (std::clamp)(vpH / (std::max)(1.0f, m.contentHeight), 0.16f, 1.0f);
        const float thumbH = (std::max)(32.0f, trackH * visRatio);
        const float ratio = (std::clamp)(scroll_.CurrentY() / m.maxScroll, 0.0f, 1.0f);
        const float thumbTop = m.scrollTrackRect.top + (trackH - thumbH) * ratio;
        m.scrollThumbRect = D2D1::RectF(
            m.scrollTrackRect.left, thumbTop, m.scrollTrackRect.right, thumbTop + thumbH);
    }

    // 1. Solid Translucent Scrim (ZERO PushLayer!)
    const D2D1_COLOR_F scrimCol = draw::ApplyContentAlpha(ui, Theme::MODAL_SCRIM_LIGHT);
    if (scrimCol.a > 0.001f) {
        ui.brush->SetColor(scrimCol);
        ui.rt->FillRectangle(D2D1::RectF(0.0f, 0.0f, clientW, clientH), ui.brush);
    }

    // 2. Centered Responsive Modal Card (up to 720x540, r=16, 4 Aero-Tech L-brackets)
    DrawModalElevationShadow(ui, m.modalRect, kModalRadius);
    FillRoundRectVertCached(ui, brModalBg_, m.modalRect, kModalRadius, Theme::BG_CARD);
    draw::DrawRoundRect(ui, m.modalRect, kModalRadius, Theme::TOAST_BORDER, 1.2f);
    DrawTechBrackets(ui, m.modalRect, 8.0f, 10.0f, Theme::TECH_BRACKET_IDLE);

    // 3. Header
    uint64_t selBytes = 0;
    int selCount = 0;
    for (const auto& it : items_) {
        if (it.selected) {
            selBytes += it.scannedBytes;
            ++selCount;
        }
    }

    draw::DrawLine(ui, m.modalRect.left + 1.0f, m.headerRect.bottom, m.modalRect.right - 1.0f, m.headerRect.bottom, Theme::DIVIDER_SOFT, 1.0f);

    const float logoTop = m.headerRect.top + (m.headerRect.bottom - m.headerRect.top - 22.0f) * 0.5f;
    const D2D1_RECT_F logoR = D2D1::RectF(
        m.headerRect.left + 20.0f,
        logoTop,
        m.headerRect.left + 42.0f,
        logoTop + 22.0f
    );
    BrandAssets::DrawLogo(ui, logoR, 5.5f);

    const float titleLeft = logoR.right + 9.0f;
    const std::wstring_view modalTitle = kAppCleanerTitle;
    const float titleW = draw::MeasureTextWidth(ui, modalTitle, fmtTitle17_ ? fmtTitle17_ : ui.fontHeading, 160.0f);
    draw::DrawTextClipped(
        ui,
        modalTitle,
        fmtTitle17_ ? fmtTitle17_ : ui.fontHeading,
        D2D1::RectF(titleLeft, m.headerRect.top, titleLeft + titleW + 6.0f, m.headerRect.bottom),
        Theme::TITLE_GENZ,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // Total junk badge next to VOLT CLEAN
    const std::wstring pillText = scanning_
        ? L"Đang quét..."
        : (showReport_
               ? (L"Đã giải phóng " + DeepCleanerEngine::FormatBytesHuman(report_.totalFreedBytes))
               : DeepCleanerEngine::FormatBytesHuman(selBytes));
    const float badgeLeft = titleLeft + titleW + 12.0f;
    const float availBadgeW = (m.btnOpenFullRect.left - 8.0f) - badgeLeft;
    if (availBadgeW >= 54.0f) {
        const float pillW = (std::min)(
            availBadgeW,
            (std::min)(180.0f, (std::max)(74.0f, draw::MeasureTextWidth(ui, pillText, ui.fontBadge, 170.0f) + 20.0f))
        );
        const D2D1_RECT_F badgeR = D2D1::RectF(
            badgeLeft,
            m.headerRect.top + 16.0f,
            badgeLeft + pillW,
            m.headerRect.bottom - 16.0f
        );
        draw::DrawPastelBadge(
            ui,
            badgeR,
            pillText,
            showReport_ ? Theme::STATUS_OK_BG : Theme::HEADER_PILL_BG,
            showReport_ ? Theme::BTN_OK_BORDER : Theme::HEADER_PILL_BORDER,
            showReport_ ? Theme::CLEAN_GAIN_GREEN : Theme::HEADER_PILL_TEXT,
            7.0f
        );
    }

    // "Mở Dọn dẹp chuyên sâu →" Ice-Blue link button
    {
        const D2D1_RECT_F& r = m.btnOpenFullRect;
        const bool hov = (hover_.kind == HitKind::BtnOpenFull);
        const bool prs = (pressed_.kind == HitKind::BtnOpenFull);
        if (prs) {
            draw::FillRoundRect(ui, r, 8.0f, Theme::TURBO_PURGE_ICE_PRESSED_BG);
            draw::DrawRoundRect(ui, r, 8.0f, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.0f);
        } else {
            FillRoundRectVertCached(
                ui,
                hov ? brIceBtnHover_ : brIceBtn_,
                r,
                8.0f,
                hov ? Theme::TURBO_PURGE_ICE_HOVER_TOP : Theme::TURBO_PURGE_ICE_TOP
            );
            draw::DrawRoundRect(
                ui, r, 8.0f,
                hov ? Theme::TURBO_PURGE_ICE_HOVER_BORDER : Theme::TURBO_PURGE_ICE_BORDER, 1.0f);
        }
        draw::DrawTextClipped(
            ui,
            L"Mở Dọn dẹp chuyên sâu →",
            ui.fontBadge,
            r,
            hov ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // Close "×" button
    {
        const D2D1_RECT_F& cr = m.btnCloseRect;
        const bool hov = (!cleaning_ && hover_.kind == HitKind::BtnClose);
        draw::FillRoundRect(ui, cr, 8.0f, hov ? Theme::DANGER_SOFT_BG : Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, cr, 8.0f, hov ? Theme::DANGER_SOFT_BORDER : Theme::BORDER_DEFAULT, 1.0f);
        DrawCloseX(
            ui,
            (cr.left + cr.right) * 0.5f,
            (cr.top + cr.bottom) * 0.5f,
            hov ? Theme::DANGER_TEXT : Theme::TEXT_SECONDARY
        );
    }

    // 4. Body (Scrollable checklist OR completion report)
    ui.rt->PushAxisAlignedClip(m.bodyViewport, D2D1_ANTIALIAS_MODE_ALIASED);
    const float scrollY = scroll_.CurrentY();

    if (!showReport_) {
        for (const auto& s : m.itemSlots) {
            const float top = m.bodyViewport.top + s.contentY - scrollY;
            const float bottom = top + s.height;
            if (bottom < m.bodyViewport.top - 4.0f || top > m.bodyViewport.bottom + 4.0f) {
                continue;
            }
            const CleanItemSpec& item = items_[s.itemIndex];
            const D2D1_RECT_F rowR = D2D1::RectF(
                m.bodyViewport.left + s.contentX,
                top,
                m.bodyViewport.left + s.contentX + s.width,
                bottom
            );
            const bool hov = (!scanning_ && !cleaning_ &&
                              hover_.kind == HitKind::ItemRow &&
                              hover_.index == static_cast<int>(s.itemIndex));

            const D2D1_COLOR_F rowBg = item.selected
                ? Theme::POWER_SEL_BG
                : (hov ? Theme::ROW_HOVER : Theme::BG_CARD);
            const D2D1_COLOR_F rowBd = item.selected
                ? Theme::HEADER_PILL_BORDER
                : (hov ? Theme::BORDER_ACTIVE : Theme::ROW_DIVIDER);
            draw::FillRoundRect(ui, rowR, 10.0f, rowBg);
            draw::DrawRoundRect(ui, rowR, 10.0f, rowBd, 1.0f);

            if (item.selected) {
                draw::FillRoundRect(
                    ui,
                    D2D1::RectF(rowR.left + 2.0f, rowR.top + 8.0f, rowR.left + 5.0f, rowR.bottom - 8.0f),
                    1.5f,
                    Theme::VERTICAL_BAR_ACTIVE
                );
            }

            const float cy = (rowR.top + rowR.bottom) * 0.5f;
            const D2D1_RECT_F chkR = D2D1::RectF(rowR.left + 9.0f, cy - 8.0f, rowR.left + 25.0f, cy + 8.0f);
            DrawCheckbox(ui, chkR, item.selected, hov);

            const D2D1_RECT_F icoR = D2D1::RectF(chkR.right + 6.0f, cy - 7.5f, chkR.right + 21.0f, cy + 7.5f);
            RenderItemIcon(ui, item, icoR, item.selected ? Theme::TURBO_PURGE_ICE_ICON : Theme::TEXT_SECONDARY);

            const std::wstring sizeStr = scanning_ ? L"..." : DeepCleanerEngine::FormatBytesHuman(item.scannedBytes);
            const float sizeW = 60.0f;
            const D2D1_RECT_F sizeR = D2D1::RectF(rowR.right - 9.0f - sizeW, rowR.top, rowR.right - 9.0f, rowR.bottom);
            draw::DrawTextClipped(
                ui,
                sizeStr,
                ui.fontSmall,
                sizeR,
                (!scanning_ && item.scannedBytes > 0) ? Theme::CLEAN_FREED_BLUE : Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_TRAILING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );

            float titleRight = sizeR.left - 4.0f;
            if (item.hasCautionBadge && !item.cautionText.empty()) {
                const float tw = draw::MeasureTextWidth(ui, item.cautionText, ui.fontBadge, 190.0f);
                const float pw = (std::min)(184.0f, (std::max)(110.0f, tw + 26.0f));
                const D2D1_RECT_F pr = D2D1::RectF(titleRight - pw, cy - 10.0f, titleRight, cy + 10.0f);
                if (pr.left > icoR.right + 110.0f) {
                    draw::FillRoundRect(ui, pr, 6.0f, Theme::RISK_WARN_BG);
                    draw::DrawRoundRect(ui, pr, 6.0f, Theme::VSS_BADGE_BORDER, 1.0f);
                    icons::DrawWarnTriangleMini(
                        ui, D2D1::RectF(pr.left + 5.0f, cy - 5.0f, pr.left + 15.0f, cy + 5.0f), Theme::RISK_WARN_TEXT);
                    draw::DrawTextClipped(
                        ui, item.cautionText, ui.fontBadge,
                        D2D1::RectF(pr.left + 17.0f, pr.top, pr.right - 5.0f, pr.bottom),
                        Theme::RISK_WARN_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                    titleRight = pr.left - 8.0f;
                }
            }

            draw::DrawTextClipped(
                ui,
                item.title,
                fmtSemi125_ ? fmtSemi125_ : ui.fontSmall,
                D2D1::RectF(icoR.right + 6.0f, rowR.top, (std::max)(icoR.right + 36.0f, titleRight), rowR.bottom),
                Theme::CARD_BENTO_TITLE,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        }
    } else {
        // Completion summary inside modal
        const float topY = m.bodyViewport.top - scrollY;
        const D2D1_RECT_F bannerR = D2D1::RectF(m.bodyViewport.left, topY, m.bodyViewport.right, topY + 146.0f);
        draw::FillRoundRect(ui, bannerR, 12.0f, Theme::BG_CARD_TINT);
        draw::DrawRoundRect(ui, bannerR, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

        draw::DrawTextClipped(
            ui, L"Bạn vừa giải phóng", ui.fontSmall,
            D2D1::RectF(bannerR.left + 16.0f, bannerR.top + 12.0f, bannerR.right - 16.0f, bannerR.top + 30.0f),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        draw::DrawTextClipped(
            ui, DeepCleanerEngine::FormatBytesHuman(report_.totalFreedBytes),
            fmtHero28_ ? fmtHero28_ : ui.fontHeroNum,
            D2D1::RectF(bannerR.left + 16.0f, bannerR.top + 30.0f, bannerR.right - 16.0f, bannerR.top + 66.0f),
            Theme::CLEAN_FREED_BLUE, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const uint64_t osDelta = (report_.osFreeAfterBytes > report_.osFreeBeforeBytes)
            ? (report_.osFreeAfterBytes - report_.osFreeBeforeBytes)
            : report_.totalFreedBytes;
        const std::wstring osNote =
            L"Ổ đĩa OS (C:): +" + DeepCleanerEngine::FormatBytesHuman(osDelta) +
            L" • Còn trống " + FormatGb1Dec(report_.osFreeAfterBytes) +
            L" (trước: " + FormatGb1Dec(report_.osFreeBeforeBytes) + L")";
        draw::DrawTextClipped(
            ui, osNote, ui.fontSmall,
            D2D1::RectF(bannerR.left + 16.0f, bannerR.top + 70.0f, bannerR.right - 16.0f, bannerR.top + 92.0f),
            Theme::CLEAN_GAIN_GREEN, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Compact OS C: visual bar
        const double totalD = (report_.osTotalBytes > 0) ? static_cast<double>(report_.osTotalBytes) : 1.0;
        const float usedAfterRatio = static_cast<float>((std::clamp)(
            (report_.osTotalBytes > report_.osFreeAfterBytes)
                ? (static_cast<double>(report_.osTotalBytes - report_.osFreeAfterBytes) / totalD)
                : 0.0,
            0.0, 1.0));
        const D2D1_RECT_F trackR = D2D1::RectF(bannerR.left + 24.0f, bannerR.top + 102.0f, bannerR.right - 24.0f, bannerR.top + 112.0f);
        draw::FillRoundRect(ui, trackR, 5.0f, Theme::CLEAN_BAR_FREE);
        const float usedW = (trackR.right - trackR.left) * usedAfterRatio;
        if (usedW > 2.0f) {
            draw::FillRoundRect(ui, D2D1::RectF(trackR.left, trackR.top, trackR.left + usedW, trackR.bottom), 5.0f, Theme::CLEAN_BAR_USED);
        }

        draw::DrawTextClipped(
            ui, report_.summary, fmtSmall115_ ? fmtSmall115_ : ui.fontSmall,
            D2D1::RectF(bannerR.left + 16.0f, bannerR.top + 118.0f, bannerR.right - 16.0f, bannerR.bottom - 6.0f),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // 2-column detail breakdown
        const float vpW = m.bodyViewport.right - m.bodyViewport.left;
        const float colW = (std::max)(80.0f, (vpW - 10.0f) * 0.5f);
        const float listTop = bannerR.bottom + 12.0f;
        for (size_t i = 0; i < report_.details.size(); ++i) {
            const auto& d = report_.details[i];
            const size_t row = i / 2u;
            const size_t col = i % 2u;
            const float rx = m.bodyViewport.left + static_cast<float>(col) * (colW + 10.0f);
            const float ry = listTop + static_cast<float>(row) * 42.0f;
            const D2D1_RECT_F dr = D2D1::RectF(rx, ry, rx + colW, ry + 34.0f);
            draw::FillRoundRect(ui, dr, 8.0f, Theme::BG_CARD);
            draw::DrawRoundRect(ui, dr, 8.0f, Theme::ROW_DIVIDER, 1.0f);

            const float cy = (dr.top + dr.bottom) * 0.5f;
            draw::FillCircle(ui, dr.left + 11.0f, cy, 3.0f, d.freedBytes > 0 ? Theme::CLEAN_GAIN_GREEN : Theme::TEXT_MUTED);
            draw::DrawTextClipped(
                ui, DeepCleanerEngine::FormatBytesHuman(d.freedBytes), ui.fontSmall,
                D2D1::RectF(dr.right - 74.0f, dr.top, dr.right - 10.0f, dr.bottom),
                d.freedBytes > 0 ? Theme::CLEAN_FREED_BLUE : Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            draw::DrawTextClipped(
                ui, d.title, fmtSemi125_ ? fmtSemi125_ : ui.fontSmall,
                D2D1::RectF(dr.left + 20.0f, dr.top, dr.right - 78.0f, dr.bottom),
                Theme::CARD_BENTO_TITLE, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }

    ui.rt->PopAxisAlignedClip();

    // Scrollbar
    if (m.maxScroll > 0.5f) {
        const bool expanded = draggingScrollbar_ || (hover_.kind == HitKind::ScrollbarThumb);
        const float barW = expanded ? kScrollbarWidthHover : kScrollbarWidth;
        const D2D1_RECT_F thumbR = D2D1::RectF(
            m.scrollThumbRect.right - barW,
            m.scrollThumbRect.top,
            m.scrollThumbRect.right,
            m.scrollThumbRect.bottom
        );
        const D2D1_COLOR_F col = draggingScrollbar_
            ? Theme::SCROLL_THUMB_DRAG
            : (hover_.kind == HitKind::ScrollbarThumb ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
        draw::FillRoundRect(ui, thumbR, barW * 0.5f, col);
    }

    // 5. Footer
    draw::DrawLine(ui, m.modalRect.left + 1.0f, m.footerRect.top, m.modalRect.right - 1.0f, m.footerRect.top, Theme::DIVIDER_SOFT, 1.0f);

    const bool busy = scanning_ || cleaning_;
    if (!showReport_) {
        draw::DrawSecondaryButton(
            ui, m.btnSelectSafeRect, L"Chọn an toàn",
            !busy && hover_.kind == HitKind::BtnSelectSafe,
            !busy && pressed_.kind == HitKind::BtnSelectSafe, 9.0f);
        draw::DrawSecondaryButton(
            ui, m.btnDeselectAllRect, L"Bỏ chọn",
            !busy && hover_.kind == HitKind::BtnDeselectAll,
            !busy && pressed_.kind == HitKind::BtnDeselectAll, 9.0f);
        draw::DrawSecondaryButton(
            ui, m.btnRescanRect, scanning_ ? L"Đang quét..." : L"Quét lại",
            !busy && hover_.kind == HitKind::BtnRescan,
            !busy && pressed_.kind == HitKind::BtnRescan, 9.0f);

        const D2D1_RECT_F& qr = m.btnCleanQuickRect;
        const bool canClean = !busy && (selCount > 0);
        const bool hov = canClean && (hover_.kind == HitKind::BtnCleanQuick);
        const bool prs = canClean && (pressed_.kind == HitKind::BtnCleanQuick);
        const std::wstring quickLabel = cleaning_
            ? L"Đang dọn..."
            : (selBytes > 0
                   ? (L"Dọn nhanh (" + DeepCleanerEngine::FormatBytesHuman(selBytes) + L")")
                   : L"Dọn nhanh");
        if (!canClean) {
            draw::FillRoundRect(ui, qr, 9.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, qr, 9.0f, Theme::BORDER_DEFAULT, 1.0f);
            draw::DrawTextClipped(
                ui, quickLabel, ui.fontSmall, qr, Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            if (prs) {
                draw::FillRoundRect(ui, qr, 9.0f, Theme::BTN_PRIMARY_PRESSED_BOTTOM);
            } else {
                FillRoundRectVertCached(
                    ui, hov ? brPrimaryBtnHover_ : brPrimaryBtn_, qr, 9.0f,
                    hov ? Theme::BTN_PRIMARY_HOVER_TOP : Theme::BTN_PRIMARY_TOP);
            }
            draw::DrawLine(ui, qr.left + 9.0f, qr.top + 1.0f, qr.right - 9.0f, qr.top + 1.0f, Theme::TURBO_BTN_TOP_SHEEN, 1.0f);
            draw::DrawTextClipped(
                ui, quickLabel, ui.fontSmall, qr, Theme::TEXT_ON_ACCENT,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    } else {
        draw::DrawSecondaryButton(
            ui, m.reportBtnRescanRect, L"Quét lại",
            !busy && hover_.kind == HitKind::ReportBtnRescan,
            !busy && pressed_.kind == HitKind::ReportBtnRescan, 9.0f);

        const D2D1_RECT_F& dr = m.reportBtnDoneRect;
        const bool hov = (hover_.kind == HitKind::ReportBtnDone);
        const bool prs = (pressed_.kind == HitKind::ReportBtnDone);
        if (prs) {
            draw::FillRoundRect(ui, dr, 9.0f, Theme::BTN_PRIMARY_PRESSED_BOTTOM);
        } else {
            FillRoundRectVertCached(
                ui, hov ? brPrimaryBtnHover_ : brPrimaryBtn_, dr, 9.0f,
                hov ? Theme::BTN_PRIMARY_HOVER_TOP : Theme::BTN_PRIMARY_TOP);
        }
        draw::DrawTextClipped(
            ui, L"Hoàn tất", ui.fontSmall, dr, Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

bool DeepCleanerModal::OnMouseMove(float x, float y, float clientW, float clientH) {
    if (!open_) {
        return false;
    }
    lastClientW_ = clientW;
    lastClientH_ = clientH;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(clientW, clientH);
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
    return true; // Modal consumes pointer hover while open
}

bool DeepCleanerModal::OnMouseDown(float x, float y, float clientW, float clientH) {
    if (!open_) {
        return false;
    }
    lastClientW_ = clientW;
    lastClientH_ = clientH;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(clientW, clientH);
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

    return true; // Block background clicks while modal is open
}

bool DeepCleanerModal::OnMouseUp(float x, float y, float clientW, float clientH) {
    if (!open_) {
        return false;
    }
    lastClientW_ = clientW;
    lastClientH_ = clientH;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const bool wasDragging = draggingScrollbar_;
    draggingScrollbar_ = false;

    const LayoutMetrics m = ComputeLayout(clientW, clientH);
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

    const bool busy = scanning_ || cleaning_;

    switch (upHit.kind) {
    case HitKind::Backdrop:
    case HitKind::BtnClose:
    case HitKind::ReportBtnDone:
        if (!cleaning_) {
            Close();
            if (callbacks_.onClose) {
                callbacks_.onClose();
            }
        }
        break;

    case HitKind::BtnOpenFull:
        Close();
        if (callbacks_.onOpenFullCleaner) {
            callbacks_.onOpenFullCleaner();
        }
        break;

    case HitKind::ItemRow:
        if (!busy && upHit.index >= 0 && static_cast<size_t>(upHit.index) < items_.size()) {
            items_[static_cast<size_t>(upHit.index)].selected =
                !items_[static_cast<size_t>(upHit.index)].selected;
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

    case HitKind::BtnRescan:
    case HitKind::ReportBtnRescan:
        if (!busy) {
            showReport_ = false;
            scroll_.ResetToTop();
            if (callbacks_.onScan) {
                callbacks_.onScan();
            }
        }
        break;

    case HitKind::BtnCleanQuick:
        if (!busy && callbacks_.onCleanSelected) {
            const bool anySelected = std::any_of(
                items_.begin(), items_.end(), [](const CleanItemSpec& it) { return it.selected; });
            if (anySelected) {
                callbacks_.onCleanSelected(items_);
            }
        }
        break;

    default:
        break;
    }

    return true;
}

bool DeepCleanerModal::OnMouseWheel(float delta, float clientW, float clientH) {
    if (!open_) {
        return false;
    }
    lastClientW_ = clientW;
    lastClientH_ = clientH;

    const LayoutMetrics m = ComputeLayout(clientW, clientH);
    scroll_.SetMaxScroll(m.maxScroll);
    if (m.maxScroll > 0.5f) {
        const float rawWheelDelta = (std::fabs(delta) <= 10.0f) ? (delta * 120.0f) : delta;
        scroll_.OnMouseWheel(rawWheelDelta);
    }
    return true; // Always consume scroll while modal is open
}

bool DeepCleanerModal::OnKeyDown(WPARAM vk) {
    if (!open_) {
        return false;
    }
    if (vk == VK_ESCAPE && !cleaning_) {
        Close();
        if (callbacks_.onClose) {
            callbacks_.onClose();
        }
        return true;
    }
    return false;
}

void DeepCleanerModal::OnDiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
}

bool DeepCleanerModal::WantsHandCursor() const noexcept {
    if (!open_) {
        return false;
    }
    if (draggingScrollbar_) {
        return true;
    }
    const bool busy = scanning_ || cleaning_;
    switch (hover_.kind) {
    case HitKind::BtnOpenFull:
    case HitKind::ReportBtnDone:
    case HitKind::ScrollbarThumb:
    case HitKind::ScrollbarTrack:
        return true;
    case HitKind::BtnClose:
        return !cleaning_;
    case HitKind::ItemRow:
    case HitKind::BtnSelectSafe:
    case HitKind::BtnDeselectAll:
    case HitKind::BtnRescan:
    case HitKind::ReportBtnRescan:
        return !busy;
    case HitKind::BtnCleanQuick:
        if (busy) {
            return false;
        }
        return std::any_of(items_.begin(), items_.end(), [](const CleanItemSpec& it) { return it.selected; });
    default:
        return false;
    }
}

bool DeepCleanerModal::UpdateAnimation(float dtSeconds) {
    if (!open_ || !scroll_.IsAnimating()) {
        return false;
    }
    const bool updated = scroll_.Update(dtSeconds);
    if (updated && lastMouseX_ >= 0.0f && lastMouseY_ >= 0.0f) {
        const LayoutMetrics m = ComputeLayout(lastClientW_, lastClientH_);
        hover_ = HitTest(lastMouseX_, lastMouseY_, m);
    }
    return updated;
}

bool DeepCleanerModal::NeedsAnimation() const noexcept {
    return open_ && scroll_.IsAnimating();
}

} // namespace volt
