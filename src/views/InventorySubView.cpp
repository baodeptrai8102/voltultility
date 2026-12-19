#include "views/InventorySubView.h"

#include "ui/Theme.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <utility>

namespace volt {
namespace {

constexpr float kHeaderH = 54.0f;
constexpr float kSectionGap = 10.0f;
constexpr float kScrollbarW = 5.0f;
constexpr float kGroupHeaderH = 28.0f;
constexpr float kSpecRowNormalH = 30.0f;
constexpr float kSpecRowWithNoteH = 46.0f;
constexpr float kKeyboardGridH = 178.0f;
constexpr int kDeadPixelColorCount = 5;

struct KeyCapDef {
    uint32_t vk;
    const wchar_t* label;
    float widthUnits;
};

// Compact 6-row ANSI keyboard layout for C4 interactive keyboard test
const std::array<std::vector<KeyCapDef>, 6>& GetKeymapRows() {
    static const std::array<std::vector<KeyCapDef>, 6> kRows = {{
        // Row 0: Esc + F1..F12
        {
            {VK_ESCAPE, L"Esc", 1.2f},
            {VK_F1, L"F1", 1.0f}, {VK_F2, L"F2", 1.0f}, {VK_F3, L"F3", 1.0f}, {VK_F4, L"F4", 1.0f},
            {VK_F5, L"F5", 1.0f}, {VK_F6, L"F6", 1.0f}, {VK_F7, L"F7", 1.0f}, {VK_F8, L"F8", 1.0f},
            {VK_F9, L"F9", 1.0f}, {VK_F10, L"F10", 1.0f}, {VK_F11, L"F11", 1.0f}, {VK_F12, L"F12", 1.0f},
        },
        // Row 1: Number row
        {
            {VK_OEM_3, L"`", 1.0f},
            {'1', L"1", 1.0f}, {'2', L"2", 1.0f}, {'3', L"3", 1.0f}, {'4', L"4", 1.0f},
            {'5', L"5", 1.0f}, {'6', L"6", 1.0f}, {'7', L"7", 1.0f}, {'8', L"8", 1.0f},
            {'9', L"9", 1.0f}, {'0', L"0", 1.0f}, {VK_OEM_MINUS, L"-", 1.0f}, {VK_OEM_PLUS, L"=", 1.0f},
            {VK_BACK, L"Bksp", 1.8f},
        },
        // Row 2: QWERTY
        {
            {VK_TAB, L"Tab", 1.4f},
            {'Q', L"Q", 1.0f}, {'W', L"W", 1.0f}, {'E', L"E", 1.0f}, {'R', L"R", 1.0f},
            {'T', L"T", 1.0f}, {'Y', L"Y", 1.0f}, {'U', L"U", 1.0f}, {'I', L"I", 1.0f},
            {'O', L"O", 1.0f}, {'P', L"P", 1.0f}, {VK_OEM_4, L"[", 1.0f}, {VK_OEM_6, L"]", 1.0f},
            {VK_OEM_5, L"\\", 1.4f},
        },
        // Row 3: ASDF
        {
            {VK_CAPITAL, L"Caps", 1.7f},
            {'A', L"A", 1.0f}, {'S', L"S", 1.0f}, {'D', L"D", 1.0f}, {'F', L"F", 1.0f},
            {'G', L"G", 1.0f}, {'H', L"H", 1.0f}, {'J', L"J", 1.0f}, {'K', L"K", 1.0f},
            {'L', L"L", 1.0f}, {VK_OEM_1, L";", 1.0f}, {VK_OEM_7, L"'", 1.0f},
            {VK_RETURN, L"Enter", 2.1f},
        },
        // Row 4: ZXCV + Up arrow
        {
            {VK_SHIFT, L"Shift", 2.0f},
            {'Z', L"Z", 1.0f}, {'X', L"X", 1.0f}, {'C', L"C", 1.0f}, {'V', L"V", 1.0f},
            {'B', L"B", 1.0f}, {'N', L"N", 1.0f}, {'M', L"M", 1.0f},
            {VK_OEM_COMMA, L",", 1.0f}, {VK_OEM_PERIOD, L".", 1.0f}, {VK_OEM_2, L"/", 1.0f},
            {VK_UP, L"↑", 1.2f}, {VK_DELETE, L"Del", 1.4f},
        },
        // Row 5: Modifiers + Space + Left/Down/Right
        {
            {VK_CONTROL, L"Ctrl", 1.5f},
            {VK_LWIN, L"Win", 1.2f},
            {VK_MENU, L"Alt", 1.3f},
            {VK_SPACE, L"Space", 5.2f},
            {VK_LEFT, L"←", 1.2f},
            {VK_DOWN, L"↓", 1.2f},
            {VK_RIGHT, L"→", 1.2f},
        },
    }};
    return kRows;
}

uint32_t NormalizeTestVk(WPARAM vk) noexcept {
    switch (vk) {
    case VK_LSHIFT:
    case VK_RSHIFT:
        return VK_SHIFT;
    case VK_LCONTROL:
    case VK_RCONTROL:
        return VK_CONTROL;
    case VK_LMENU:
    case VK_RMENU:
        return VK_MENU;
    case VK_RWIN:
        return VK_LWIN;
    default:
        return static_cast<uint32_t>(vk);
    }
}

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

IDWriteTextFormat* CreateFmt(IDWriteFactory* dw,
                             float sizePx,
                             DWRITE_FONT_WEIGHT weight) noexcept {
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
        sizePx,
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
            sizePx,
            L"vi-VN",
            &fmt
        );
    }
    if (SUCCEEDED(hr) && fmt) {
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        IDWriteInlineObject* ellipsis = nullptr;
        if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(fmt, &ellipsis)) && ellipsis) {
            DWRITE_TRIMMING trim{};
            trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
            (void)fmt->SetTrimming(&trim, ellipsis);
            ellipsis->Release();
        }
    }
    return fmt;
}

ID2D1LinearGradientBrush* CreateVertGrad(ID2D1RenderTarget* rt,
                                         const D2D1_COLOR_F& topCol,
                                         const D2D1_COLOR_F& botCol) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, topCol},
        {1.0f, botCol},
    };
    ID2D1GradientStopCollection* coll = nullptr;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &coll)) || !coll) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(0.0f, 1.0f)
    );
    (void)rt->CreateLinearGradientBrush(props, coll, &br);
    coll->Release();
    return br;
}

void FillGradRoundRect(const UiResources& ui,
                       ID2D1LinearGradientBrush* br,
                       const D2D1_RECT_F& r,
                       float radius,
                       const D2D1_COLOR_F& fallback) noexcept {
    if (!ui.rt || r.right <= r.left || r.bottom <= r.top) {
        return;
    }
    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }
    if (br) {
        br->SetStartPoint(D2D1::Point2F(r.left, r.top));
        br->SetEndPoint(D2D1::Point2F(r.left, r.bottom));
        br->SetOpacity(op);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), br);
    } else {
        draw::FillRoundRect(ui, r, radius, fallback);
    }
}

std::wstring FormatOneDecimal(double val, const wchar_t* unit) {
    wchar_t buf[64]{};
    ::swprintf_s(buf, L"%.1f %s", val, unit);
    return buf;
}

D2D1_COLOR_F DeadPixelColorForStep(int step) noexcept {
    switch (step % kDeadPixelColorCount) {
    case 0:  return D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f); // Pure White
    case 1:  return D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f); // Pure Black
    case 2:  return D2D1::ColorF(1.0f, 0.0f, 0.0f, 1.0f); // Pure Red
    case 3:  return D2D1::ColorF(0.0f, 1.0f, 0.0f, 1.0f); // Pure Green
    case 4:
    default: return D2D1::ColorF(0.0f, 0.0f, 1.0f, 1.0f); // Pure Blue
    }
}

const wchar_t* DeadPixelNameForStep(int step) noexcept {
    switch (step % kDeadPixelColorCount) {
    case 0:  return L"Trắng";
    case 1:  return L"Đen";
    case 2:  return L"Đỏ";
    case 3:  return L"Xanh lá";
    case 4:
    default: return L"Xanh dương";
    }
}

} // namespace

