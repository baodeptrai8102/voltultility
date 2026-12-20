#include "views/UpdateModal.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <string_view>
#include <utility>

namespace volt {
namespace {

constexpr float kModalW = 568.0f;
constexpr float kModalRadius = 18.0f;
constexpr float kHeaderH = 84.0f;
constexpr float kBodyPadX = 24.0f;
constexpr float kBodyPadTop = 18.0f;
constexpr float kSectionLabelH = 20.0f;
constexpr float kSectionGap = 8.0f;
constexpr float kChangelogBoxH = 232.0f;
constexpr float kChangelogRadius = 12.0f;
constexpr float kProgressGap = 14.0f;
constexpr float kProgressAreaH = 54.0f;
constexpr float kBodyPadBot = 16.0f;
constexpr float kFooterH = 62.0f;
constexpr float kBtnH = 36.0f;
constexpr float kBtnRadius = 10.0f;
constexpr float kCloseBtnSz = 28.0f;
constexpr float kScrollW = 5.0f;
constexpr float kScrollHoverW = 7.0f;
constexpr float kPi = 3.14159265358979323846f;

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

template <typename T>
struct ComGuard {
    T* ptr = nullptr;
    ~ComGuard() noexcept {
        if (ptr) {
            ptr->Release();
        }
    }
    ComGuard() noexcept = default;
    ComGuard(const ComGuard&) = delete;
    ComGuard& operator=(const ComGuard&) = delete;
};

ID2D1LinearGradientBrush* CreateLinearGradBrush(ID2D1RenderTarget* rt,
                                                const D2D1_COLOR_F& c0,
                                                const D2D1_COLOR_F& c1,
                                                bool horizontal) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {{0.0f, c0}, {1.0f, c1}};
    ComGuard<ID2D1GradientStopCollection> sc;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &sc.ptr)) || !sc.ptr) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const auto props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        horizontal ? D2D1::Point2F(1.0f, 0.0f) : D2D1::Point2F(0.0f, 1.0f));
    if (FAILED(rt->CreateLinearGradientBrush(props, sc.ptr, &br))) {
        return nullptr;
    }
    return br;
}

ID2D1RadialGradientBrush* CreateHeaderGlowBrush(ID2D1RenderTarget* rt) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, Theme::UPD48_HEADER_GLOW},
        {1.0f, Theme::WithAlpha(Theme::UPD48_HEADER_GLOW, 0.0f)}
    };
    ComGuard<ID2D1GradientStopCollection> sc;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &sc.ptr)) || !sc.ptr) {
        return nullptr;
    }
    ID2D1RadialGradientBrush* br = nullptr;
    const auto props = D2D1::RadialGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(0.0f, 0.0f),
        190.0f,
        96.0f);
    if (FAILED(rt->CreateRadialGradientBrush(props, sc.ptr, &br))) {
        return nullptr;
    }
    return br;
}