InventorySubView::InventorySubView() = default;

InventorySubView::~InventorySubView() {
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

void InventorySubView::SetCallbacks(InventorySubViewCallbacks cb) {
    callbacks_ = std::move(cb);
}

void InventorySubView::SetReport(const HardwareInventoryReport& report) {
    report_ = report;
}

void InventorySubView::SetBusy(bool scanning,
                               int step,
                               int total,
                               const std::wstring& label) {
    scanning_ = scanning;
    scanStep_ = step;
    scanTotal_ = total;
    scanLabel_ = label;
}

void InventorySubView::SetShowNewBadge(bool show) noexcept {
    showNewBadge_ = show;
}

void InventorySubView::SetSpeakerTesting(bool active, bool isLeft) noexcept {
    speakerTesting_ = active;
    speakerIsLeft_ = isLeft;
}

void InventorySubView::SetDiskSpeedState(bool running, int progressPct, const DiskSpeedResult& result) {
    diskSpeedRunning_ = running;
    diskSpeedProgressPct_ = (std::clamp)(progressPct, 0, 100);
    if (!running) {
        diskSpeedArmed_ = false;
    }
    diskSpeedResult_ = result;
}

void InventorySubView::SetThermalCapabilities(bool canRun, const std::wstring& reasonVi) {
    canRunThermal_ = canRun;
    thermalBlockedReason_ = reasonVi;
    if (!canRunThermal_) {
        thermalRunning_ = false;
    }
}

void InventorySubView::SetThermalState(bool running, const ThermalTestSample& sample) {
    thermalRunning_ = running;
    thermalSample_ = sample;
}

void InventorySubView::CloseFullscreenOverlay() noexcept {
    deadPixelActive_ = false;
}

void InventorySubView::EnsureIndependentResources(const UiResources& ui) noexcept {
    if (ui.dw && ui.dw != cachedDw_) {
        ReleaseIndependentResources();
        cachedDw_ = ui.dw;

        fmtTitle_     = CreateFmt(cachedDw_, 15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fmtGroup_     = CreateFmt(cachedDw_, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fmtBody_      = CreateFmt(cachedDw_, 13.0f, DWRITE_FONT_WEIGHT_REGULAR);
        fmtSmall_     = CreateFmt(cachedDw_, 12.0f, DWRITE_FONT_WEIGHT_REGULAR);
        fmtSmallBold_ = CreateFmt(cachedDw_, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fmtKeyCap_    = CreateFmt(cachedDw_, 10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    }
}

void InventorySubView::EnsureDeviceResources(const UiResources& ui) noexcept {
    if (!ui.rt) {
        return;
    }
    if (ui.rt == cachedRt_ && brPrimaryBtn_ && brPrimaryBtnHover_) {
        return;
    }
    ReleaseDeviceResources();
    cachedRt_ = ui.rt;
    brPrimaryBtn_      = CreateVertGrad(ui.rt, Theme::BTN_PRIMARY_TOP, Theme::BTN_PRIMARY_BOTTOM);
    brPrimaryBtnHover_ = CreateVertGrad(ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
}

void InventorySubView::ReleaseIndependentResources() noexcept {
    SafeRelease(fmtTitle_);
    SafeRelease(fmtGroup_);
    SafeRelease(fmtBody_);
    SafeRelease(fmtSmall_);
    SafeRelease(fmtSmallBold_);
    SafeRelease(fmtKeyCap_);
    cachedDw_ = nullptr;
}

void InventorySubView::ReleaseDeviceResources() noexcept {
    SafeRelease(brPrimaryBtn_);
    SafeRelease(brPrimaryBtnHover_);
    cachedRt_ = nullptr;
}

InventorySubView::LayoutMetrics InventorySubView::ComputeLayout(const D2D1_RECT_F& bounds) const {
    LayoutMetrics m{};
    const float x0 = bounds.left;
    const float x1 = (std::max)(x0 + 540.0f, bounds.right);
    const float y0 = bounds.top;
    const float y1 = (std::max)(y0 + 340.0f, bounds.bottom);
    const float totalW = x1 - x0;

    // 1. Top Header Strip (~54px)
    m.headerRect = D2D1::RectF(x0, y0, x1, y0 + kHeaderH);
    const float padX = 14.0f;
    const float btnH = 28.0f;
    const float btnY = y0 + (kHeaderH - btnH) * 0.5f;
    const float gap = 6.0f;
    const bool compact = (totalW < 760.0f);
    const float wFolder = compact ? 76.0f : 86.0f;
    const float wExport = compact ? 84.0f : 94.0f;
    const float wCopy   = compact ? 114.0f : 128.0f;
    const float wRescan = compact ? 66.0f : 74.0f;

    float rx = x1 - padX;
    m.btnOpenFolderRect = D2D1::RectF(rx - wFolder, btnY, rx, btnY + btnH);
    rx = m.btnOpenFolderRect.left - gap;
    m.btnExportRect     = D2D1::RectF(rx - wExport, btnY, rx, btnY + btnH);
    rx = m.btnExportRect.left - gap;
    m.btnCopyRect       = D2D1::RectF(rx - wCopy, btnY, rx, btnY + btnH);
    rx = m.btnCopyRect.left - gap;
    m.btnRescanRect     = D2D1::RectF(rx - wRescan, btnY, rx, btnY + btnH);

    m.titleRect = D2D1::RectF(x0 + padX, y0 + 4.0f, (std::max)(x0 + padX + 100.0f, m.btnRescanRect.left - 10.0f), y0 + kHeaderH - 4.0f);

    // 2. Main Scrollable Spec-Sheet Frame
    const float sheetTop = m.headerRect.bottom + kSectionGap;
    m.sheetFrameRect = D2D1::RectF(x0, sheetTop, x1, (std::max)(sheetTop + 200.0f, y1));
    m.sheetViewportRect = D2D1::RectF(
        m.sheetFrameRect.left + 1.0f,
        m.sheetFrameRect.top + 1.0f,
        m.sheetFrameRect.right - 12.0f,
        m.sheetFrameRect.bottom - 2.0f
    );
    const float vpH = (std::max)(80.0f, m.sheetViewportRect.bottom - m.sheetViewportRect.top);
    const float scrollY = scroll_.CurrentY();
    const float cL = m.sheetViewportRect.left + 14.0f;
    const float cR = m.sheetViewportRect.right - 6.0f;

    float cy = m.sheetViewportRect.top + 12.0f - scrollY;
    const float startY = cy;

    // Grouped Typography Spec Tables (respecting group.visible — automatically hides Battery on Desktop!)
    if (report_.valid && !report_.groups.empty()) {
        for (size_t gi = 0; gi < report_.groups.size(); ++gi) {
            const auto& g = report_.groups[gi];
            if (!g.visible || g.rows.empty()) {
                continue;
            }
            SpecGroupLayout gl{};
            gl.groupIndex = gi;
            gl.headerRect = D2D1::RectF(cL, cy, cR, cy + kGroupHeaderH);
            gl.firstRowLayout = m.rowLayouts.size();
            gl.rowCount = g.rows.size();
            cy += kGroupHeaderH + 2.0f;

            for (size_t ri = 0; ri < g.rows.size(); ++ri) {
                const bool hasNote = !g.rows[ri].note.empty();
                const float rh = hasNote ? kSpecRowWithNoteH : kSpecRowNormalH;
                m.rowLayouts.push_back({D2D1::RectF(cL, cy, cR, cy + rh), gi, ri, hasNote});
                cy += rh;
            }
            m.groupLayouts.push_back(gl);
            cy += 10.0f;
        }
    } else {
        cy += 58.0f;
    }

    // 3. Compact "Thử nhanh" (C4 Opt-in) Panel at bottom of scrollable area
    m.quickTestsHeaderRect = D2D1::RectF(cL, cy, cR, cy + kGroupHeaderH);
    cy += kGroupHeaderH + 6.0f;

    // 3a. Thử màn hình (Dead-pixel overlay)
    {
        const float rh = 44.0f;
        m.screenRowRect = D2D1::RectF(cL, cy, cR, cy + rh);
        const float bW = 112.0f;
        m.btnTestScreenRect = D2D1::RectF(cR - bW, cy + 8.0f, cR, cy + rh - 8.0f);
        cy += rh + 4.0f;
    }

    // 3b. Thử bàn phím (Interactive keymap)
    {
        const float rh = 44.0f;
        m.keyboardRowRect = D2D1::RectF(cL, cy, cR, cy + rh);
        const float bW = 112.0f;
        m.btnToggleKeyboardRect = D2D1::RectF(cR - bW, cy + 8.0f, cR, cy + rh - 8.0f);
        if (keyboardTestOpen_) {
            m.btnResetKeyboardRect = D2D1::RectF(m.btnToggleKeyboardRect.left - 6.0f - 70.0f, cy + 8.0f,
                                                 m.btnToggleKeyboardRect.left - 6.0f, cy + rh - 8.0f);
        }
        cy += rh;
        if (keyboardTestOpen_) {
            cy += 6.0f;
            m.keyboardGridRect = D2D1::RectF(cL, cy, cR, cy + kKeyboardGridH);
            cy += kKeyboardGridH + 8.0f;
        } else {
            cy += 4.0f;
        }
    }

    // 3c. Thử loa (Left / Right / Stop)
    {
        const float rh = 44.0f;
        m.speakerRowRect = D2D1::RectF(cL, cy, cR, cy + rh);
        const float wStop = 60.0f;
        const float wChan = 78.0f;
        m.btnSpeakerStopRect  = D2D1::RectF(cR - wStop, cy + 8.0f, cR, cy + rh - 8.0f);
        m.btnSpeakerRightRect = D2D1::RectF(m.btnSpeakerStopRect.left - 6.0f - wChan, cy + 8.0f,
                                            m.btnSpeakerStopRect.left - 6.0f, cy + rh - 8.0f);
        m.btnSpeakerLeftRect  = D2D1::RectF(m.btnSpeakerRightRect.left - 6.0f - wChan, cy + 8.0f,
                                            m.btnSpeakerRightRect.left - 6.0f, cy + rh - 8.0f);
        cy += rh + 4.0f;
    }

    // 3d. Thử tốc độ ổ cứng (2-step inline opt-in: 256 MB temp file + immediate delete)
    {
        const float rh = diskSpeedArmed_ ? 56.0f : 44.0f;
        m.diskRowRect = D2D1::RectF(cL, cy, cR, cy + rh);
        const float bTop = cy + (rh - 28.0f) * 0.5f;
        const float bBot = bTop + 28.0f;
        if (diskSpeedRunning_) {
            m.btnDiskSecondaryRect = D2D1::RectF(cR - 72.0f, bTop, cR, bBot);
        } else if (diskSpeedArmed_) {
            m.btnDiskSecondaryRect = D2D1::RectF(cR - 64.0f, bTop, cR, bBot);
            m.btnDiskPrimaryRect   = D2D1::RectF(m.btnDiskSecondaryRect.left - 6.0f - 108.0f, bTop,
                                                 m.btnDiskSecondaryRect.left - 6.0f, bBot);
        } else {
            m.btnDiskPrimaryRect = D2D1::RectF(cR - 134.0f, bTop, cR, bBot);
        }
        cy += rh + 4.0f;
    }

    // 3e. Thử tải nhiệt — COMPLETELY HIDDEN when !canRunThermal_
    m.showThermalRow = canRunThermal_;
    if (m.showThermalRow) {
        const float rh = 48.0f;
        m.thermalRowRect = D2D1::RectF(cL, cy, cR, cy + rh);
        const float bW = thermalRunning_ ? 76.0f : 134.0f;
        const float bTop = cy + (rh - 28.0f) * 0.5f;
        m.btnThermalActionRect = D2D1::RectF(cR - bW, bTop, cR, bTop + 28.0f);
        cy += rh + 8.0f;
    }

    m.contentHeight = (std::max)(40.0f, (cy - startY) + 18.0f);
    m.maxScroll = (std::max)(0.0f, m.contentHeight - vpH);

    const float stR = m.sheetFrameRect.right - 3.0f;
    const float stL = stR - kScrollbarW;
    m.scrollTrackRect = D2D1::RectF(stL, m.sheetViewportRect.top + 4.0f, stR, m.sheetViewportRect.bottom - 4.0f);
    if (m.maxScroll > 0.5f) {
        const float trH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float visR = (std::clamp)(vpH / m.contentHeight, 0.12f, 1.0f);
        const float thH = (std::max)(28.0f, trH * visR);
        const float sRatio = (std::clamp)(scrollY / m.maxScroll, 0.0f, 1.0f);
        const float thTop = m.scrollTrackRect.top + (trH - thH) * sRatio;
        m.scrollThumbRect = D2D1::RectF(stL, thTop, stR, thTop + thH);
    }

    return m;
}

InventorySubView::HitTarget InventorySubView::HitTest(float x, float y, const LayoutMetrics& m) const {
    if (deadPixelActive_) {
        return {HitKind::DeadPixelCanvas, 0};
    }

    if (draw::PointInRect(x, y, m.headerRect)) {
        if (!scanning_ && draw::PointInRect(x, y, m.btnRescanRect)) {
            return {HitKind::BtnRescan, 0};
        }
        if (report_.valid && !scanning_ && draw::PointInRect(x, y, m.btnCopyRect)) {
            return {HitKind::BtnCopySpecs, 0};
        }
        if (report_.valid && !scanning_ && draw::PointInRect(x, y, m.btnExportRect)) {
            return {HitKind::BtnExportReport, 0};
        }
        if (draw::PointInRect(x, y, m.btnOpenFolderRect)) {
            return {HitKind::BtnOpenReportsFolder, 0};
        }
        return {};
    }

    if (draw::PointInRect(x, y, m.sheetFrameRect)) {
        if (m.maxScroll > 0.5f) {
            const D2D1_RECT_F thumbHit = D2D1::RectF(
                m.scrollThumbRect.left - 4.0f, m.scrollThumbRect.top,
                m.scrollThumbRect.right + 3.0f, m.scrollThumbRect.bottom);
            if (draw::PointInRect(x, y, thumbHit)) {
                return {HitKind::ScrollbarThumb, 0};
            }
            const D2D1_RECT_F trackHit = D2D1::RectF(
                m.scrollTrackRect.left - 4.0f, m.scrollTrackRect.top,
                m.scrollTrackRect.right + 3.0f, m.scrollTrackRect.bottom);
            if (draw::PointInRect(x, y, trackHit)) {
                return {HitKind::ScrollbarTrack, 0};
            }
        }

        if (draw::PointInRect(x, y, m.sheetViewportRect)) {
            if (draw::PointInRect(x, y, m.btnTestScreenRect)) {
                return {HitKind::BtnTestScreen, 0};
            }
            if (draw::PointInRect(x, y, m.btnToggleKeyboardRect)) {
                return {HitKind::BtnToggleKeyboardTest, 0};
            }
            if (keyboardTestOpen_ && draw::PointInRect(x, y, m.btnResetKeyboardRect)) {
                return {HitKind::BtnResetKeyboardTest, 0};
            }
            if (draw::PointInRect(x, y, m.btnSpeakerLeftRect)) {
                return {HitKind::BtnSpeakerLeft, 0};
            }
            if (draw::PointInRect(x, y, m.btnSpeakerRightRect)) {
                return {HitKind::BtnSpeakerRight, 0};
            }
            if (speakerTesting_ && draw::PointInRect(x, y, m.btnSpeakerStopRect)) {
                return {HitKind::BtnSpeakerStop, 0};
            }
            if (diskSpeedRunning_) {
                if (draw::PointInRect(x, y, m.btnDiskSecondaryRect)) {
                    return {HitKind::BtnDiskSpeedCancel, 0};
                }
            } else if (diskSpeedArmed_) {
                if (draw::PointInRect(x, y, m.btnDiskPrimaryRect)) {
                    return {HitKind::BtnDiskSpeedConfirm, 0};
                }
                if (draw::PointInRect(x, y, m.btnDiskSecondaryRect)) {
                    return {HitKind::BtnDiskSpeedCancel, 0};
                }
            } else {
                if (draw::PointInRect(x, y, m.btnDiskPrimaryRect)) {
                    return {HitKind::BtnDiskSpeedArm, 0};
                }
            }
            if (m.showThermalRow && draw::PointInRect(x, y, m.btnThermalActionRect)) {
                return {thermalRunning_ ? HitKind::BtnThermalStop : HitKind::BtnThermalRun, 0};
            }
        }
    }

    return {};
}

void InventorySubView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }
    EnsureIndependentResources(ui);
    EnsureDeviceResources(ui);

    lastBounds_ = bounds;
    hasLastBounds_ = true;

    if (deadPixelActive_) {
        RenderFullscreenOverlay(ui, bounds);
        return;
    }

    LayoutMetrics m = ComputeLayout(bounds);
    scroll_.SetMaxScroll(m.maxScroll);
    m = ComputeLayout(bounds);

    ui.rt->PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_ALIASED);

    RenderTopHeader(ui, m);
    RenderSpecSheetAndTests(ui, m);

    ui.rt->PopAxisAlignedClip();
}

void InventorySubView::RenderFullscreenOverlay(const UiResources& ui, const D2D1_RECT_F& fullBounds) const {
    if (!deadPixelActive_ || !ui.rt || !ui.brush) {
        return;
    }
    // Pure primary solid color fill for dead-pixel inspection (ZERO PushLayer, ZERO hardcoded hex)
    ui.brush->SetColor(DeadPixelColorForStep(deadPixelStep_));
    ui.rt->FillRectangle(fullBounds, ui.brush);

    // Subtle non-intrusive bottom-center pill with color name and exit hint (0.0% CPU idle)
    const float w = (std::min)(430.0f, (fullBounds.right - fullBounds.left) - 40.0f);
    const float cx = (fullBounds.left + fullBounds.right) * 0.5f;
    const D2D1_RECT_F hintR = D2D1::RectF(
        cx - w * 0.5f,
        fullBounds.bottom - 52.0f,
        cx + w * 0.5f,
        fullBounds.bottom - 22.0f
    );
    draw::FillRoundRect(ui, hintR, 10.0f, Theme::WithAlpha(Theme::BG_CARD, 0.92f));
    draw::DrawRoundRect(ui, hintR, 10.0f, Theme::BORDER_DEFAULT, 1.0f);

    const std::wstring txt =
        std::wstring(DeadPixelNameForStep(deadPixelStep_)) + L" (" +
        std::to_wstring((deadPixelStep_ % kDeadPixelColorCount) + 1) + L"/" +
        std::to_wstring(kDeadPixelColorCount) +
        L")  •  Bấm chuột / Space để đổi màu  •  Esc để thoát";
    DrawTextNoSnap(ui, txt, fmtSmallBold_, hintR, Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_CENTER);
}

void InventorySubView::RenderTopHeader(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.headerRect;
    draw::FillRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BG);
    draw::DrawRoundRect(ui, r, Theme::RADIUS_CARD, Theme::HC52_CANVAS_BORDER, 1.0f);

    const std::wstring title = L"Linh kiện hệ thống";
    const float titleTop = m.titleRect.top + 2.0f;
    const float titleMid = m.titleRect.top + 24.0f;
    const float titleBot = m.titleRect.bottom;

    constexpr float kNewChipW = 36.0f;
    constexpr float kNewChipGap = 8.0f;
    const float titleW = draw::MeasureTextWidth(ui, title, fmtTitle_ ? fmtTitle_ : ui.fontHeading, 240.0f);
    DrawTextNoSnap(
        ui, title, fmtTitle_,
        D2D1::RectF(m.titleRect.left, titleTop, m.titleRect.right, titleMid),
        Theme::TEXT_PRIMARY
    );
    if (showNewBadge_) {
        const float chipL = (std::min)(m.titleRect.right - kNewChipW, m.titleRect.left + titleW + kNewChipGap);
        if (chipL >= m.titleRect.left + 60.0f) {
            const D2D1_RECT_F chipR = D2D1::RectF(chipL, titleTop + 2.0f, chipL + kNewChipW, titleMid - 2.0f);
            draw::FillRoundRect(ui, chipR, 6.0f, Theme::W53_NEW_BG);
            draw::DrawRoundRect(ui, chipR, 6.0f, Theme::W53_NEW_BORDER, 1.0f);
            DrawTextNoSnap(ui, L"Mới", fmtSmallBold_, chipR, Theme::W53_NEW_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }

    std::wstring sub;
    if (scanning_) {
        sub = L"Đang đọc thông số (" + std::to_wstring(scanStep_) + L"/" +
              std::to_wstring((std::max)(1, scanTotal_)) + L")" +
              (scanLabel_.empty() ? L"..." : (L" • " + scanLabel_));
    } else if (report_.valid && !report_.scannedAt.empty()) {
        sub = L"100% chỉ đọc • Quét lúc " + report_.scannedAt;
    } else {
        sub = L"Thông số phần cứng thật (đã ẩn Serial, MAC và thông tin cá nhân)";
    }
    DrawTextNoSnap(
        ui, sub, fmtSmall_,
        D2D1::RectF(m.titleRect.left, titleMid, m.titleRect.right, titleBot),
        scanning_ ? Theme::ACCENT_TEXT : Theme::W53_SPEC_KEY_TEXT
    );

    // Header buttons
    auto drawCondSecBtn = [&](const D2D1_RECT_F& br, const wchar_t* lbl, HitKind hk, bool enabled) {
        if (enabled) {
            draw::DrawSecondaryButton(ui, br, lbl, hover_.kind == hk, pressed_.kind == hk, 8.0f);
        } else {
            draw::FillRoundRect(ui, br, 8.0f, Theme::HC52_DRAWER_ROW_LOCKED);
            draw::DrawRoundRect(ui, br, 8.0f, Theme::HC52_CANVAS_BORDER, 1.0f);
            DrawTextNoSnap(ui, lbl, fmtSmall_, br, Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    };

    drawCondSecBtn(m.btnRescanRect, scanning_ ? L"Đang quét" : L"Quét lại", HitKind::BtnRescan, !scanning_);
    drawCondSecBtn(m.btnCopyRect, L"Sao chép thông số", HitKind::BtnCopySpecs, report_.valid && !scanning_);
    drawCondSecBtn(m.btnExportRect, L"Xuất báo cáo", HitKind::BtnExportReport, report_.valid && !scanning_);
    drawCondSecBtn(m.btnOpenFolderRect, L"Mở thư mục", HitKind::BtnOpenReportsFolder, true);
}

void InventorySubView::RenderSpecSheetAndTests(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& frame = m.sheetFrameRect;
    draw::FillRoundRect(ui, frame, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BG);
    draw::DrawRoundRect(ui, frame, Theme::RADIUS_CARD, Theme::HC52_DRAWER_BORDER, 1.0f);

    ui.rt->PushAxisAlignedClip(m.sheetViewportRect, D2D1_ANTIALIAS_MODE_ALIASED);

    // 1. Typography Spec-Sheet Groups
    if (m.groupLayouts.empty()) {
        const D2D1_RECT_F emptyR = D2D1::RectF(
            m.sheetViewportRect.left + 16.0f,
            m.sheetViewportRect.top + 18.0f - scroll_.CurrentY(),
            m.sheetViewportRect.right - 16.0f,
            m.sheetViewportRect.top + 56.0f - scroll_.CurrentY()
        );
        DrawTextNoSnap(
            ui,
            scanning_ ? L"Đang thu thập thông số linh kiện từ Windows..."
                      : L"Chưa có dữ liệu linh kiện — bấm \"Quét lại\" để đọc cấu hình máy thật.",
            fmtBody_,
            emptyR,
            Theme::TEXT_SECONDARY
        );
    } else {
        for (const auto& gl : m.groupLayouts) {
            const auto& group = report_.groups[gl.groupIndex];
            if (gl.headerRect.bottom >= m.sheetViewportRect.top - 4.0f &&
                gl.headerRect.top <= m.sheetViewportRect.bottom + 4.0f) {
                draw::FillRoundRect(ui, gl.headerRect, 7.0f, Theme::W53_SPEC_GROUP_BG);
                draw::FillRoundRect(
                    ui,
                    D2D1::RectF(gl.headerRect.left + 2.0f, gl.headerRect.top + 6.0f,
                                gl.headerRect.left + 5.0f, gl.headerRect.bottom - 6.0f),
                    1.5f,
                    Theme::ACCENT_PRIMARY
                );
                DrawTextNoSnap(
                    ui, group.title, fmtGroup_,
                    D2D1::RectF(gl.headerRect.left + 12.0f, gl.headerRect.top, gl.headerRect.right - 10.0f, gl.headerRect.bottom),
                    Theme::TEXT_PRIMARY
                );
            }

            for (size_t k = 0; k < gl.rowCount; ++k) {
                const auto& rl = m.rowLayouts[gl.firstRowLayout + k];
                if (rl.rect.bottom < m.sheetViewportRect.top - 4.0f ||
                    rl.rect.top > m.sheetViewportRect.bottom + 4.0f) {
                    continue;
                }
                const auto& row = group.rows[rl.rowIndex];
                const float rw = (std::max)(180.0f, rl.rect.right - rl.rect.left);
                const float keyL = rl.rect.left + 10.0f;
                const float valL = rl.rect.left + rw * 0.34f;
                const float valR = rl.rect.right - 8.0f;

                DrawTextNoSnap(
                    ui, row.label, fmtSmall_,
                    D2D1::RectF(keyL, rl.rect.top, valL - 10.0f, rl.rect.bottom),
                    Theme::W53_SPEC_KEY_TEXT
                );

                const D2D1_COLOR_F valCol = row.warn ? Theme::W53_HEALTH_WARN : Theme::TEXT_PRIMARY;
                if (rl.hasNote) {
                    DrawTextNoSnap(
                        ui, row.value, fmtSmallBold_,
                        D2D1::RectF(valL, rl.rect.top + 4.0f, valR, rl.rect.top + 23.0f),
                        valCol
                    );
                    DrawTextNoSnap(
                        ui, row.note, fmtSmall_,
                        D2D1::RectF(valL, rl.rect.top + 23.0f, valR, rl.rect.bottom - 3.0f),
                        row.warn ? Theme::W53_HEALTH_WARN : Theme::W53_SPEC_KEY_TEXT
                    );
                } else {
                    DrawTextNoSnap(
                        ui, row.value, fmtSmallBold_,
                        D2D1::RectF(valL, rl.rect.top, valR, rl.rect.bottom),
                        valCol
                    );
                }

                draw::DrawLine(ui, rl.rect.left + 4.0f, rl.rect.bottom, rl.rect.right - 4.0f, rl.rect.bottom,
                               Theme::W53_SPEC_DIVIDER, 1.0f);
            }
        }
    }

    // 2. Compact C4 Opt-in "Thử nhanh" Panel
    {
        const D2D1_RECT_F& qh = m.quickTestsHeaderRect;
        if (qh.bottom >= m.sheetViewportRect.top - 4.0f && qh.top <= m.sheetViewportRect.bottom + 4.0f) {
            draw::FillRoundRect(ui, qh, 7.0f, Theme::W53_SPEC_GROUP_BG);
            draw::FillRoundRect(
                ui,
                D2D1::RectF(qh.left + 2.0f, qh.top + 6.0f, qh.left + 5.0f, qh.bottom - 6.0f),
                1.5f,
                Theme::W53_BANNER_ACCENT
            );
            DrawTextNoSnap(
                ui, L"Thử nhanh phần cứng (Tùy chọn — chỉ chạy khi bạn bấm)",
                fmtGroup_,
                D2D1::RectF(qh.left + 12.0f, qh.top, qh.right - 10.0f, qh.bottom),
                Theme::TEXT_PRIMARY
            );
        }

        // 2a. Thử màn hình (Dead-pixel overlay)
        {
            const D2D1_RECT_F& rr = m.screenRowRect;
            DrawTextNoSnap(
                ui, L"Thử màn hình (Điểm chết)", fmtSmallBold_,
                D2D1::RectF(rr.left + 10.0f, rr.top + 4.0f, m.btnTestScreenRect.left - 10.0f, rr.top + 22.0f),
                Theme::TEXT_PRIMARY
            );
            DrawTextNoSnap(
                ui, L"Mở màu đơn sắc Trắng / Đen / Đỏ / Xanh lá / Xanh dương — bấm Space đổi màu, Esc thoát.",
                fmtSmall_,
                D2D1::RectF(rr.left + 10.0f, rr.top + 22.0f, m.btnTestScreenRect.left - 10.0f, rr.bottom - 2.0f),
                Theme::W53_SPEC_KEY_TEXT
            );
            draw::DrawSecondaryButton(
                ui, m.btnTestScreenRect, L"Thử màn hình",
                hover_.kind == HitKind::BtnTestScreen,
                pressed_.kind == HitKind::BtnTestScreen,
                8.0f
            );
            draw::DrawLine(ui, rr.left + 4.0f, rr.bottom, rr.right - 4.0f, rr.bottom, Theme::W53_SPEC_DIVIDER, 1.0f);
        }

        // 2b. Thử bàn phím (Interactive keymap)
        {
            const D2D1_RECT_F& rr = m.keyboardRowRect;
            const float textRight = keyboardTestOpen_ ? (m.btnResetKeyboardRect.left - 10.0f) : (m.btnToggleKeyboardRect.left - 10.0f);
            DrawTextNoSnap(
                ui, L"Thử bàn phím", fmtSmallBold_,
                D2D1::RectF(rr.left + 10.0f, rr.top + 4.0f, textRight, rr.top + 22.0f),
                Theme::TEXT_PRIMARY
            );
            const std::wstring kbSub = keyboardTestOpen_
                ? (L"Bấm bất kỳ phím nào để kiểm tra phản hồi • Đã bấm " + std::to_wstring(testedVks_.size()) + L" phím")
                : L"Mở sơ đồ phím tương tác để kiểm tra phím kẹt hoặc liệt.";
            DrawTextNoSnap(
                ui, kbSub, fmtSmall_,
                D2D1::RectF(rr.left + 10.0f, rr.top + 22.0f, textRight, rr.bottom - 2.0f),
                Theme::W53_SPEC_KEY_TEXT
            );
            if (keyboardTestOpen_) {
                draw::DrawSecondaryButton(
                    ui, m.btnResetKeyboardRect, L"Đặt lại",
                    hover_.kind == HitKind::BtnResetKeyboardTest,
                    pressed_.kind == HitKind::BtnResetKeyboardTest,
                    8.0f
                );
            }
            draw::DrawSecondaryButton(
                ui, m.btnToggleKeyboardRect, keyboardTestOpen_ ? L"Ẩn bàn phím" : L"Thử bàn phím",
                hover_.kind == HitKind::BtnToggleKeyboardTest,
                pressed_.kind == HitKind::BtnToggleKeyboardTest,
                8.0f
            );
            if (keyboardTestOpen_) {
                RenderKeyboardGrid(ui, m.keyboardGridRect);
                draw::DrawLine(ui, m.keyboardGridRect.left + 4.0f, m.keyboardGridRect.bottom + 4.0f,
                               m.keyboardGridRect.right - 4.0f, m.keyboardGridRect.bottom + 4.0f,
                               Theme::W53_SPEC_DIVIDER, 1.0f);
            } else {
                draw::DrawLine(ui, rr.left + 4.0f, rr.bottom, rr.right - 4.0f, rr.bottom, Theme::W53_SPEC_DIVIDER, 1.0f);
            }
        }

        // 2c. Thử loa (Left / Right / Stop)
        {
            const D2D1_RECT_F& rr = m.speakerRowRect;
            const float textRight = m.btnSpeakerLeftRect.left - 10.0f;
            DrawTextNoSnap(
                ui, L"Thử loa (Âm lượng nhẹ)", fmtSmallBold_,
                D2D1::RectF(rr.left + 10.0f, rr.top + 4.0f, textRight, rr.top + 22.0f),
                Theme::TEXT_PRIMARY
            );
            const std::wstring spkSub = speakerTesting_
                ? (speakerIsLeft_ ? L"Đang phát âm mẫu kênh Trái (âm lượng nhỏ)..." : L"Đang phát âm mẫu kênh Phải (âm lượng nhỏ)...")
                : L"Phát âm thử êm dịu riêng từng kênh Trái / Phải.";
            DrawTextNoSnap(
                ui, spkSub, fmtSmall_,
                D2D1::RectF(rr.left + 10.0f, rr.top + 22.0f, textRight, rr.bottom - 2.0f),
                speakerTesting_ ? Theme::ACCENT_TEXT : Theme::W53_SPEC_KEY_TEXT
            );

            auto drawChanBtn = [&](const D2D1_RECT_F& br, const wchar_t* lbl, HitKind hk, bool active) {
                if (active) {
                    draw::FillRoundRect(ui, br, 8.0f, Theme::HC52_CHIP_ACTIVE_BG);
                    draw::DrawRoundRect(ui, br, 8.0f, Theme::HC52_CHIP_ACTIVE_BORDER, 1.2f);
                    DrawTextNoSnap(ui, lbl, fmtSmallBold_, br, Theme::HC52_CHIP_ACTIVE_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER);
                } else {
                    draw::DrawSecondaryButton(ui, br, lbl, hover_.kind == hk, pressed_.kind == hk, 8.0f);
                }
            };
            drawChanBtn(m.btnSpeakerLeftRect, L"Loa trái", HitKind::BtnSpeakerLeft, speakerTesting_ && speakerIsLeft_);
            drawChanBtn(m.btnSpeakerRightRect, L"Loa phải", HitKind::BtnSpeakerRight, speakerTesting_ && !speakerIsLeft_);
            if (speakerTesting_) {
                draw::DrawSecondaryButton(
                    ui, m.btnSpeakerStopRect, L"Dừng",
                    hover_.kind == HitKind::BtnSpeakerStop,
                    pressed_.kind == HitKind::BtnSpeakerStop,
                    8.0f
                );
            } else {
                draw::FillRoundRect(ui, m.btnSpeakerStopRect, 8.0f, Theme::HC52_DRAWER_ROW_LOCKED);
                draw::DrawRoundRect(ui, m.btnSpeakerStopRect, 8.0f, Theme::HC52_CANVAS_BORDER, 1.0f);
                DrawTextNoSnap(ui, L"Dừng", fmtSmall_, m.btnSpeakerStopRect, Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_CENTER);
            }
            draw::DrawLine(ui, rr.left + 4.0f, rr.bottom, rr.right - 4.0f, rr.bottom, Theme::W53_SPEC_DIVIDER, 1.0f);
        }

        // 2d. Thử tốc độ ổ cứng (2-step inline opt-in, 256 MB temp file deleted immediately)
        {
            const D2D1_RECT_F& rr = m.diskRowRect;
            const float btnLeft = diskSpeedRunning_
                ? m.btnDiskSecondaryRect.left
                : m.btnDiskPrimaryRect.left;
            const float textRight = btnLeft - 10.0f;

            DrawTextNoSnap(
                ui, L"Thử tốc độ ổ cứng (256 MB)", fmtSmallBold_,
                D2D1::RectF(rr.left + 10.0f, rr.top + 4.0f, textRight, rr.top + 22.0f),
                Theme::TEXT_PRIMARY
            );

            std::wstring diskSub;
            D2D1_COLOR_F diskSubCol = Theme::W53_SPEC_KEY_TEXT;
            if (diskSpeedRunning_) {
                diskSub = L"Đang đo tốc độ ghi / đọc tuần tự... " + std::to_wstring(diskSpeedProgressPct_) + L"%";
                diskSubCol = Theme::ACCENT_TEXT;
            } else if (diskSpeedArmed_) {
                diskSub = L"Sẽ ghi 256 MB tạm thời lên ổ hệ thống rồi xóa ngay (từ chối nếu trống < 2 GB).";
                diskSubCol = Theme::W53_HEALTH_WARN;
            } else if (diskSpeedResult_.ok) {
                diskSub = L"Ghi: " + FormatOneDecimal(diskSpeedResult_.writeMBps, L"MB/s") +
                          L"  •  Đọc: " + FormatOneDecimal(diskSpeedResult_.readMBps, L"MB/s");
                diskSubCol = Theme::W53_HEALTH_OK;
            } else if (!diskSpeedResult_.errorVi.empty()) {
                diskSub = diskSpeedResult_.errorVi;
                diskSubCol = Theme::W53_HEALTH_WARN;
            } else {
                diskSub = L"Đo tốc độ đọc/ghi tuần tự thực tế (tự xóa tệp tạm sau khi xong).";
            }

            DrawTextNoSnap(
                ui, diskSub, fmtSmall_,
                D2D1::RectF(rr.left + 10.0f, rr.top + 22.0f, textRight, rr.bottom - 2.0f),
                diskSubCol,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true
            );

            if (diskSpeedRunning_) {
                draw::DrawSecondaryButton(
                    ui, m.btnDiskSecondaryRect, L"Hủy",
                    hover_.kind == HitKind::BtnDiskSpeedCancel,
                    pressed_.kind == HitKind::BtnDiskSpeedCancel,
                    8.0f
                );
            } else if (diskSpeedArmed_) {
                const bool hov = (hover_.kind == HitKind::BtnDiskSpeedConfirm);
                FillGradRoundRect(ui, hov ? brPrimaryBtnHover_ : brPrimaryBtn_,
                                  m.btnDiskPrimaryRect, 8.0f, Theme::ACCENT_PRIMARY);
                DrawTextNoSnap(ui, L"Xác nhận chạy", fmtSmallBold_, m.btnDiskPrimaryRect,
                               Theme::TEXT_ON_ACCENT, DWRITE_TEXT_ALIGNMENT_CENTER);
                draw::DrawSecondaryButton(
                    ui, m.btnDiskSecondaryRect, L"Hủy",
                    hover_.kind == HitKind::BtnDiskSpeedCancel,
                    pressed_.kind == HitKind::BtnDiskSpeedCancel,
                    8.0f
                );
            } else {
                draw::DrawSecondaryButton(
                    ui, m.btnDiskPrimaryRect, L"Thử tốc độ ổ cứng",
                    hover_.kind == HitKind::BtnDiskSpeedArm,
                    pressed_.kind == HitKind::BtnDiskSpeedArm,
                    8.0f
                );
            }
            if (m.showThermalRow) {
                draw::DrawLine(ui, rr.left + 4.0f, rr.bottom, rr.right - 4.0f, rr.bottom, Theme::W53_SPEC_DIVIDER, 1.0f);
            }
        }

        // 2e. Thử tải nhiệt — ONLY rendered when canRunThermal_ == true (AC + readable CPU temp)
        if (m.showThermalRow) {
            const D2D1_RECT_F& rr = m.thermalRowRect;
            const float textRight = m.btnThermalActionRect.left - 10.0f;
            DrawTextNoSnap(
                ui, L"Thử tải nhiệt ngắn (tối đa 60 giây)", fmtSmallBold_,
                D2D1::RectF(rr.left + 10.0f, rr.top + 4.0f, textRight, rr.top + 22.0f),
                Theme::TEXT_PRIMARY
            );

            std::wstring thSub;
            D2D1_COLOR_F thCol = Theme::W53_SPEC_KEY_TEXT;
            if (thermalRunning_) {
                thSub = L"Đang chạy " + std::to_wstring(thermalSample_.elapsedSec) + L"/60s";
                if (thermalSample_.tempC > 0.0) {
                    thSub += L"  •  Nhiệt: " + FormatOneDecimal(thermalSample_.tempC, L"°C");
                }
                if (thermalSample_.mhz > 0u) {
                    thSub += L"  •  Xung: " + std::to_wstring(thermalSample_.mhz) + L" MHz";
                }
                thCol = (thermalSample_.tempC >= 85.0) ? Theme::W53_HEALTH_WARN : Theme::ACCENT_TEXT;
            } else if (!thermalSample_.stopReasonVi.empty()) {
                thSub = thermalSample_.stopReasonVi;
                thCol = thermalSample_.autoStopped ? Theme::W53_HEALTH_WARN : Theme::W53_HEALTH_OK;
            } else {
                thSub = L"Tự dừng an toàn nếu CPU chạm 92°C hoặc tụt xung > 25%.";
            }
            DrawTextNoSnap(
                ui, thSub, fmtSmall_,
                D2D1::RectF(rr.left + 10.0f, rr.top + 22.0f, textRight, rr.bottom - 2.0f),
                thCol
            );

            if (thermalRunning_) {
                const bool hov = (hover_.kind == HitKind::BtnThermalStop);
                draw::FillRoundRect(ui, m.btnThermalActionRect, 8.0f, hov ? Theme::HC52_RISK_BG : Theme::BG_CARD);
                draw::DrawRoundRect(ui, m.btnThermalActionRect, 8.0f, Theme::HC52_RISK_BORDER, 1.0f);
                DrawTextNoSnap(ui, L"Dừng", fmtSmallBold_, m.btnThermalActionRect,
                               Theme::HC52_RISK_ACCENT, DWRITE_TEXT_ALIGNMENT_CENTER);
            } else {
                draw::DrawSecondaryButton(
                    ui, m.btnThermalActionRect, L"Chạy tải nhiệt",
                    hover_.kind == HitKind::BtnThermalRun,
                    pressed_.kind == HitKind::BtnThermalRun,
                    8.0f
                );
            }
        }
    }

    ui.rt->PopAxisAlignedClip();

    if (m.maxScroll > 0.5f) {
        const bool activeBar = draggingScrollbar_ || hover_.kind == HitKind::ScrollbarThumb;
        draw::FillRoundRect(ui, m.scrollThumbRect, kScrollbarW * 0.5f,
                            activeBar ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
    }
}

void InventorySubView::RenderKeyboardGrid(const UiResources& ui, const D2D1_RECT_F& gridRect) const {
    draw::FillRoundRect(ui, gridRect, 10.0f, Theme::HC52_CANVAS_BG);
    draw::DrawRoundRect(ui, gridRect, 10.0f, Theme::HC52_CANVAS_BORDER, 1.0f);

    const auto& rows = GetKeymapRows();
    const float pad = 8.0f;
    const float gapX = 3.0f;
    const float gapY = 4.0f;
    const float availW = (std::max)(120.0f, (gridRect.right - gridRect.left) - pad * 2.0f);
    const float availH = (std::max)(60.0f, (gridRect.bottom - gridRect.top) - pad * 2.0f);
    const float rowH = std::floor((availH - gapY * static_cast<float>(rows.size() - 1u)) /
                                  static_cast<float>(rows.size()));

    for (size_t r = 0; r < rows.size(); ++r) {
        const auto& row = rows[r];
        float totalUnits = 0.0f;
        for (const auto& k : row) {
            totalUnits += k.widthUnits;
        }
        const float rowAvailW = (std::max)(40.0f, availW - gapX * static_cast<float>(row.size() - 1u));
        const float yTop = gridRect.top + pad + static_cast<float>(r) * (rowH + gapY);
        float xCur = gridRect.left + pad;

        for (const auto& k : row) {
            const float kw = (k.widthUnits / totalUnits) * rowAvailW;
            const D2D1_RECT_F kr = D2D1::RectF(xCur, yTop, xCur + kw, yTop + rowH);
            const bool isHeld = (heldVks_.find(k.vk) != heldVks_.end());
            const bool isTested = (testedVks_.find(k.vk) != testedVks_.end());

            D2D1_COLOR_F bg = Theme::HC52_DRAWER_BG;
            D2D1_COLOR_F bd = Theme::HC52_CANVAS_BORDER;
            D2D1_COLOR_F fg = Theme::TEXT_SECONDARY;
            if (isHeld) {
                bg = Theme::ACCENT_PRIMARY;
                bd = Theme::ACCENT_PRIMARY;
                fg = Theme::TEXT_ON_ACCENT;
            } else if (isTested) {
                bg = Theme::W53_NEW_BG;
                bd = Theme::W53_NEW_BORDER;
                fg = Theme::W53_NEW_TEXT;
            }
            draw::FillRoundRect(ui, kr, 5.0f, bg);
            draw::DrawRoundRect(ui, kr, 5.0f, bd, 1.0f);
            DrawTextNoSnap(ui, k.label, fmtKeyCap_, kr, fg, DWRITE_TEXT_ALIGNMENT_CENTER);
            xCur += kw + gapX;
        }
    }
}

void InventorySubView::DrawTextNoSnap(const UiResources& ui,
                                      std::wstring_view text,
                                      IDWriteTextFormat* fmt,
                                      const D2D1_RECT_F& rect,
                                      const D2D1_COLOR_F& color,
                                      DWRITE_TEXT_ALIGNMENT hAlign,
                                      DWRITE_PARAGRAPH_ALIGNMENT vAlign,
                                      bool wordWrap) const noexcept {
    IDWriteTextFormat* useFmt = fmt ? fmt : ui.fontSmall;
    if (!ui.rt || !ui.brush || !useFmt || text.empty() ||
        rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const D2D1_COLOR_F eff = draw::ApplyContentAlpha(ui, color);
    if (eff.a <= 0.001f) {
        return;
    }

    const DWRITE_TEXT_ALIGNMENT prevH = useFmt->GetTextAlignment();
    const DWRITE_PARAGRAPH_ALIGNMENT prevV = useFmt->GetParagraphAlignment();
    const DWRITE_WORD_WRAPPING prevWrap = useFmt->GetWordWrapping();

    useFmt->SetTextAlignment(hAlign);
    useFmt->SetParagraphAlignment(vAlign);
    useFmt->SetWordWrapping(wordWrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);

    ui.brush->SetColor(eff);
    ui.rt->DrawText(
        text.data(),
        static_cast<UINT32>(text.size()),
        useFmt,
        rect,
        ui.brush,
        D2D1_DRAW_TEXT_OPTIONS_NO_SNAP | D2D1_DRAW_TEXT_OPTIONS_CLIP
    );

    useFmt->SetTextAlignment(prevH);
    useFmt->SetParagraphAlignment(prevV);
    useFmt->SetWordWrapping(prevWrap);
}

bool InventorySubView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    if (deadPixelActive_) {
        hover_ = {HitKind::DeadPixelCanvas, 0};
        return false;
    }

    const LayoutMetrics m = ComputeLayout(bounds);
    if (draggingScrollbar_ && m.maxScroll > 0.5f) {
        const float trH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float thH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float travel = (std::max)(1.0f, trH - thH);
        const float topY = (std::clamp)(y - dragGrabOffsetY_, m.scrollTrackRect.top, m.scrollTrackRect.top + travel);
        scroll_.SetMaxScroll(m.maxScroll);
        scroll_.SetDragTarget(((topY - m.scrollTrackRect.top) / travel) * m.maxScroll);
        return true;
    }

    const HitTarget prev = hover_;
    hover_ = draw::PointInRect(x, y, bounds) ? HitTest(x, y, m) : HitTarget{};
    return hover_ != prev;
}

bool InventorySubView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    if (deadPixelActive_) {
        pressed_ = {HitKind::DeadPixelCanvas, 0};
        return true;
    }

    const LayoutMetrics m = ComputeLayout(bounds);
    const HitTarget h = HitTest(x, y, m);
    hover_ = h;
    pressed_ = h;

    if (h.kind == HitKind::ScrollbarThumb && m.maxScroll > 0.5f) {
        draggingScrollbar_ = true;
        dragGrabOffsetY_ = y - m.scrollThumbRect.top;
        return true;
    }
    if (h.kind == HitKind::ScrollbarTrack && m.maxScroll > 0.5f) {
        const float trH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float thH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float travel = (std::max)(1.0f, trH - thH);
        const float topY = (std::clamp)(y - thH * 0.5f, m.scrollTrackRect.top, m.scrollTrackRect.top + travel);
        scroll_.SetMaxScroll(m.maxScroll);
        scroll_.SetDragTarget(((topY - m.scrollTrackRect.top) / travel) * m.maxScroll);
        draggingScrollbar_ = true;
        dragGrabOffsetY_ = thH * 0.5f;
        return true;
    }

    return h.kind != HitKind::None;
}

bool InventorySubView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    if (draggingScrollbar_) {
        draggingScrollbar_ = false;
        pressed_ = {};
        return true;
    }

    if (deadPixelActive_) {
        if (pressed_.kind == HitKind::DeadPixelCanvas) {
            deadPixelStep_ = (deadPixelStep_ + 1) % kDeadPixelColorCount;
        }
        pressed_ = {};
        return true;
    }

    const HitTarget wasPressed = pressed_;
    pressed_ = {};
    if (wasPressed.kind == HitKind::None) {
        return false;
    }

    const LayoutMetrics m = ComputeLayout(bounds);
    const HitTarget nowHit = HitTest(x, y, m);
    hover_ = nowHit;
    if (nowHit != wasPressed) {
        return true;
    }

    switch (wasPressed.kind) {
    case HitKind::BtnRescan:
        if (!scanning_ && callbacks_.onRescanInventory) {
            callbacks_.onRescanInventory();
        }
        break;
    case HitKind::BtnCopySpecs:
        if (report_.valid && !scanning_ && callbacks_.onCopySpecs) {
            callbacks_.onCopySpecs();
        }
        break;
    case HitKind::BtnExportReport:
        if (report_.valid && !scanning_ && callbacks_.onExportReport) {
            callbacks_.onExportReport();
        }
        break;
    case HitKind::BtnOpenReportsFolder:
        if (callbacks_.onOpenReportsFolder) {
            callbacks_.onOpenReportsFolder();
        }
        break;
    case HitKind::BtnTestScreen:
        deadPixelActive_ = true;
        deadPixelStep_ = 0;
        break;
    case HitKind::BtnToggleKeyboardTest:
        keyboardTestOpen_ = !keyboardTestOpen_;
        if (!keyboardTestOpen_) {
            heldVks_.clear();
        }
        break;
    case HitKind::BtnResetKeyboardTest:
        testedVks_.clear();
        heldVks_.clear();
        break;
    case HitKind::BtnSpeakerLeft:
        if (callbacks_.onPlaySpeaker) {
            callbacks_.onPlaySpeaker(true);
        }
        break;
    case HitKind::BtnSpeakerRight:
        if (callbacks_.onPlaySpeaker) {
            callbacks_.onPlaySpeaker(false);
        }
        break;
    case HitKind::BtnSpeakerStop:
        if (callbacks_.onStopSpeaker) {
            callbacks_.onStopSpeaker();
        }
        break;
    case HitKind::BtnDiskSpeedArm:
        if (!diskSpeedRunning_) {
            diskSpeedArmed_ = true;
        }
        break;
    case HitKind::BtnDiskSpeedConfirm:
        diskSpeedArmed_ = false;
        if (!diskSpeedRunning_ && callbacks_.onRunDiskSpeed) {
            callbacks_.onRunDiskSpeed();
        }
        break;
    case HitKind::BtnDiskSpeedCancel:
        if (diskSpeedRunning_) {
            if (callbacks_.onCancelDiskSpeed) {
                callbacks_.onCancelDiskSpeed();
            }
        } else {
            diskSpeedArmed_ = false;
        }
        break;
    case HitKind::BtnThermalRun:
        if (canRunThermal_ && !thermalRunning_ && callbacks_.onRunThermalLoad) {
            callbacks_.onRunThermalLoad();
        }
        break;
    case HitKind::BtnThermalStop:
        if (thermalRunning_ && callbacks_.onStopThermalLoad) {
            callbacks_.onStopThermalLoad();
        }
        break;
    default:
        break;
    }

    return true;
}

bool InventorySubView::OnMouseWheel(float delta, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    if (deadPixelActive_) {
        return true;
    }
    const LayoutMetrics m = ComputeLayout(bounds);
    scroll_.SetMaxScroll(m.maxScroll);
    if (m.maxScroll <= 0.5f) {
        return false;
    }
    const float notches = (std::fabs(delta) > 20.0f) ? (delta / 120.0f) : delta;
    scroll_.OnWheelNotches(notches);
    return true;
}

bool InventorySubView::OnKeyDown(WPARAM vk) {
    if (deadPixelActive_) {
        if (vk == VK_ESCAPE) {
            deadPixelActive_ = false;
            return true;
        }
        if (vk == VK_SPACE || vk == VK_RIGHT || vk == VK_RETURN) {
            deadPixelStep_ = (deadPixelStep_ + 1) % kDeadPixelColorCount;
            return true;
        }
        if (vk == VK_LEFT) {
            deadPixelStep_ = (deadPixelStep_ + kDeadPixelColorCount - 1) % kDeadPixelColorCount;
            return true;
        }
        return true;
    }

    if (keyboardTestOpen_) {
        const uint32_t normVk = NormalizeTestVk(vk);
        testedVks_.insert(normVk);
        heldVks_.insert(normVk);
        if (vk == VK_ESCAPE) {
            keyboardTestOpen_ = false;
            heldVks_.clear();
        }
        return true;
    }

    if (vk == VK_ESCAPE) {
        if (diskSpeedArmed_) {
            diskSpeedArmed_ = false;
            return true;
        }
        if (speakerTesting_ && callbacks_.onStopSpeaker) {
            callbacks_.onStopSpeaker();
            return true;
        }
        if (diskSpeedRunning_ && callbacks_.onCancelDiskSpeed) {
            callbacks_.onCancelDiskSpeed();
            return true;
        }
        if (thermalRunning_ && callbacks_.onStopThermalLoad) {
            callbacks_.onStopThermalLoad();
            return true;
        }
        return false;
    }

    if (vk == VK_DOWN || vk == VK_UP || vk == VK_NEXT || vk == VK_PRIOR) {
        if (hasLastBounds_) {
            const LayoutMetrics m = ComputeLayout(lastBounds_);
            if (m.maxScroll > 0.5f) {
                scroll_.SetMaxScroll(m.maxScroll);
                const float notches = (vk == VK_NEXT) ? -5.0f
                                    : ((vk == VK_PRIOR) ? 5.0f
                                                        : ((vk == VK_DOWN) ? -1.5f : 1.5f));
                scroll_.OnWheelNotches(notches);
                return true;
            }
        }
    }

    return false;
}

bool InventorySubView::OnKeyUp(WPARAM vk) {
    if (keyboardTestOpen_) {
        heldVks_.erase(NormalizeTestVk(vk));
        return true;
    }
    return false;
}

void InventorySubView::OnDeactivate() {
    hover_ = {};
    pressed_ = {};
    draggingScrollbar_ = false;
    deadPixelActive_ = false;
    heldVks_.clear();
    diskSpeedArmed_ = false;
    if (speakerTesting_ && callbacks_.onStopSpeaker) {
        callbacks_.onStopSpeaker();
    }
    if (thermalRunning_ && callbacks_.onStopThermalLoad) {
        callbacks_.onStopThermalLoad();
    }
    scroll_.JumpTo(scroll_.CurrentY());
}

void InventorySubView::OnDiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

bool InventorySubView::WantsHandCursor() const noexcept {
    if (deadPixelActive_) {
        return true;
    }
    switch (hover_.kind) {
    case HitKind::BtnRescan:
    case HitKind::BtnCopySpecs:
    case HitKind::BtnExportReport:
    case HitKind::BtnOpenReportsFolder:
    case HitKind::ScrollbarThumb:
    case HitKind::ScrollbarTrack:
    case HitKind::BtnTestScreen:
    case HitKind::BtnToggleKeyboardTest:
    case HitKind::BtnResetKeyboardTest:
    case HitKind::BtnSpeakerLeft:
    case HitKind::BtnSpeakerRight:
    case HitKind::BtnSpeakerStop:
    case HitKind::BtnDiskSpeedArm:
    case HitKind::BtnDiskSpeedConfirm:
    case HitKind::BtnDiskSpeedCancel:
    case HitKind::BtnThermalRun:
    case HitKind::BtnThermalStop:
        return true;
    default:
        return draggingScrollbar_;
    }
}

UiCursor InventorySubView::GetDesiredCursor() const noexcept {
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

bool InventorySubView::UpdateAnimation(float dtSeconds) {
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    return scroll_.Update(dt);
}

bool InventorySubView::NeedsAnimation() const noexcept {
    return scroll_.IsAnimating();
}

} // namespace volt