// Normalized 24x24 (0..24) circular dual-arrow Update vector geometry (ZERO lightning icons!)
ID2D1PathGeometry* BuildUpdateArrowsGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ComGuard<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) {
        geo->Release();
        return nullptr;
    }

    constexpr float cx = 12.0f;
    constexpr float cy = 12.0f;
    constexpr float r = 7.4f;

    auto pt = [&](float deg) -> D2D1_POINT_2F {
        const float rad = deg * (kPi / 180.0f);
        return D2D1::Point2F(cx + r * std::cos(rad), cy + r * std::sin(rad));
    };

    // Upper clockwise arc (205 deg -> 335 deg)
    const D2D1_POINT_2F p1Start = pt(205.0f);
    const D2D1_POINT_2F p1End = pt(335.0f);
    sink.ptr->BeginFigure(p1Start, D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddArc(D2D1::ArcSegment(
        p1End, D2D1::SizeF(r, r), 0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    // Upper-right arrowhead
    sink.ptr->BeginFigure(D2D1::Point2F(p1End.x - 3.3f, p1End.y - 1.2f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(p1End);
    sink.ptr->AddLine(D2D1::Point2F(p1End.x + 0.5f, p1End.y - 3.7f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    // Lower clockwise arc (25 deg -> 155 deg)
    const D2D1_POINT_2F p2Start = pt(25.0f);
    const D2D1_POINT_2F p2End = pt(155.0f);
    sink.ptr->BeginFigure(p2Start, D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddArc(D2D1::ArcSegment(
        p2End, D2D1::SizeF(r, r), 0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    // Lower-left arrowhead
    sink.ptr->BeginFigure(D2D1::Point2F(p2End.x + 3.3f, p2End.y + 1.2f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(p2End);
    sink.ptr->AddLine(D2D1::Point2F(p2End.x - 0.5f, p2End.y + 3.7f));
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
        prevXf);

    ui.brush->SetColor(eff);
    ui.rt->DrawGeometry(geo, ui.brush, strokeWidth / scale, strokeStyle);

    ui.rt->SetTransform(prevXf);
    ui.rt->SetAntialiasMode(prevAa);
}

IDWriteTextFormat* CreateTextFmt(IDWriteFactory* dw,
                                 float fontSize,
                                 DWRITE_FONT_WEIGHT weight,
                                 DWRITE_TEXT_ALIGNMENT hAlign,
                                 DWRITE_PARAGRAPH_ALIGNMENT vAlign,
                                 bool wrap) noexcept {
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
        &fmt);
    if (FAILED(hr) || !fmt) {
        hr = dw->CreateTextFormat(
            Theme::FONT_FAMILY_FALLBACK,
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            fontSize,
            L"vi-VN",
            &fmt);
    }
    if (FAILED(hr) || !fmt) {
        return nullptr;
    }
    fmt->SetTextAlignment(hAlign);
    fmt->SetParagraphAlignment(vAlign);
    fmt->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    return fmt;
}

std::wstring FormatOneDecimalW(double val) {
    if (!std::isfinite(val) || val < 0.0) {
        val = 0.0;
    }
    const long long tenths = std::llround(val * 10.0);
    return std::to_wstring(tenths / 10) + L"." + std::to_wstring(tenths % 10);
}

std::wstring FormatSizeMB(uint64_t bytes) {
    const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    return FormatOneDecimalW(mb) + L" MB";
}

std::wstring AsciiToWide(const std::string& s) {
    std::wstring out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<wchar_t>(c));
    }
    return out;
}

std::wstring FormatNewVersionPill(const UpdateReleaseInfo& info) {
    if (!info.versionDisplay.empty()) {
        return info.versionDisplay;
    }
    if (!info.version.empty()) {
        if (info.version[0] == 'v' || info.version[0] == 'V') {
            return AsciiToWide(info.version);
        }
        return L"v" + AsciiToWide(info.version);
    }
    return L"vMới";
}

std::wstring FormatSpeedW(double speedMBps) {
    if (!std::isfinite(speedMBps) || speedMBps <= 0.0005) {
        return {};
    }
    if (speedMBps < 1.0) {
        const long long kbps = std::llround(speedMBps * 1024.0);
        if (kbps <= 0) {
            return {};
        }
        return std::to_wstring(kbps) + L" KB/s";
    }
    return FormatOneDecimalW(speedMBps) + L" MB/s";
}

std::wstring FormatEtaW(int etaSeconds) {
    if (etaSeconds <= 0) {
        return {};
    }
    if (etaSeconds < 60) {
        return L"còn ~" + std::to_wstring(etaSeconds) + L"s";
    }
    const int mins = etaSeconds / 60;
    const int secs = etaSeconds % 60;
    return L"còn ~" + std::to_wstring(mins) + L"p " + std::to_wstring(secs) + L"s";
}

std::wstring FormatProgressStatusLine(const UpdateDownloadProgress& prog, int clampedPct) {
    switch (prog.phase) {
    case UpdateDownloadPhase::Downloading: {
        const std::wstring speedStr = FormatSpeedW(prog.speedMBps);
        const std::wstring etaStr = FormatEtaW(prog.etaSeconds);
        if (prog.totalBytes > 0u) {
            const double dlMb = static_cast<double>(prog.downloadedBytes) / (1024.0 * 1024.0);
            const double totMb = static_cast<double>(prog.totalBytes) / (1024.0 * 1024.0);
            std::wstring line = L"Đang tải bản cập nhật... " +
                                FormatOneDecimalW(dlMb) + L" / " +
                                FormatOneDecimalW(totMb) + L" MB";
            if (!speedStr.empty()) {
                line += L" • " + speedStr;
            }
            if (!etaStr.empty()) {
                line += L" • " + etaStr;
            }
            line += L" (" + std::to_wstring(clampedPct) + L"%)";
            return line;
        }
        if (prog.downloadedBytes > 0u) {
            const double dlMb = static_cast<double>(prog.downloadedBytes) / (1024.0 * 1024.0);
            std::wstring line = L"Đang tải bản cập nhật... " + FormatOneDecimalW(dlMb) + L" MB";
            if (!speedStr.empty()) {
                line += L" • " + speedStr;
            }
            return line;
        }
        if (!prog.statusText.empty()) {
            return prog.statusText;
        }
        return L"Đang kết nối máy chủ cập nhật...";
    }
    case UpdateDownloadPhase::Verifying:
        return prog.statusText.empty()
            ? std::wstring(L"Đang xác minh toàn vẹn SHA-256...")
            : prog.statusText;
    case UpdateDownloadPhase::Applying:
    case UpdateDownloadPhase::ReadyToRestart:
        return prog.statusText.empty()
            ? std::wstring(L"Đang cài đặt & khởi động lại...")
            : prog.statusText;
    case UpdateDownloadPhase::Failed:
        if (!prog.errorDetail.empty()) {
            return prog.errorDetail;
        }
        if (!prog.statusText.empty()) {
            return prog.statusText;
        }
        return L"Tải hoặc xác minh bản cập nhật thất bại. Vui lòng thử lại.";
    case UpdateDownloadPhase::Cancelled:
        return L"Đã hủy tải bản cập nhật. Nhấn \"Cập nhật ngay\" để thử lại.";
    case UpdateDownloadPhase::Idle:
    default:
        return {};
    }
}

void DrawVerticalGradRoundRect(const UiResources& ui,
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

std::wstring TrimWide(std::wstring_view sv) {
    size_t b = 0;
    while (b < sv.size() && std::iswspace(static_cast<wint_t>(sv[b]))) {
        ++b;
    }
    size_t e = sv.size();
    while (e > b && std::iswspace(static_cast<wint_t>(sv[e - 1]))) {
        --e;
    }
    return std::wstring(sv.substr(b, e - b));
}

std::wstring ToLowerLocaleWide(std::wstring s) {
    if (!s.empty()) {
        ::CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
    }
    return s;
}

bool IsDroppedHeadingOrMetaLine(const std::wstring& trimmed) {
    if (trimmed.empty()) {
        return true;
    }
    if (trimmed[0] == L'#' || trimmed[0] == L'|') {
        return true;
    }
    const std::wstring lower = ToLowerLocaleWide(trimmed);
    if (lower.find(L"sha256") != std::wstring::npos ||
        lower.find(L"sha-256") != std::wstring::npos ||
        lower.find(L"xác minh toàn vẹn") != std::wstring::npos ||
        lower.find(L"xac minh toan ven") != std::wstring::npos) {
        return true;
    }
    std::wstring bare = lower;
    while (!bare.empty() && (bare.back() == L':' || std::iswspace(static_cast<wint_t>(bare.back())))) {
        bare.pop_back();
    }
    if (bare == L"có gì mới" || bare == L"co gi moi" ||
        bare == L"xác minh toàn vẹn" || bare == L"xac minh toan ven") {
        return true;
    }
    return false;
}

std::wstring SanitizeModalChangelogLine(const std::wstring& raw) {
    std::wstring s = TrimWide(raw);
    if (IsDroppedHeadingOrMetaLine(s)) {
        return {};
    }

    // Strip leading markdown bullet "- " / "* " / "-\t" / "*\t"
    if (s.size() >= 2u && (s[0] == L'-' || s[0] == L'*') && (s[1] == L' ' || s[1] == L'\t')) {
        s = TrimWide(std::wstring_view(s).substr(2u));
        if (IsDroppedHeadingOrMetaLine(s)) {
            return {};
        }
    }

    // Convert markdown links [text](url) -> text (safe against unclosed brackets)
    std::wstring noLinks;
    noLinks.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s[i] == L'[') {
            const size_t closeBr = s.find(L']', i + 1u);
            if (closeBr != std::wstring::npos && closeBr + 1u < s.size() && s[closeBr + 1u] == L'(') {
                const size_t closePar = s.find(L')', closeBr + 2u);
                if (closePar != std::wstring::npos) {
                    noLinks.append(s, i + 1u, closeBr - (i + 1u));
                    i = closePar + 1u;
                    continue;
                }
            }
        }
        noLinks.push_back(s[i]);
        ++i;
    }

    // Strip inline **, __, and backticks `
    std::wstring stripped;
    stripped.reserve(noLinks.size());
    for (size_t i = 0; i < noLinks.size();) {
        if (noLinks[i] == L'`') {
            ++i;
            continue;
        }
        if (i + 1u < noLinks.size() &&
            ((noLinks[i] == L'*' && noLinks[i + 1u] == L'*') ||
             (noLinks[i] == L'_' && noLinks[i + 1u] == L'_'))) {
            i += 2u;
            continue;
        }
        stripped.push_back(noLinks[i]);
        ++i;
    }

    // Collapse repeated whitespace to single space and trim
    std::wstring collapsed;
    collapsed.reserve(stripped.size());
    bool prevSpace = false;
    for (wchar_t ch : stripped) {
        if (std::iswspace(static_cast<wint_t>(ch))) {
            if (!collapsed.empty() && !prevSpace) {
                collapsed.push_back(L' ');
                prevSpace = true;
            }
        } else {
            collapsed.push_back(ch);
            prevSpace = false;
        }
    }
    while (!collapsed.empty() && collapsed.back() == L' ') {
        collapsed.pop_back();
    }

    if (IsDroppedHeadingOrMetaLine(collapsed)) {
        return {};
    }
    return collapsed;
}

} // namespace

UpdateModal::~UpdateModal() noexcept {
    ReleaseChangelogLayouts();
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

void UpdateModal::SetCallbacks(UpdateModalCallbacks cb) {
    cb_ = std::move(cb);
}

void UpdateModal::Open(const UpdateReleaseInfo& info) noexcept {
    try {
        info_ = info;
        progress_ = UpdateDownloadProgress{};
        open_ = true;
        scroll_.ResetToTop();
        draggingScrollbar_ = false;
        hover_ = HitKind::None;
        pressed_ = HitKind::None;
        layoutDirty_ = true;
    } catch (...) {
        open_ = false;
    }
}

void UpdateModal::Close() noexcept {
    open_ = false;
    draggingScrollbar_ = false;
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
    scroll_.ResetToTop();
}

bool UpdateModal::IsOpen() const noexcept {
    return open_;
}

bool UpdateModal::IsDownloading() const noexcept {
    if (!open_) {
        return false;
    }
    return progress_.phase == UpdateDownloadPhase::Downloading ||
           progress_.phase == UpdateDownloadPhase::Verifying ||
           progress_.phase == UpdateDownloadPhase::Applying ||
           progress_.phase == UpdateDownloadPhase::ReadyToRestart;
}

void UpdateModal::SetProgress(const UpdateDownloadProgress& progress) noexcept {
    try {
        progress_ = progress;
        progress_.percent = (std::clamp)(progress_.percent, 0, 100);
        if (IsDownloading() &&
            (pressed_ == HitKind::BtnUpdateNow ||
             pressed_ == HitKind::BtnRemindLater ||
             pressed_ == HitKind::BtnCloseX)) {
            pressed_ = HitKind::None;
        }
    } catch (...) {
        // Preserve noexcept contract
    }
}

bool UpdateModal::CanDismiss() const noexcept {
    return !info_.mandatory && !IsDownloading();
}

bool UpdateModal::CanCancelDownload() const noexcept {
    return open_ &&
           (progress_.phase == UpdateDownloadPhase::Downloading ||
            progress_.phase == UpdateDownloadPhase::Verifying);
}

void UpdateModal::EnsureDeviceResources(const UiResources& ui) noexcept {
    if (!ui.rt) {
        return;
    }
    if (cachedRt_ != ui.rt) {
        ReleaseDeviceResources();
        cachedRt_ = ui.rt;
        brHeaderBg_ = CreateLinearGradBrush(
            ui.rt, Theme::UPD48_HEADER_TOP, Theme::UPD48_HEADER_BOT, false);
        brHeaderGlow_ = CreateHeaderGlowBrush(ui.rt);
        brProgressFill_ = CreateLinearGradBrush(
            ui.rt, Theme::UPD48_PROG_START, Theme::UPD48_PROG_END, true);
        brPrimaryBtn_ = CreateLinearGradBrush(
            ui.rt, Theme::VSS45_BTN_PRIMARY_TOP, Theme::VSS45_BTN_PRIMARY_BOT, false);
        brPrimaryBtnHover_ = CreateLinearGradBrush(
            ui.rt, Theme::VSS45_BTN_PRIMARY_HOV_TOP, Theme::VSS45_BTN_PRIMARY_HOV_BOT, false);
    }
}

void UpdateModal::EnsureIndependentResources(const UiResources& ui) noexcept {
    if (ui.factory && cachedFactory_ != ui.factory) {
        SafeRelease(strokeRound_);
        SafeRelease(geoUpdateArrows_);
        cachedFactory_ = ui.factory;

        const D2D1_STROKE_STYLE_PROPERTIES strokeProps = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND,
            4.0f,
            D2D1_DASH_STYLE_SOLID,
            0.0f);
        ui.factory->CreateStrokeStyle(strokeProps, nullptr, 0, &strokeRound_);
        geoUpdateArrows_ = BuildUpdateArrowsGeometry(ui.factory);
    }

    if (ui.dw && cachedDw_ != ui.dw) {
        ReleaseChangelogLayouts();
        SafeRelease(fmtTitle18_);
        SafeRelease(fmtSecLabel13_);
        SafeRelease(fmtPill11Bold_);
        SafeRelease(fmtMeta115_);
        SafeRelease(fmtBullet125_);
        SafeRelease(fmtBtn125_);
        SafeRelease(fmtStatus12_);
        SafeRelease(fmtErrorWrap12_);
        cachedDw_ = ui.dw;
        layoutDirty_ = true;

        fmtTitle18_ = CreateTextFmt(
            ui.dw, 18.0f, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtSecLabel13_ = CreateTextFmt(
            ui.dw, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtPill11Bold_ = CreateTextFmt(
            ui.dw, 11.0f, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtMeta115_ = CreateTextFmt(
            ui.dw, 11.5f, DWRITE_FONT_WEIGHT_REGULAR,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtBullet125_ = CreateTextFmt(
            ui.dw, 12.5f, DWRITE_FONT_WEIGHT_REGULAR,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
        if (fmtBullet125_) {
            fmtBullet125_->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, 18.5f, 14.5f);
        }
        fmtBtn125_ = CreateTextFmt(
            ui.dw, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtStatus12_ = CreateTextFmt(
            ui.dw, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        fmtErrorWrap12_ = CreateTextFmt(
            ui.dw, 12.0f, DWRITE_FONT_WEIGHT_MEDIUM,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);
    }
}

void UpdateModal::ReleaseChangelogLayouts() const noexcept {
    for (auto& item : changelogLayouts_) {
        SafeRelease(item.layout);
    }
    changelogLayouts_.clear();
    cachedLayoutWidth_ = 0.0f;
    cachedContentHeight_ = 0.0f;
    layoutDirty_ = true;
}

void UpdateModal::ReleaseDeviceResources() noexcept {
    SafeRelease(brHeaderBg_);
    SafeRelease(brHeaderGlow_);
    SafeRelease(brProgressFill_);
    SafeRelease(brPrimaryBtn_);
    SafeRelease(brPrimaryBtnHover_);
    cachedRt_ = nullptr;
}

void UpdateModal::ReleaseIndependentResources() noexcept {
    SafeRelease(strokeRound_);
    SafeRelease(geoUpdateArrows_);
    cachedFactory_ = nullptr;

    SafeRelease(fmtTitle18_);
    SafeRelease(fmtSecLabel13_);
    SafeRelease(fmtPill11Bold_);
    SafeRelease(fmtMeta115_);
    SafeRelease(fmtBullet125_);
    SafeRelease(fmtBtn125_);
    SafeRelease(fmtStatus12_);
    SafeRelease(fmtErrorWrap12_);
    cachedDw_ = nullptr;
}

void UpdateModal::OnDiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
}

void UpdateModal::RebuildChangelogLayoutsIfNeeded(IDWriteFactory* dw, float innerWidth) const noexcept {
    if (!dw || !fmtBullet125_) {
        return;
    }
    const float textW = (std::max)(180.0f, innerWidth - 24.0f);
    if (!layoutDirty_ &&
        std::fabs(cachedLayoutWidth_ - textW) < 0.5f &&
        !changelogLayouts_.empty()) {
        return;
    }

    ReleaseChangelogLayouts();
    cachedLayoutWidth_ = textW;
    layoutDirty_ = false;

    static const std::wstring kFallbackLine =
        L"Cải thiện hiệu năng, độ ổn định và bảo mật cho Sora Utility.";

    try {
        std::vector<std::wstring> cleanLines;
        cleanLines.reserve((std::max)(static_cast<size_t>(1u), info_.changelog.size()));
        for (const auto& rawLine : info_.changelog) {
            std::wstring cleaned = SanitizeModalChangelogLine(rawLine);
            if (!cleaned.empty()) {
                cleanLines.push_back(std::move(cleaned));
            }
        }
        if (cleanLines.empty()) {
            cleanLines.push_back(kFallbackLine);
        }

        changelogLayouts_.reserve(cleanLines.size());
        float curY = 12.0f;
        constexpr float kItemGap = 8.0f;

        for (size_t i = 0; i < cleanLines.size(); ++i) {
            const std::wstring& line = cleanLines[i];
            CachedBulletLayout entry{};
            IDWriteTextLayout* layout = nullptr;
            const HRESULT hr = dw->CreateTextLayout(
                line.data(),
                static_cast<UINT32>(line.size()),
                fmtBullet125_,
                textW,
                1200.0f,
                &layout);
            if (SUCCEEDED(hr) && layout) {
                layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                DWRITE_TEXT_METRICS metrics{};
                if (SUCCEEDED(layout->GetMetrics(&metrics))) {
                    entry.height = std::ceil((std::max)(18.5f, metrics.height));
                } else {
                    entry.height = 20.0f;
                }
                entry.layout = layout;
            } else {
                entry.height = 20.0f;
            }
            entry.topY = curY;
            curY += entry.height + kItemGap;
            changelogLayouts_.push_back(entry);
        }
        cachedContentHeight_ = curY + 6.0f;
    } catch (...) {
        cachedContentHeight_ = 40.0f;
    }
}

UpdateModal::LayoutMetrics UpdateModal::ComputeLayout(float clientW, float clientH) const noexcept {
    LayoutMetrics m{};
    const float w = (std::max)(320.0f, clientW);
    const float h = (std::max)(320.0f, clientH);
    m.fullRect = D2D1::RectF(0.0f, 0.0f, w, h);

    const bool showProgress = (progress_.phase != UpdateDownloadPhase::Idle);
    const float modalW = (std::min)(kModalW, (std::max)(340.0f, w - 40.0f));
    const float bodyH = kBodyPadTop + kSectionLabelH + kSectionGap + kChangelogBoxH +
                        (showProgress ? (kProgressGap + kProgressAreaH) : 0.0f) + kBodyPadBot;
    const float modalH = kHeaderH + bodyH + kFooterH;

    const float ml = std::floor((w - modalW) * 0.5f);
    const float mt = std::floor((h - modalH) * 0.5f);
    m.modalRect = D2D1::RectF(ml, mt, ml + modalW, mt + modalH);

    // 1. Obsidian-Steel Header (84px)
    m.headerRect = D2D1::RectF(ml, mt, ml + modalW, mt + kHeaderH);
    const float hdrCy = mt + kHeaderH * 0.5f;
    m.iconBoxRect = D2D1::RectF(
        ml + 22.0f,
        std::floor(hdrCy - 20.0f),
        ml + 62.0f,
        std::floor(hdrCy + 20.0f));
    m.btnCloseXRect = D2D1::RectF(
        m.modalRect.right - 16.0f - kCloseBtnSz,
        mt + 14.0f,
        m.modalRect.right - 16.0f,
        mt + 14.0f + kCloseBtnSz);

    // 2. Body: Section Label + Scrollable Changelog Box (150px) + Optional Progress Strip
    const float contentL = ml + kBodyPadX;
    const float contentR = m.modalRect.right - kBodyPadX;
    const float lblTop = m.headerRect.bottom + kBodyPadTop;
    m.sectionLabelRect = D2D1::RectF(contentL, lblTop, contentR, lblTop + kSectionLabelH);

    const float boxTop = m.sectionLabelRect.bottom + kSectionGap;
    m.changelogBoxRect = D2D1::RectF(contentL, boxTop, contentR, boxTop + kChangelogBoxH);
    m.changelogViewport = D2D1::RectF(
        m.changelogBoxRect.left + 12.0f,
        m.changelogBoxRect.top + 4.0f,
        m.changelogBoxRect.right - 16.0f,
        m.changelogBoxRect.bottom - 4.0f);

    const float trackRight = m.changelogBoxRect.right - 5.0f;
    m.scrollTrackRect = D2D1::RectF(
        trackRight - kScrollW,
        m.changelogBoxRect.top + 8.0f,
        trackRight,
        m.changelogBoxRect.bottom - 8.0f);

    const float viewH = (std::max)(1.0f, m.changelogViewport.bottom - m.changelogViewport.top);
    m.contentHeight = (cachedContentHeight_ > 0.0f) ? cachedContentHeight_ : viewH;
    m.maxScroll = (std::max)(0.0f, m.contentHeight - viewH);

    if (m.maxScroll > 0.5f) {
        const float trackH = (std::max)(20.0f, m.scrollTrackRect.bottom - m.scrollTrackRect.top);
        const float ratio = (std::clamp)(viewH / (std::max)(viewH, m.contentHeight), 0.18f, 1.0f);
        const float thumbH = (std::max)(26.0f, trackH * ratio);
        const float frac = (std::clamp)(scroll_.CurrentY() / m.maxScroll, 0.0f, 1.0f);
        const float thumbTop = m.scrollTrackRect.top + (trackH - thumbH) * frac;
        m.scrollThumbRect = D2D1::RectF(
            m.scrollTrackRect.left, thumbTop, m.scrollTrackRect.right, thumbTop + thumbH);
    }

    if (showProgress) {
        const float progTop = m.changelogBoxRect.bottom + kProgressGap;
        m.progressAreaRect = D2D1::RectF(contentL, progTop, contentR, progTop + kProgressAreaH);
    }

    // 3. Footer (62px)
    m.footerRect = D2D1::RectF(ml, m.modalRect.bottom - kFooterH, ml + modalW, m.modalRect.bottom);
    const float ftCy = (m.footerRect.top + m.footerRect.bottom) * 0.5f;
    const float btnT = std::floor(ftCy - kBtnH * 0.5f);

    if (IsDownloading()) {
        constexpr float kCancelW = 104.0f;
        m.btnCancelDlRect = D2D1::RectF(contentR - kCancelW, btnT, contentR, btnT + kBtnH);
    } else {
        constexpr float kUpdateW = 148.0f;
        constexpr float kRemindW = 92.0f;
        m.btnUpdateRect = D2D1::RectF(contentR - kUpdateW, btnT, contentR, btnT + kBtnH);
        if (!info_.mandatory) {
            m.btnRemindRect = D2D1::RectF(
                m.btnUpdateRect.left - 10.0f - kRemindW, btnT,
                m.btnUpdateRect.left - 10.0f, btnT + kBtnH);
        }
    }

    return m;
}

UpdateModal::HitKind UpdateModal::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (!open_) {
        return HitKind::None;
    }
    if (!draw::PointInRect(x, y, m.modalRect)) {
        return HitKind::Backdrop;
    }
    if (CanDismiss() && draw::PointInRect(x, y, m.btnCloseXRect)) {
        return HitKind::BtnCloseX;
    }
    if (IsDownloading()) {
        if (CanCancelDownload() && draw::PointInRect(x, y, m.btnCancelDlRect)) {
            return HitKind::BtnCancelDownload;
        }
    } else {
        if (draw::PointInRect(x, y, m.btnUpdateRect)) {
            return HitKind::BtnUpdateNow;
        }
        if (!info_.mandatory && draw::PointInRect(x, y, m.btnRemindRect)) {
            return HitKind::BtnRemindLater;
        }
    }

    if (m.maxScroll > 0.5f) {
        D2D1_RECT_F hitThumb = m.scrollThumbRect;
        hitThumb.left -= 6.0f;
        hitThumb.right += 4.0f;
        if (draw::PointInRect(x, y, hitThumb)) {
            return HitKind::ScrollbarThumb;
        }
        D2D1_RECT_F hitTrack = m.scrollTrackRect;
        hitTrack.left -= 6.0f;
        hitTrack.right += 4.0f;
        if (draw::PointInRect(x, y, hitTrack)) {
            return HitKind::ScrollbarTrack;
        }
    }

    return HitKind::None;
}

void UpdateModal::Render(const UiResources& ui, float clientW, float clientH) {
    if (!open_ || !ui.rt || !ui.brush) {
        return;
    }

    EnsureDeviceResources(ui);
    EnsureIndependentResources(ui);

    LayoutMetrics m = ComputeLayout(clientW, clientH);
    RebuildChangelogLayoutsIfNeeded(ui.dw, m.changelogViewport.right - m.changelogViewport.left);
    m = ComputeLayout(clientW, clientH);
    scroll_.SetMaxScroll(m.maxScroll);

    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }

    // 1. Scrim Backdrop (ZERO PushLayer)
    const D2D1_COLOR_F scrimCol = draw::ApplyContentAlpha(ui, Theme::VSS45_MODAL_SCRIM);
    if (scrimCol.a > 0.001f) {
        ui.brush->SetColor(scrimCol);
        ui.rt->FillRectangle(m.fullRect, ui.brush);
    }

    // 2. Centered Modal Card Surface + Subtle Elevation
    {
        const D2D1_COLOR_F s2 = draw::ApplyContentAlpha(ui, Theme::TURBO_ELEV_SHADOW_2);
        if (s2.a > 0.0005f) {
            ui.brush->SetColor(s2);
            const D2D1_RECT_F r2 = D2D1::RectF(
                m.modalRect.left, m.modalRect.top + 4.0f, m.modalRect.right, m.modalRect.bottom + 4.0f);
            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(r2, kModalRadius, kModalRadius), ui.brush, 4.0f);
        }
        const D2D1_COLOR_F s1 = draw::ApplyContentAlpha(ui, Theme::TURBO_ELEV_SHADOW_1);
        if (s1.a > 0.0005f) {
            ui.brush->SetColor(s1);
            const D2D1_RECT_F r1 = D2D1::RectF(
                m.modalRect.left, m.modalRect.top + 2.0f, m.modalRect.right, m.modalRect.bottom + 2.0f);
            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(r1, kModalRadius, kModalRadius), ui.brush, 2.0f);
        }
    }
    draw::FillRoundRect(ui, m.modalRect, kModalRadius, Theme::BG_CARD_TOP);

    // 3. Obsidian-Steel Header (h=84, top corners r=18 clipped via PushAxisAlignedClip — ZERO PushLayer)
    ui.rt->PushAxisAlignedClip(m.headerRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    {
        const D2D1_RECT_F hdrExt = D2D1::RectF(
            m.headerRect.left, m.headerRect.top, m.headerRect.right, m.headerRect.bottom + kModalRadius);
        DrawVerticalGradRoundRect(ui, brHeaderBg_, hdrExt, kModalRadius, Theme::UPD48_HEADER_TOP);

        if (brHeaderGlow_) {
            brHeaderGlow_->SetCenter(D2D1::Point2F(m.headerRect.left + 84.0f, m.headerRect.top + 14.0f));
            brHeaderGlow_->SetOpacity(op);
            ui.rt->FillRectangle(m.headerRect, brHeaderGlow_);
        }
    }
    ui.rt->PopAxisAlignedClip();

    // Header Icon Box + Circular Update Arrows Vector Icon (ZERO lightning!)
    draw::FillRoundRect(ui, m.iconBoxRect, 11.0f, Theme::UPD48_VER_OLD_BG);
    draw::DrawRoundRect(
        ui, m.iconBoxRect, 11.0f, Theme::WithAlpha(Theme::UPD48_VER_NEW_TXT, 0.14f), 1.0f);
    if (geoUpdateArrows_) {
        const D2D1_RECT_F innerIconR = D2D1::RectF(
            m.iconBoxRect.left + 8.0f,
            m.iconBoxRect.top + 8.0f,
            m.iconBoxRect.right - 8.0f,
            m.iconBoxRect.bottom - 8.0f);
        DrawNormalizedGeo(ui, geoUpdateArrows_, strokeRound_, innerIconR, Theme::UPD48_PROG_END, 1.9f);
    }

    // Header Title + Optional Mandatory Badge
    const float textL = m.iconBoxRect.right + 14.0f;
    float titleRight = CanDismiss() ? (m.btnCloseXRect.left - 8.0f) : (m.headerRect.right - 20.0f);
    if (info_.mandatory) {
        constexpr float kMandW = 64.0f;
        const D2D1_RECT_F mandR = D2D1::RectF(
            titleRight - kMandW, m.headerRect.top + 17.0f, titleRight, m.headerRect.top + 37.0f);
        draw::FillRoundRect(ui, mandR, 6.0f, Theme::VSS45_BADGE_FULL_BG);
        draw::DrawTextClipped(
            ui, L"Bắt buộc", fmtPill11Bold_ ? fmtPill11Bold_ : ui.fontBadge, mandR,
            Theme::UPD48_VER_NEW_TXT,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        titleRight = mandR.left - 8.0f;
    }

    const D2D1_RECT_F titleR = D2D1::RectF(
        textL, m.headerRect.top + 14.0f, titleRight, m.headerRect.top + 40.0f);
    draw::DrawTextClipped(
        ui,
        L"Có bản cập nhật mới!",
        fmtTitle18_ ? fmtTitle18_ : ui.fontTitle,
        titleR,
        Theme::UPD48_VER_NEW_TXT,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Header Version Comparison Row: v3.0.0 -> vX.Y.Z + Release Date & Size (MB)
    const float verTop = m.headerRect.top + 46.0f;
    const float verBot = verTop + 22.0f;
    constexpr float kOldVerW = 58.0f;
    const D2D1_RECT_F oldPillR = D2D1::RectF(textL, verTop, textL + kOldVerW, verBot);
    draw::FillRoundRect(ui, oldPillR, 6.0f, Theme::UPD48_VER_OLD_BG);
    draw::DrawTextClipped(
        ui,
        kVoltVersionDisplay,
        fmtPill11Bold_ ? fmtPill11Bold_ : ui.fontBadge,
        oldPillR,
        Theme::UPD48_VER_OLD_TXT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    const D2D1_RECT_F arrowR = D2D1::RectF(oldPillR.right + 2.0f, verTop, oldPillR.right + 22.0f, verBot);
    draw::DrawTextClipped(
        ui,
        L"→",
        fmtStatus12_ ? fmtStatus12_ : ui.fontSmall,
        arrowR,
        Theme::UPD48_HEADER_SUB,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    const std::wstring newVerText = FormatNewVersionPill(info_);
    const float newPillW = (std::clamp)(
        static_cast<float>(newVerText.size()) * 7.8f + 16.0f, 58.0f, 98.0f);
    const D2D1_RECT_F newPillR = D2D1::RectF(arrowR.right + 2.0f, verTop, arrowR.right + 2.0f + newPillW, verBot);
    draw::FillRoundRect(ui, newPillR, 6.0f, Theme::UPD48_VER_NEW_BG);
    draw::DrawTextClipped(
        ui,
        newVerText,
        fmtPill11Bold_ ? fmtPill11Bold_ : ui.fontBadge,
        newPillR,
        Theme::UPD48_VER_NEW_TXT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    std::wstring metaLine;
    if (!info_.releaseDate.empty()) {
        metaLine = info_.releaseDate;
    }
    if (info_.sizeBytes > 0u) {
        if (!metaLine.empty()) {
            metaLine += L" • ";
        }
        metaLine += FormatSizeMB(info_.sizeBytes);
    }
    if (!metaLine.empty() && newPillR.right + 12.0f < m.headerRect.right - 16.0f) {
        const D2D1_RECT_F metaR = D2D1::RectF(
            newPillR.right + 10.0f, verTop, m.headerRect.right - 18.0f, verBot);
        draw::DrawTextEllipsis(
            ui,
            metaLine,
            fmtMeta115_ ? fmtMeta115_ : ui.fontSmall,
            metaR,
            Theme::UPD48_HEADER_SUB,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Header Close X button (only when dismissible)
    if (CanDismiss()) {
        const bool xHov = (hover_ == HitKind::BtnCloseX);
        const bool xPrs = (pressed_ == HitKind::BtnCloseX);
        if (xHov || xPrs) {
            draw::FillRoundRect(
                ui, m.btnCloseXRect, 8.0f, Theme::WithAlpha(Theme::UPD48_VER_NEW_TXT, 0.14f));
        }
        const float cx = (m.btnCloseXRect.left + m.btnCloseXRect.right) * 0.5f;
        const float cy = (m.btnCloseXRect.top + m.btnCloseXRect.bottom) * 0.5f;
        const D2D1_COLOR_F xCol = draw::ApplyContentAlpha(
            ui, (xHov || xPrs) ? Theme::UPD48_VER_NEW_TXT : Theme::UPD48_HEADER_SUB);
        if (xCol.a > 0.001f) {
            ui.brush->SetColor(xCol);
            ui.rt->DrawLine(D2D1::Point2F(cx - 4.4f, cy - 4.4f), D2D1::Point2F(cx + 4.4f, cy + 4.4f),
                            ui.brush, 1.6f, strokeRound_);
            ui.rt->DrawLine(D2D1::Point2F(cx + 4.4f, cy - 4.4f), D2D1::Point2F(cx - 4.4f, cy + 4.4f),
                            ui.brush, 1.6f, strokeRound_);
        }
    }

    // 4. Body: Section Label + Changelog Rounded Box (h=150, r=12)
    draw::DrawTextClipped(
        ui,
        L"Có gì mới trong phiên bản này",
        fmtSecLabel13_ ? fmtSecLabel13_ : ui.fontCardTitle,
        m.sectionLabelRect,
        Theme::TEXT_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    draw::FillRoundRect(ui, m.changelogBoxRect, kChangelogRadius, Theme::UPD48_CHANGELOG_BG);
    draw::DrawRoundRect(ui, m.changelogBoxRect, kChangelogRadius, Theme::UPD48_CHANGELOG_BORDER, 1.0f);

    ui.rt->PushAxisAlignedClip(m.changelogViewport, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    {
        const float scrollY = scroll_.CurrentY();
        const float dotX = m.changelogViewport.left + 6.0f;
        const float textX = m.changelogViewport.left + 18.0f;
        const D2D1_COLOR_F textCol = draw::ApplyContentAlpha(ui, Theme::TEXT_PRIMARY);

        for (const auto& item : changelogLayouts_) {
            const float top = m.changelogViewport.top + item.topY - scrollY;
            const float bot = top + item.height;
            if (bot < m.changelogViewport.top - 4.0f || top > m.changelogViewport.bottom + 4.0f) {
                continue;
            }
            draw::FillCircle(ui, dotX, top + 9.0f, 2.5f, Theme::UPD48_PROG_START);
            if (item.layout && textCol.a > 0.001f) {
                ui.brush->SetColor(textCol);
                ui.rt->DrawTextLayout(
                    D2D1::Point2F(textX, top),
                    item.layout,
                    ui.brush,
                    D2D1_DRAW_TEXT_OPTIONS_NO_SNAP | D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }
    }
    ui.rt->PopAxisAlignedClip();

    // Changelog Scrollbar (only when scrollable)
    if (m.maxScroll > 0.5f) {
        const bool expanded = draggingScrollbar_ || (hover_ == HitKind::ScrollbarThumb);
        const float barW = expanded ? kScrollHoverW : kScrollW;
        const D2D1_RECT_F thumbR = D2D1::RectF(
            m.scrollThumbRect.right - barW,
            m.scrollThumbRect.top,
            m.scrollThumbRect.right,
            m.scrollThumbRect.bottom);
        const D2D1_COLOR_F thumbCol = draggingScrollbar_
            ? Theme::SCROLL_THUMB_DRAG
            : (expanded ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
        draw::FillRoundRect(ui, thumbR, barW * 0.5f, thumbCol);
    }

    // 5. Live Download / Verify / Apply / Error Progress Strip
    if (progress_.phase != UpdateDownloadPhase::Idle) {
        const int clampedPct =
            (progress_.phase == UpdateDownloadPhase::Verifying ||
             progress_.phase == UpdateDownloadPhase::Applying ||
             progress_.phase == UpdateDownloadPhase::ReadyToRestart)
                ? 100
                : (std::clamp)(progress_.percent, 0, 100);
        const std::wstring statusLine = FormatProgressStatusLine(progress_, clampedPct);

        if (progress_.phase == UpdateDownloadPhase::Failed) {
            draw::FillRoundRect(ui, m.progressAreaRect, 10.0f, Theme::STATUS_ERROR_BG);
            draw::DrawRoundRect(ui, m.progressAreaRect, 10.0f, Theme::DANGER_SOFT_BORDER, 1.0f);
            const D2D1_RECT_F errTextR = D2D1::RectF(
                m.progressAreaRect.left + 12.0f,
                m.progressAreaRect.top + 6.0f,
                m.progressAreaRect.right - 12.0f,
                m.progressAreaRect.bottom - 6.0f);
            draw::DrawTextClipped(
                ui,
                statusLine,
                fmtErrorWrap12_ ? fmtErrorWrap12_ : ui.fontSmall,
                errTextR,
                Theme::STATUS_ERROR,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                true);
        } else if (progress_.phase == UpdateDownloadPhase::Cancelled) {
            draw::FillRoundRect(ui, m.progressAreaRect, 10.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, m.progressAreaRect, 10.0f, Theme::BORDER_DEFAULT, 1.0f);
            const D2D1_RECT_F infoTextR = D2D1::RectF(
                m.progressAreaRect.left + 12.0f,
                m.progressAreaRect.top + 6.0f,
                m.progressAreaRect.right - 12.0f,
                m.progressAreaRect.bottom - 6.0f);
            draw::DrawTextClipped(
                ui,
                statusLine,
                fmtStatus12_ ? fmtStatus12_ : ui.fontSmall,
                infoTextR,
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            const D2D1_RECT_F lblR = D2D1::RectF(
                m.progressAreaRect.left,
                m.progressAreaRect.top + 4.0f,
                m.progressAreaRect.right,
                m.progressAreaRect.top + 24.0f);
            draw::DrawTextEllipsis(
                ui,
                statusLine,
                fmtStatus12_ ? fmtStatus12_ : ui.fontSmall,
                lblR,
                Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            const D2D1_RECT_F barTrack = D2D1::RectF(
                m.progressAreaRect.left,
                m.progressAreaRect.top + 32.0f,
                m.progressAreaRect.right,
                m.progressAreaRect.top + 41.0f);
            draw::FillRoundRect(ui, barTrack, 4.5f, Theme::UPD48_PROG_TRACK);

            const float fillW = (barTrack.right - barTrack.left) * (static_cast<float>(clampedPct) / 100.0f);
            if (fillW > 2.0f) {
                const D2D1_RECT_F barFill = D2D1::RectF(
                    barTrack.left,
                    barTrack.top,
                    (std::min)(barTrack.right, barTrack.left + fillW),
                    barTrack.bottom);
                if (brProgressFill_) {
                    brProgressFill_->SetStartPoint(D2D1::Point2F(barTrack.left, barTrack.top));
                    brProgressFill_->SetEndPoint(D2D1::Point2F(barTrack.right, barTrack.top));
                    brProgressFill_->SetOpacity(op);
                    ui.rt->FillRoundedRectangle(D2D1::RoundedRect(barFill, 4.5f, 4.5f), brProgressFill_);
                } else {
                    draw::FillRoundRect(ui, barFill, 4.5f, Theme::UPD48_PROG_START);
                }
            }
        }
    }

    // 6. Footer Divider & Action Buttons
    draw::DrawLine(
        ui,
        m.modalRect.left + 1.0f,
        m.footerRect.top,
        m.modalRect.right - 1.0f,
        m.footerRect.top,
        Theme::DIVIDER_SOFT,
        1.0f);

    IDWriteTextFormat* btnFmt = fmtBtn125_ ? fmtBtn125_ : ui.fontSmall;

    if (IsDownloading()) {
        const D2D1_RECT_F noteR = D2D1::RectF(
            m.modalRect.left + kBodyPadX,
            m.footerRect.top,
            m.btnCancelDlRect.left - 12.0f,
            m.footerRect.bottom);
        draw::DrawTextEllipsis(
            ui,
            L"Đang cập nhật Sora Utility, vui lòng chờ giây lát...",
            fmtMeta115_ ? fmtMeta115_ : ui.fontSmall,
            noteR,
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const bool canCancel = CanCancelDownload();
        const bool hov = (canCancel && hover_ == HitKind::BtnCancelDownload);
        const bool prs = (canCancel && pressed_ == HitKind::BtnCancelDownload);

        D2D1_COLOR_F bg = Theme::BG_SURFACE_SUBTLE;
        D2D1_COLOR_F bd = Theme::BORDER_DEFAULT;
        D2D1_COLOR_F fg = Theme::TEXT_MUTED;
        if (canCancel) {
            if (prs) {
                bg = Theme::DANGER_BTN_BG;
                bd = Theme::DANGER_BTN_BORDER;
                fg = Theme::DANGER_BTN_TEXT;
            } else if (hov) {
                bg = Theme::DANGER_SOFT_BG;
                bd = Theme::DANGER_SOFT_BORDER;
                fg = Theme::DANGER_TEXT;
            } else {
                bg = Theme::BG_CARD;
                bd = Theme::BORDER_ACTIVE;
                fg = Theme::TEXT_PRIMARY;
            }
        }
        draw::FillRoundRect(ui, m.btnCancelDlRect, kBtnRadius, bg);
        draw::DrawRoundRect(ui, m.btnCancelDlRect, kBtnRadius, bd, 1.0f);
        draw::DrawTextClipped(
            ui, L"Hủy tải", btnFmt, m.btnCancelDlRect, fg,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        if (!info_.mandatory) {
            // Secondary button: "Để sau" (closes modal for this run only)
            const bool remHov = (hover_ == HitKind::BtnRemindLater);
            const bool remPrs = (pressed_ == HitKind::BtnRemindLater);
            draw::FillRoundRect(
                ui, m.btnRemindRect, kBtnRadius,
                remPrs ? Theme::ACCENT_SOFT_BG
                       : (remHov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD));
            draw::DrawRoundRect(
                ui, m.btnRemindRect, kBtnRadius,
                (remHov || remPrs) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT, 1.0f);
            draw::DrawTextClipped(
                ui, L"Để sau", btnFmt, m.btnRemindRect, Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        // Primary Gradient Button: "Cập nhật ngay" (or "Thử lại" after Failed)
        const bool updHov = (hover_ == HitKind::BtnUpdateNow);
        const bool updPrs = (pressed_ == HitKind::BtnUpdateNow);
        if (updHov || updPrs) {
            DrawVerticalGradRoundRect(
                ui, brPrimaryBtnHover_, m.btnUpdateRect, kBtnRadius, Theme::VSS45_BTN_PRIMARY_HOV_TOP);
        } else {
            DrawVerticalGradRoundRect(
                ui, brPrimaryBtn_, m.btnUpdateRect, kBtnRadius, Theme::VSS45_BTN_PRIMARY_TOP);
        }
        draw::DrawLine(
            ui,
            m.btnUpdateRect.left + kBtnRadius,
            m.btnUpdateRect.top + 1.0f,
            m.btnUpdateRect.right - kBtnRadius,
            m.btnUpdateRect.top + 1.0f,
            Theme::TURBO_BTN_TOP_SHEEN,
            1.0f);

        const std::wstring_view primaryLabel =
            (progress_.phase == UpdateDownloadPhase::Failed)
                ? std::wstring_view(L"Thử lại cập nhật")
                : std::wstring_view(L"Cập nhật ngay");
        draw::DrawTextClipped(
            ui, primaryLabel, btnFmt, m.btnUpdateRect, Theme::VSS45_PILL_TEXT,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Crisp outer modal border on top of header/body seam
    draw::DrawRoundRect(ui, m.modalRect, kModalRadius, Theme::BORDER_DEFAULT, 1.1f);
}

bool UpdateModal::OnMouseMove(float x, float y, float clientW, float clientH) {
    if (!open_) {
        return false;
    }
    const LayoutMetrics m = ComputeLayout(clientW, clientH);
    scroll_.SetMaxScroll(m.maxScroll);

    if (draggingScrollbar_ && m.maxScroll > 0.5f) {
        const float trackH = (std::max)(1.0f, m.scrollTrackRect.bottom - m.scrollTrackRect.top);
        const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float usable = (std::max)(1.0f, trackH - thumbH);
        const float frac = (std::clamp)(
            (y - scrollbarDragOffsetY_ - m.scrollTrackRect.top) / usable, 0.0f, 1.0f);
        scroll_.SetDragTarget(frac * m.maxScroll);
        return true;
    }

    const HitKind nextHover = HitTest(x, y, m);
    if (nextHover != hover_) {
        hover_ = nextHover;
        return true;
    }
    return false;
}

bool UpdateModal::OnMouseDown(float x, float y, float clientW, float clientH) {
    if (!open_) {
        return false;
    }
    const LayoutMetrics m = ComputeLayout(clientW, clientH);
    scroll_.SetMaxScroll(m.maxScroll);

    const HitKind hit = HitTest(x, y, m);
    hover_ = hit;
    pressed_ = hit;

    if (hit == HitKind::ScrollbarThumb && m.maxScroll > 0.5f) {
        draggingScrollbar_ = true;
        scrollbarDragOffsetY_ = y - m.scrollThumbRect.top;
        return true;
    }
    if (hit == HitKind::ScrollbarTrack && m.maxScroll > 0.5f) {
        const float trackH = (std::max)(1.0f, m.scrollTrackRect.bottom - m.scrollTrackRect.top);
        const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float usable = (std::max)(1.0f, trackH - thumbH);
        const float frac = (std::clamp)(
            (y - m.scrollTrackRect.top - thumbH * 0.5f) / usable, 0.0f, 1.0f);
        scroll_.JumpTo(frac * m.maxScroll);
        return true;
    }
    return true; // Modal blocks all click-through while open
}

bool UpdateModal::OnMouseUp(float x, float y, float clientW, float clientH) {
    if (!open_) {
        return false;
    }
    const LayoutMetrics m = ComputeLayout(clientW, clientH);
    scroll_.SetMaxScroll(m.maxScroll);

    if (draggingScrollbar_) {
        draggingScrollbar_ = false;
        pressed_ = HitKind::None;
        hover_ = HitTest(x, y, m);
        return true;
    }

    const HitKind wasPressed = pressed_;
    pressed_ = HitKind::None;
    const HitKind hit = HitTest(x, y, m);
    hover_ = hit;

    if (wasPressed == HitKind::None || hit != wasPressed) {
        return true;
    }

    switch (hit) {
    case HitKind::Backdrop:
    case HitKind::BtnCloseX:
    case HitKind::BtnRemindLater:
        if (CanDismiss()) {
            Close();
            if (cb_.onRemindLater) {
                cb_.onRemindLater();
            }
        }
        return true;

    case HitKind::BtnUpdateNow:
        if (!IsDownloading()) {
            const UpdateReleaseInfo infoCopy = info_;
            if (cb_.onStartDownload) {
                progress_ = UpdateDownloadProgress{};
                progress_.phase = UpdateDownloadPhase::Downloading;
                progress_.percent = 0;
                progress_.statusText = L"Đang kết nối máy chủ cập nhật...";
                cb_.onStartDownload(infoCopy);
            }
        }
        return true;

    case HitKind::BtnCancelDownload:
        if (CanCancelDownload() && cb_.onCancelDownload) {
            cb_.onCancelDownload();
        }
        return true;

    default:
        return true;
    }
}

bool UpdateModal::OnMouseWheel(float delta, float clientW, float clientH) {
    if (!open_) {
        return false;
    }
    const LayoutMetrics m = ComputeLayout(clientW, clientH);
    scroll_.SetMaxScroll(m.maxScroll);
    if (m.maxScroll <= 0.5f) {
        return true;
    }
    const float notches = (std::fabs(delta) >= 20.0f) ? (delta / 120.0f) : delta;
    scroll_.OnWheelNotches(notches);
    return true;
}

bool UpdateModal::OnKeyDown(WPARAM vk) {
    if (!open_) {
        return false;
    }
    if (vk == VK_ESCAPE) {
        if (CanDismiss()) {
            Close();
            if (cb_.onRemindLater) {
                cb_.onRemindLater();
            }
        }
        return true;
    }
    if (vk == VK_DOWN) {
        scroll_.OnWheelNotches(-0.6f);
        return true;
    }
    if (vk == VK_UP) {
        scroll_.OnWheelNotches(0.6f);
        return true;
    }
    return false;
}

bool UpdateModal::UpdateAnimation(float dtSeconds) {
    if (!open_) {
        return false;
    }
    return scroll_.Update(dtSeconds);
}

bool UpdateModal::NeedsAnimation() const noexcept {
    return open_ && scroll_.IsAnimating();
}

bool UpdateModal::WantsHandCursor() const noexcept {
    if (!open_) {
        return false;
    }
    if (draggingScrollbar_) {
        return true;
    }
    switch (hover_) {
    case HitKind::BtnCloseX:
    case HitKind::BtnRemindLater:
        return CanDismiss();
    case HitKind::BtnUpdateNow:
        return !IsDownloading();
    case HitKind::BtnCancelDownload:
        return CanCancelDownload();
    case HitKind::ScrollbarThumb:
    case HitKind::ScrollbarTrack:
        return true;
    default:
        return false;
    }
}

} // namespace volt
