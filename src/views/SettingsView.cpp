#include "views/SettingsView.h"

#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <string_view>
#include <utility>

#include "core/AppBrand.h"
#include "core/AppVersion.h"
#include "core/Win32Guards.h"
#include "ui/IconRenderer.h"

namespace volt {
namespace {

constexpr float kMarginX = 22.0f;
constexpr float kColGap = 16.0f;
constexpr float kCardRadius = 16.0f;
constexpr float kViewportBottomMargin = 100.0f; // >= 100px clearance above 8-tab Floating Bottom Dock

constexpr float kBadgeW = 54.0f;
constexpr float kBadgeH = 24.0f;
constexpr float kBadgeRadius = 7.0f;
constexpr float kSettingCardGap = 6.0f;
constexpr float kSettingCardMinH = 36.0f;
constexpr float kSettingCardMaxH = 50.0f;

constexpr float kTableHeaderH = 38.0f;
constexpr float kTableRowH = 52.0f;
constexpr float kLogLineH = 20.0f;
constexpr float kCheckboxSize = 16.0f;
constexpr float kScrollbarLaneW = 10.0f;
constexpr float kScrollbarW = 5.0f;
constexpr float kScrollbarHoverW = 7.0f;
constexpr float kBottomFadeH = 18.0f;
constexpr float kCaretBlinkPeriodSec = 0.53f;
constexpr size_t kMaxSearchLen = 64u;

constexpr std::array<std::wstring_view, 7> kLeftSubTabLabels = {
    L"Ứng dụng",
    L"Giao diện & Màu sắc",
    L"Hồ sơ & Hệ thống",
    L"Nhật ký",
    L"Cập nhật",
    L"Gói & Key",
    L"BugFixed"
};

constexpr std::array<uint32_t, 12> kCustomAccentSwatches = {
    0x2B84E6u, // Ice Sky
    0x0EA5E9u, // Ocean Cyan
    0x0D9488u, // Teal
    0x10B981u, // Emerald Mint
    0x22C55Eu, // Fresh Leaf
    0x2563EBu, // Cobalt
    0x6366F1u, // Indigo
    0x7C3AEDu, // Lavender
    0xA855F7u, // Orchid
    0xEC4899u, // Sakura
    0xE11D48u, // Rose
    0xD97706u  // Amber
};

constexpr std::array<const wchar_t*, 8> kThemePresetLabels = {
    L"Sora Ice",
    L"Midnight Black",
    L"Obsidian Carbon",
    L"Deep Navy",
    L"Emerald Dark",
    L"Sakura Soft",
    L"Lavender Mist",
    L"Tùy chỉnh"
};

constexpr std::array<const wchar_t*, 4> kCustomRoleLabels = {
    L"Nền",
    L"Thẻ",
    L"Nhấn",
    L"Chữ"
};

struct SettingCardMeta {
    std::wstring_view title;
    std::wstring_view subtitle;
};

constexpr std::array<SettingCardMeta, 10> kSettingItems = {{
    {L"Khởi động cùng Windows",
     L"Tự bật Sora Utility khi vào màn hình chính"},
    {L"Khởi chạy ở chế độ thu nhỏ",
     L"Mở âm thầm dưới khay hệ thống khi khởi động"},
    {L"Thu gọn xuống khay khi đóng (X) / thu nhỏ",
     L"Bấm X hoặc thu nhỏ sẽ ẩn gọn xuống khay (0% CPU)"},
    {L"Hiển thị thông báo Toast",
     L"Báo trạng thái gọn nhẹ ở góc dưới-phải"},
    {L"Tự động kiểm tra an toàn khi khởi động",
     L"Khôi phục phiên Overdrive nếu tắt nguồn đột ngột"},
    {L"Tự động tối ưu RAM nền cho Sora Utility",
     L"Thu gọn bộ nhớ đệm khi ẩn ứng dụng"},
    {L"Nhắc tạo khôi phục trước khi bật mục Rủi ro",
     L"Cảnh báo bảo vệ trước tinh chỉnh hệ thống sâu"},
    {L"Chế độ chuyên gia",
     L"Hiển thị thêm mục can thiệp Khởi động / Ổ đĩa (mặc định ẩn để đảm bảo an toàn)"},
    {L"Chống dội con lăn chuột",
     L"Lọc xung ngược lẻ trong 65ms giúp cuộn nhạy tức thì không nuốt tick"},
    {L"Sora Auto-Pilot (tự bật khi mở game)",
     L"Tự động ưu tiên khi chuyển vào Game bằng Windows Event Hook (0.0% CPU nền)"}
}};

constexpr std::array<std::wstring_view, 6> kTelemetryLabels = {
    L"Hệ điều hành",
    L"CPU",
    L"GPU",
    L"Bộ nhớ RAM",
    L"Ổ đĩa C:",
    L"Bộ nhớ VSS:"
};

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

std::wstring ToLowerVi(std::wstring s) {
    if (!s.empty()) {
        ::CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
    }
    return s;
}

std::wstring TrimSpaces(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && std::iswspace(static_cast<wint_t>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::iswspace(static_cast<wint_t>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::wstring FormatOneDecimal(double val) {
    if (!std::isfinite(val) || val < 0.0) {
        val = 0.0;
    }
    const long long tenths = std::llround(val * 10.0);
    return std::to_wstring(tenths / 10) + L"." + std::to_wstring(tenths % 10);
}

class ScopedClipboard {
public:
    explicit ScopedClipboard(HWND owner = nullptr) noexcept : open_(::OpenClipboard(owner) != FALSE) {}
    ~ScopedClipboard() noexcept {
        if (open_) {
            ::CloseClipboard();
        }
    }
    ScopedClipboard(const ScopedClipboard&) = delete;
    ScopedClipboard& operator=(const ScopedClipboard&) = delete;
    explicit operator bool() const noexcept { return open_; }

private:
    bool open_ = false;
};

class ScopedGlobalLock {
public:
    explicit ScopedGlobalLock(HGLOBAL hMem) noexcept
        : handle_(hMem), ptr_(hMem ? ::GlobalLock(hMem) : nullptr) {}
    ~ScopedGlobalLock() noexcept {
        if (handle_ && ptr_) {
            ::GlobalUnlock(handle_);
        }
    }
    ScopedGlobalLock(const ScopedGlobalLock&) = delete;
    ScopedGlobalLock& operator=(const ScopedGlobalLock&) = delete;
    const void* Get() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    HGLOBAL handle_ = nullptr;
    void* ptr_ = nullptr;
};

std::wstring ReadWindowsBuildOnce() {
    ScopedRegKey hKey;
    if (::RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
            0,
            KEY_QUERY_VALUE | KEY_WOW64_64KEY,
            hKey.Put()) != ERROR_SUCCESS || !hKey) {
        return L"";
    }
    wchar_t buildBuf[64]{};
    DWORD buildBytes = sizeof(buildBuf);
    DWORD type = 0;
    std::wstring result;
    if (::RegQueryValueExW(
            hKey.Get(),
            L"CurrentBuildNumber",
            nullptr,
            &type,
            reinterpret_cast<BYTE*>(buildBuf),
            &buildBytes) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ)) {
        buildBuf[(std::size(buildBuf)) - 1] = L'\0';
        result = buildBuf;
    }
    DWORD ubr = 0;
    DWORD ubrSize = sizeof(ubr);
    if (!result.empty() &&
        ::RegQueryValueExW(
            hKey.Get(),
            L"UBR",
            nullptr,
            &type,
            reinterpret_cast<BYTE*>(&ubr),
            &ubrSize) == ERROR_SUCCESS &&
        type == REG_DWORD) {
        result += L"." + std::to_wstring(ubr);
    }
    return result;
}

bool GetSettingField(const AppSettingsRecord& s, int index) noexcept {
    switch (index) {
        case 0: return s.startWithWindows;
        case 1: return s.startMinimizedWithWindows;
        case 2: return s.minimizeToTray;
        case 3: return s.showToasts;
        case 4: return s.autoSafetyCheckOnStartup;
        case 5: return s.autoTrimRamInBackground;
        case 6: return s.warnRestorePointBeforeRisky;
        case 8: return s.scrollBounceFilter;
        case 9: return s.autoPilotEnabled;
        default: return false;
    }
}

void SetSettingField(AppSettingsRecord& s, int index, bool value) noexcept {
    switch (index) {
        case 0: s.startWithWindows = value; break;
        case 1: s.startMinimizedWithWindows = value; break;
        case 2: s.minimizeToTray = value; break;
        case 3: s.showToasts = value; break;
        case 4: s.autoSafetyCheckOnStartup = value; break;
        case 5: s.autoTrimRamInBackground = value; break;
        case 6: s.warnRestorePointBeforeRisky = value; break;
        case 8: s.scrollBounceFilter = value; break;
        case 9: s.autoPilotEnabled = value; break;
        default: break;
    }
}

bool ContainsAsciiInsensitive(std::wstring_view haystack, std::wstring_view needleUpper) noexcept {
    if (needleUpper.empty() || haystack.size() < needleUpper.size()) {
        return false;
    }
    for (size_t i = 0; i + needleUpper.size() <= haystack.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needleUpper.size(); ++j) {
            wchar_t c = haystack[i + j];
            if (c >= L'a' && c <= L'z') {
                c = static_cast<wchar_t>(c - L'a' + L'A');
            }
            if (c != needleUpper[j]) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

D2D1_COLOR_F ClassifyLogLineColor(std::wstring_view line) noexcept {
    if (ContainsAsciiInsensitive(line, L"[ERROR]") ||
        ContainsAsciiInsensitive(line, L"FAIL") ||
        ContainsAsciiInsensitive(line, L"= FALSE") ||
        ContainsAsciiInsensitive(line, L"ERROR:")) {
        return Theme::LOG_ERR_TEXT;
    }
    if (ContainsAsciiInsensitive(line, L"= TRUE") ||
        ContainsAsciiInsensitive(line, L"[OK]") ||
        ContainsAsciiInsensitive(line, L"PASS") ||
        ContainsAsciiInsensitive(line, L"SUCCESS") ||
        ContainsAsciiInsensitive(line, L" OK")) {
        return Theme::LOG_OK_TEXT;
    }
    return Theme::LOG_TEXT;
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
        D2D1::Point2F(0.0f, 1.0f));
    if (FAILED(rt->CreateLinearGradientBrush(props, stopCol.ptr, &br))) {
        return nullptr;
    }
    return br;
}

ID2D1LinearGradientBrush* CreateHorizontalLinearBrush(ID2D1RenderTarget* rt,
                                                      const D2D1_COLOR_F& leftCol,
                                                      const D2D1_COLOR_F& rightCol) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, leftCol},
        {1.0f, rightCol}
    };
    ComScoped<ID2D1GradientStopCollection> stopCol;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &stopCol.ptr)) || !stopCol.ptr) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f),
        D2D1::Point2F(1.0f, 0.0f));
    if (FAILED(rt->CreateLinearGradientBrush(props, stopCol.ptr, &br))) {
        return nullptr;
    }
    return br;
}

IDWriteTextFormat* CreateFormat(IDWriteFactory* dw,
                                DWRITE_FONT_WEIGHT weight,
                                float sizeDip,
                                const wchar_t* preferredFamily = Theme::FONT_FAMILY) noexcept {
    if (!dw) {
        return nullptr;
    }
    IDWriteTextFormat* fmt = nullptr;
    HRESULT hr = dw->CreateTextFormat(
        preferredFamily,
        nullptr,
        weight,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        sizeDip,
        L"vi-VN",
        &fmt);
    if (FAILED(hr) || !fmt) {
        hr = dw->CreateTextFormat(
            Theme::FONT_FAMILY_FALLBACK,
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            sizeDip,
            L"vi-VN",
            &fmt);
    }
    if (SUCCEEDED(hr) && fmt) {
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0u, 0u};
        ComScoped<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(fmt, &ellipsis.ptr)) && ellipsis.ptr) {
            fmt->SetTrimming(&trim, ellipsis.ptr);
        } else {
            fmt->SetTrimming(&trim, nullptr);
        }
    }
    return fmt;
}

void FillRoundRectCachedVert(const UiResources& ui,
                             ID2D1LinearGradientBrush* br,
                             const D2D1_RECT_F& rect,
                             float radius,
                             const D2D1_COLOR_F& fallbackCol,
                             float extraOpacity = 1.0f) noexcept {
    if (!ui.rt || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float op = (std::clamp)(ui.contentAlpha * extraOpacity, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }
    if (br) {
        br->SetStartPoint(D2D1::Point2F(rect.left, rect.top));
        br->SetEndPoint(D2D1::Point2F(rect.left, rect.bottom));
        br->SetOpacity(op);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), br);
    } else {
        draw::FillRoundRect(ui, rect, radius, Theme::WithAlpha(fallbackCol, fallbackCol.a * extraOpacity));
    }
}

void FillRoundRectCachedHoriz(const UiResources& ui,
                              ID2D1LinearGradientBrush* br,
                              const D2D1_RECT_F& rect,
                              float radius,
                              const D2D1_COLOR_F& fallbackCol,
                              float extraOpacity = 1.0f) noexcept {
    if (!ui.rt || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float op = (std::clamp)(ui.contentAlpha * extraOpacity, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }
    if (br) {
        br->SetStartPoint(D2D1::Point2F(rect.left, rect.top));
        br->SetEndPoint(D2D1::Point2F(rect.right, rect.top));
        br->SetOpacity(op);
        ui.rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), br);
    } else {
        draw::FillRoundRect(ui, rect, radius, Theme::WithAlpha(fallbackCol, fallbackCol.a * extraOpacity));
    }
}

// 8 distinct thin cached vector icons (15x15 centered around (0,0), ZERO lightning icons)
ID2D1PathGeometry* BuildSettingIconGeometry(ID2D1Factory* factory, int index) noexcept {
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

    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

    switch (index) {
        case 0: {
            // 0: Power / Startup symbol (open top arc + vertical stem)
            constexpr float r = 5.8f;
            const float a0 = -45.0f * kDegToRad;
            const float a1 = 225.0f * kDegToRad;
            sink.ptr->BeginFigure(D2D1::Point2F(r * std::cos(a0), 0.6f + r * std::sin(a0)), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(r * std::cos(a1), 0.6f + r * std::sin(a1)),
                D2D1::SizeF(r, r), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
            sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

            sink.ptr->BeginFigure(D2D1::Point2F(0.0f, -6.4f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(0.0f, -0.6f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }
        case 1: {
            // 1: Start minimized window + bottom bar
            sink.ptr->BeginFigure(D2D1::Point2F(-6.0f, -5.2f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(6.0f, -5.2f));
            sink.ptr->AddLine(D2D1::Point2F(6.0f, 3.2f));
            sink.ptr->AddLine(D2D1::Point2F(-6.0f, 3.2f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

            sink.ptr->BeginFigure(D2D1::Point2F(-3.4f, 6.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(3.4f, 6.0f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

            sink.ptr->BeginFigure(D2D1::Point2F(-2.2f, -1.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(2.2f, -1.0f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }
        case 2: {
            // 2: Tray-down dock basket + centered downward arrow
            sink.ptr->BeginFigure(D2D1::Point2F(-6.2f, 1.4f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(-6.2f, 5.6f));
            sink.ptr->AddLine(D2D1::Point2F(6.2f, 5.6f));
            sink.ptr->AddLine(D2D1::Point2F(6.2f, 1.4f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

            sink.ptr->BeginFigure(D2D1::Point2F(0.0f, -6.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(0.0f, 1.8f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

            sink.ptr->BeginFigure(D2D1::Point2F(-3.0f, -0.8f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(0.0f, 2.2f));
            sink.ptr->AddLine(D2D1::Point2F(3.0f, -0.8f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }
        case 3: {
            // 3: Notification bell + clapper bar
            sink.ptr->BeginFigure(D2D1::Point2F(-4.2f, 3.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(-4.2f, -1.2f));
            sink.ptr->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(4.2f, -1.2f),
                D2D1::SizeF(4.2f, 4.2f), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink.ptr->AddLine(D2D1::Point2F(4.2f, 3.0f));
            sink.ptr->AddLine(D2D1::Point2F(5.8f, 3.8f));
            sink.ptr->AddLine(D2D1::Point2F(-5.8f, 3.8f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

            sink.ptr->BeginFigure(D2D1::Point2F(-1.4f, 6.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(1.4f, 6.0f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }
        case 4: {
            // 4: Shield with centered checkmark
            sink.ptr->BeginFigure(D2D1::Point2F(0.0f, -6.6f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(5.6f, -4.4f));
            sink.ptr->AddLine(D2D1::Point2F(5.6f, 0.2f));
            sink.ptr->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(5.6f, 3.8f),
                D2D1::Point2F(2.8f, 5.8f),
                D2D1::Point2F(0.0f, 6.8f)));
            sink.ptr->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(-2.8f, 5.8f),
                D2D1::Point2F(-5.6f, 3.8f),
                D2D1::Point2F(-5.6f, 0.2f)));
            sink.ptr->AddLine(D2D1::Point2F(-5.6f, -4.4f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

            sink.ptr->BeginFigure(D2D1::Point2F(-2.4f, 0.1f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(-0.5f, 2.0f));
            sink.ptr->AddLine(D2D1::Point2F(2.7f, -1.6f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }
        case 5: {
            // 5: RAM / Memory chip with pins
            sink.ptr->BeginFigure(D2D1::Point2F(-4.2f, -4.2f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(4.2f, -4.2f));
            sink.ptr->AddLine(D2D1::Point2F(4.2f, 4.2f));
            sink.ptr->AddLine(D2D1::Point2F(-4.2f, 4.2f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

            sink.ptr->BeginFigure(D2D1::Point2F(-1.6f, -1.6f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(1.6f, -1.6f));
            sink.ptr->AddLine(D2D1::Point2F(1.6f, 1.6f));
            sink.ptr->AddLine(D2D1::Point2F(-1.6f, 1.6f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

            // Top & bottom pins
            for (float px : {-1.8f, 1.8f}) {
                sink.ptr->BeginFigure(D2D1::Point2F(px, -6.5f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink.ptr->AddLine(D2D1::Point2F(px, -4.2f));
                sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

                sink.ptr->BeginFigure(D2D1::Point2F(px, 4.2f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink.ptr->AddLine(D2D1::Point2F(px, 6.5f));
                sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

                sink.ptr->BeginFigure(D2D1::Point2F(-6.5f, px), D2D1_FIGURE_BEGIN_HOLLOW);
                sink.ptr->AddLine(D2D1::Point2F(-4.2f, px));
                sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

                sink.ptr->BeginFigure(D2D1::Point2F(4.2f, px), D2D1_FIGURE_BEGIN_HOLLOW);
                sink.ptr->AddLine(D2D1::Point2F(6.5f, px));
                sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
            }
            break;
        }
        case 6: {
            // 6: Restore / Backup history clock (CCW arc + arrowhead + clock hands)
            constexpr float r = 5.8f;
            const float aStart = 150.0f * kDegToRad;
            const float aEnd = -140.0f * kDegToRad;
            const D2D1_POINT_2F pStart = D2D1::Point2F(r * std::cos(aStart), r * std::sin(aStart));
            const D2D1_POINT_2F pEnd = D2D1::Point2F(r * std::cos(aEnd), r * std::sin(aEnd));
            sink.ptr->BeginFigure(pStart, D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddArc(D2D1::ArcSegment(
                pEnd,
                D2D1::SizeF(r, r), 0.0f,
                D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
            sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

            // Arrowhead at pEnd
            sink.ptr->BeginFigure(D2D1::Point2F(pEnd.x - 0.6f, pEnd.y - 2.6f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(pEnd);
            sink.ptr->AddLine(D2D1::Point2F(pEnd.x + 2.6f, pEnd.y + 0.5f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

            // Clock hands
            sink.ptr->BeginFigure(D2D1::Point2F(0.0f, -3.0f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink.ptr->AddLine(D2D1::Point2F(0.0f, 0.2f));
            sink.ptr->AddLine(D2D1::Point2F(2.4f, 1.6f));
            sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
            break;
        }
        default: {
            // 7: Expert Mode — precision 3-track calibration sliders (ZERO lightning)
            constexpr std::array<float, 3> ys = {-4.2f, 0.0f, 4.2f};
            constexpr std::array<float, 3> knobs = {-2.2f, 2.4f, -0.6f};
            for (size_t k = 0; k < 3u; ++k) {
                const float y = ys[k];
                const float kx = knobs[k];
                sink.ptr->BeginFigure(D2D1::Point2F(-6.0f, y), D2D1_FIGURE_BEGIN_HOLLOW);
                sink.ptr->AddLine(D2D1::Point2F(6.0f, y));
                sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

                sink.ptr->BeginFigure(D2D1::Point2F(kx, y - 1.7f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink.ptr->AddLine(D2D1::Point2F(kx, y + 1.7f));
                sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
            }
            break;
        }
    }

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

void DrawTranslatedSettingIcon(const UiResources& ui,
                               ID2D1PathGeometry* geo,
                               float cx,
                               float cy,
                               const D2D1_COLOR_F& color,
                               ID2D1StrokeStyle* strokeStyle) noexcept {
    if (!ui.rt || !ui.brush || !geo) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    D2D1_MATRIX_3X2_F savedXf{};
    ui.rt->GetTransform(&savedXf);
    ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * savedXf);
    ui.brush->SetColor(col);
    ui.rt->DrawGeometry(geo, ui.brush, 1.45f, strokeStyle);
    ui.rt->SetTransform(savedXf);
}

void DrawCloseCross(const UiResources& ui,
                    float cx,
                    float cy,
                    const D2D1_COLOR_F& color,
                    ID2D1StrokeStyle* strokeStyle) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);
    ui.rt->DrawLine(D2D1::Point2F(cx - 3.2f, cy - 3.2f), D2D1::Point2F(cx + 3.2f, cy + 3.2f),
                    ui.brush, 1.5f, strokeStyle);
    ui.rt->DrawLine(D2D1::Point2F(cx + 3.2f, cy - 3.2f), D2D1::Point2F(cx - 3.2f, cy + 3.2f),
                    ui.brush, 1.5f, strokeStyle);
}

ID2D1PathGeometry* BuildRefreshArrowGeometry(ID2D1Factory* factory) noexcept {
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

    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float startRad = 30.0f * kDegToRad;
    const float endRad = 315.0f * kDegToRad;
    const D2D1_POINT_2F pStart = D2D1::Point2F(std::cos(startRad), std::sin(startRad));
    const D2D1_POINT_2F pEnd = D2D1::Point2F(std::cos(endRad), std::sin(endRad));

    sink.ptr->BeginFigure(pStart, D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddArc(D2D1::ArcSegment(
        pEnd,
        D2D1::SizeF(1.0f, 1.0f),
        0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,
        D2D1_ARC_SIZE_LARGE));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    sink.ptr->BeginFigure(D2D1::Point2F(pEnd.x - 0.52f, pEnd.y + 0.04f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(pEnd);
    sink.ptr->AddLine(D2D1::Point2F(pEnd.x + 0.06f, pEnd.y - 0.52f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildMiniTagGeometry(ID2D1Factory* factory) noexcept {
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

    sink.ptr->BeginFigure(D2D1::Point2F(-4.8f, -4.5f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddLine(D2D1::Point2F(0.0f, -4.5f));
    sink.ptr->AddLine(D2D1::Point2F(5.0f, 0.5f));
    sink.ptr->AddLine(D2D1::Point2F(0.5f, 5.0f));
    sink.ptr->AddLine(D2D1::Point2F(-4.8f, -0.2f));
    sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

    if (FAILED(sink.ptr->Close())) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

void DrawCachedRefreshArrow(const UiResources& ui,
                            ID2D1PathGeometry* unitGeo,
                            float cx,
                            float cy,
                            float radius,
                            float strokeWidth,
                            const D2D1_COLOR_F& color,
                            ID2D1StrokeStyle* strokeStyle) noexcept {
    if (!ui.rt || !ui.brush || !unitGeo || radius <= 0.1f) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    D2D1_MATRIX_3X2_F savedXf{};
    ui.rt->GetTransform(&savedXf);
    const D2D1_MATRIX_3X2_F xf =
        D2D1::Matrix3x2F::Scale(radius, radius) *
        D2D1::Matrix3x2F::Translation(cx, cy) *
        savedXf;
    ui.rt->SetTransform(xf);
    ui.brush->SetColor(col);
    ui.rt->DrawGeometry(unitGeo, ui.brush, strokeWidth / radius, strokeStyle);
    ui.rt->SetTransform(savedXf);
}

void DrawCachedMiniTag(const UiResources& ui,
                       ID2D1PathGeometry* tagGeo,
                       float cx,
                       float cy,
                       const D2D1_COLOR_F& color,
                       ID2D1StrokeStyle* strokeStyle) noexcept {
    if (!ui.rt || !ui.brush || !tagGeo) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    D2D1_MATRIX_3X2_F savedXf{};
    ui.rt->GetTransform(&savedXf);
    ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * savedXf);
    ui.brush->SetColor(col);
    ui.rt->DrawGeometry(tagGeo, ui.brush, 1.2f, strokeStyle);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(-2.1f, -2.0f), 1.0f, 1.0f), ui.brush);
    ui.rt->SetTransform(savedXf);
}

void DrawPlusIcon(const UiResources& ui,
                  float cx,
                  float cy,
                  float halfLen,
                  const D2D1_COLOR_F& color,
                  ID2D1StrokeStyle* strokeStyle) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);
    ui.rt->DrawLine(D2D1::Point2F(cx - halfLen, cy), D2D1::Point2F(cx + halfLen, cy),
                    ui.brush, 1.7f, strokeStyle);
    ui.rt->DrawLine(D2D1::Point2F(cx, cy - halfLen), D2D1::Point2F(cx, cy + halfLen),
                    ui.brush, 1.7f, strokeStyle);
}

enum class CheckboxState {
    Unchecked = 0,
    Checked,
    Indeterminate
};

void DrawCheckbox(const UiResources& ui,
                  const D2D1_RECT_F& rect,
                  CheckboxState state,
                  bool hovered,
                  ID2D1StrokeStyle* strokeStyle) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const float r = 4.0f;
    if (state == CheckboxState::Unchecked) {
        draw::FillRoundRect(ui, rect, r, hovered ? Theme::ROW_HOVER : Theme::BG_CARD);
        draw::DrawRoundRect(ui, rect, r, hovered ? Theme::CHECKBOX_CHECKED_BG : Theme::CHECKBOX_BORDER, 1.2f);
        return;
    }

    draw::FillRoundRect(ui, rect, r, Theme::CHECKBOX_CHECKED_BG);
    const D2D1_COLOR_F glyphCol = draw::ApplyContentAlpha(ui, Theme::TEXT_ON_ACCENT);
    if (glyphCol.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(glyphCol);

    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    if (state == CheckboxState::Indeterminate) {
        ui.rt->DrawLine(
            D2D1::Point2F(cx - 3.8f, cy),
            D2D1::Point2F(cx + 3.8f, cy),
            ui.brush, 1.8f, strokeStyle);
    } else {
        ui.rt->DrawLine(
            D2D1::Point2F(cx - 3.6f, cy + 0.1f),
            D2D1::Point2F(cx - 1.0f, cy + 2.8f),
            ui.brush, 1.8f, strokeStyle);
        ui.rt->DrawLine(
            D2D1::Point2F(cx - 1.0f, cy + 2.8f),
            D2D1::Point2F(cx + 3.8f, cy - 2.6f),
            ui.brush, 1.8f, strokeStyle);
    }
}

void DrawTactileIceButton(const UiResources& ui,
                          const D2D1_RECT_F& rect,
                          float radius,
                          bool hovered,
                          bool pressed,
                          bool disabled,
                          ID2D1LinearGradientBrush* brNormal,
                          ID2D1LinearGradientBrush* brHover) noexcept {
    if (disabled) {
        draw::FillRoundRect(ui, rect, radius, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
        return;
    }
    if (pressed) {
        draw::FillRoundRect(ui, rect, radius, Theme::TURBO_PURGE_ICE_PRESSED_BG);
        draw::DrawRoundRect(ui, rect, radius, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.2f);
        return;
    }
    if (hovered) {
        FillRoundRectCachedVert(ui, brHover, rect, radius, Theme::TURBO_PURGE_ICE_HOVER_TOP);
        draw::DrawRoundRect(ui, rect, radius, Theme::TURBO_PURGE_ICE_HOVER_BORDER, 1.2f);
        draw::DrawLine(ui, rect.left + radius, rect.top + 1.0f, rect.right - radius, rect.top + 1.0f,
                       Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
        return;
    }
    FillRoundRectCachedVert(ui, brNormal, rect, radius, Theme::TURBO_PURGE_ICE_TOP);
    draw::DrawRoundRect(ui, rect, radius, Theme::TURBO_PURGE_ICE_BORDER, 1.2f);
    draw::DrawLine(ui, rect.left + radius, rect.top + 1.0f, rect.right - radius, rect.top + 1.0f,
                   Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
}

void DrawSoftDangerButton(const UiResources& ui,
                          const D2D1_RECT_F& rect,
                          float radius,
                          bool hovered,
                          bool pressed,
                          bool enabled,
                          std::wstring_view text,
                          IDWriteTextFormat* fmt) noexcept {
    if (!enabled) {
        draw::FillRoundRect(ui, rect, radius, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextClipped(ui, text, fmt, rect, Theme::TEXT_MUTED,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        return;
    }
    const D2D1_COLOR_F bg = pressed
        ? Theme::DANGER_BTN_BG
        : (hovered ? Theme::WithAlpha(Theme::DANGER_BTN_BG, 0.72f) : Theme::RISK_DANGER_BG);
    const D2D1_COLOR_F bd = (hovered || pressed) ? Theme::DANGER_BTN_BORDER : Theme::RISK_DANGER_BORDER;
    draw::FillRoundRect(ui, rect, radius, bg);
    draw::DrawRoundRect(ui, rect, radius, bd, 1.0f);
    draw::DrawTextClipped(ui, text, fmt, rect, Theme::RISK_DANGER_TEXT,
                          DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void DrawWhiteSecondaryButton(const UiResources& ui,
                              const D2D1_RECT_F& rect,
                              float radius,
                              bool hovered,
                              bool pressed,
                              bool enabled,
                              std::wstring_view text,
                              IDWriteTextFormat* fmt) noexcept {
    if (!enabled) {
        draw::FillRoundRect(ui, rect, radius, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextClipped(ui, text, fmt, rect, Theme::TEXT_MUTED,
                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        return;
    }
    const D2D1_COLOR_F bg = pressed
        ? Theme::ACCENT_SOFT_BG
        : (hovered ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD);
    const D2D1_COLOR_F bd = (hovered || pressed) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT;
    const D2D1_COLOR_F fg = (hovered || pressed) ? Theme::ACCENT_TEXT : Theme::TEXT_PRIMARY;
    draw::FillRoundRect(ui, rect, radius, bg);
    draw::DrawRoundRect(ui, rect, radius, bd, 1.0f);
    draw::DrawTextClipped(ui, text, fmt, rect, fg,
                          DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void DrawMiniCalendarIcon(const UiResources& ui,
                          float x,
                          float cy,
                          const D2D1_COLOR_F& color,
                          ID2D1StrokeStyle* strokeStyle) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);
    const D2D1_RECT_F box = D2D1::RectF(x, cy - 4.5f, x + 10.0f, cy + 5.0f);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(box, 2.0f, 2.0f), ui.brush, 1.2f, strokeStyle);
    ui.rt->DrawLine(D2D1::Point2F(x + 0.5f, cy - 1.5f), D2D1::Point2F(x + 9.5f, cy - 1.5f), ui.brush, 1.1f);
    ui.rt->DrawLine(D2D1::Point2F(x + 3.0f, cy - 6.0f), D2D1::Point2F(x + 3.0f, cy - 3.6f), ui.brush, 1.2f, strokeStyle);
    ui.rt->DrawLine(D2D1::Point2F(x + 7.0f, cy - 6.0f), D2D1::Point2F(x + 7.0f, cy - 3.6f), ui.brush, 1.2f, strokeStyle);
}

void DrawTextSingleLineTrimmed(const UiResources& ui,
                               std::wstring_view text,
                               IDWriteTextFormat* format,
                               const D2D1_RECT_F& rect,
                               const D2D1_COLOR_F& color,
                               DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
                               DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER) noexcept {
    if (!ui.rt || !ui.brush || !format || text.empty() ||
        rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const D2D1_COLOR_F effective = draw::ApplyContentAlpha(ui, color);
    if (effective.a <= 0.001f) {
        return;
    }
    const DWRITE_TEXT_ALIGNMENT prevH = format->GetTextAlignment();
    const DWRITE_PARAGRAPH_ALIGNMENT prevV = format->GetParagraphAlignment();
    format->SetTextAlignment(hAlign);
    format->SetParagraphAlignment(vAlign);
    const D2D1_RECT_F drawRect = ui.isScrolling ? rect : draw::SnapRect(ui, rect);
    const D2D1_DRAW_TEXT_OPTIONS opts =
        D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_NO_SNAP;
    ui.brush->SetColor(effective);
    ui.rt->DrawText(
        text.data(),
        static_cast<UINT32>(text.size()),
        format,
        drawRect,
        ui.brush,
        opts,
        DWRITE_MEASURING_MODE_NATURAL);
    format->SetTextAlignment(prevH);
    format->SetParagraphAlignment(prevV);
}

} // namespace

SettingsView::SettingsView() {
    osBuildNumber_ = ReadWindowsBuildOnce();
    RebuildTelemetryStrings();
}

SettingsView::~SettingsView() {
    ReleaseCachedResources();
}

void SettingsView::SetAppSettings(const AppSettingsRecord& settings) {
    settings_ = settings;
}

AppSettingsRecord SettingsView::GetAppSettings() const noexcept {
    return settings_;
}

void SettingsView::SetAuthSession(const AuthSession& session) {
    authSession_ = session;
}

void SettingsView::SetHardwareInfo(const HardwareSnapshot& snap, const SystemDriveSpace& drive) {
    hw_ = snap;
    drive_ = drive;
    RebuildTelemetryStrings();
}

void SettingsView::SetRestorePoints(std::vector<RestorePointEntry> entries) {
    restorePoints_ = std::move(entries);

    std::unordered_set<uint32_t> validSeqs;
    validSeqs.reserve(restorePoints_.size());
    lowerDescriptions_.clear();
    lowerTimes_.clear();
    lowerDescriptions_.reserve(restorePoints_.size());
    lowerTimes_.reserve(restorePoints_.size());

    for (const auto& entry : restorePoints_) {
        validSeqs.insert(entry.sequenceNumber);
        lowerDescriptions_.push_back(ToLowerVi(entry.description));
        lowerTimes_.push_back(ToLowerVi(entry.creationTimeFormatted));
    }

    for (auto it = selectedSeqs_.begin(); it != selectedSeqs_.end();) {
        if (validSeqs.find(*it) == validSeqs.end()) {
            it = selectedSeqs_.erase(it);
        } else {
            ++it;
        }
    }

    RebuildFilter();
}

void SettingsView::SetVssStorageSummary(const std::wstring& summary) {
    vssStorageSummary_ = summary.empty() ? L"Chưa cấp dung lượng VSS" : summary;
    RebuildTelemetryStrings();
}

void SettingsView::SetLogLines(std::vector<std::wstring> lines) {
    logLines_ = std::move(lines);
    if (hasLastBounds_) {
        const LayoutMetrics m = ComputeLayout(lastBounds_);
        logScroll_.SetMaxScroll(m.logMaxScroll);
    }
}

void SettingsView::SetBusyStates(bool loadingList,
                                 bool creatingPoint,
                                 bool deletingPoints,
                                 bool cleaningTemp,
                                 bool repairingVss,
                                 bool profileBusy) {
    loadingList_ = loadingList;
    creatingPoint_ = creatingPoint;
    deletingPoints_ = deletingPoints;
    cleaningTemp_ = cleaningTemp;
    repairingVss_ = repairingVss;
    profileBusy_ = profileBusy;
}

void SettingsView::SetLeftSubTab(int idx) {
    const int clamped = (std::clamp)(idx, 0, kLeftSubTabCount - 1);
    if (clamped != leftSubTab_) {
        leftSubTab_ = clamped;
        draggingLogScrollbar_ = false;
        if (leftSubTab_ == 3 && logLines_.empty() && onRefreshLogs_) {
            onRefreshLogs_();
        }
        if (leftSubTab_ == 6 && !fileSafetyLoadedOnce_ && !fileSafetyLoading_ && onInspectFileSafety_) {
            onInspectFileSafety_();
        }
    }
}

int SettingsView::GetLeftSubTab() const noexcept {
    return leftSubTab_;
}

bool SettingsView::IsModalOpen() const noexcept {
    return activeModal_ != ActiveModal::None;
}

void SettingsView::OpenCreateRestoreModal() {
    activeModal_ = ActiveModal::CreateRestore;
    createNameInput_ = RestorePointManager::GenerateDefaultBackupName();
    createSelectAll_ = false;
    caretBlinkElapsed_ = 0.0f;
    caretVisible_ = true;
    searchFocused_ = false;
    pressed_ = {};
}

void SettingsView::SetOnSettingsChanged(std::function<void(const AppSettingsRecord&)> cb) {
    onSettingsChanged_ = std::move(cb);
}

void SettingsView::SetOnQuickCleanTemp(std::function<void()> cb) {
    onQuickCleanTemp_ = std::move(cb);
}

void SettingsView::SetOnOpenConfigFolder(std::function<void()> cb) {
    onOpenConfigFolder_ = std::move(cb);
}

void SettingsView::SetOnRestoreAllDefaults(std::function<void()> cb) {
    onRestoreAllDefaults_ = std::move(cb);
}

void SettingsView::SetOnCreateRestorePoint(std::function<void(const std::wstring& asciiName)> cb) {
    onCreateRestorePoint_ = std::move(cb);
}

void SettingsView::SetOnRepairVss(std::function<void()> cb) {
    onRepairVss_ = std::move(cb);
}

void SettingsView::SetOnRestoreToSequence(std::function<void(uint32_t seqNum, const std::wstring& desc)> cb) {
    onRestoreToSequence_ = std::move(cb);
}

void SettingsView::SetOnDeleteRestorePoints(std::function<void(const std::vector<uint32_t>&)> cb) {
    onDeleteRestorePoints_ = std::move(cb);
}

void SettingsView::SetOnLaunchRestoreUi(std::function<void()> cb) {
    onLaunchRestoreUi_ = std::move(cb);
}

void SettingsView::SetOnRefreshRestorePoints(std::function<void()> cb) {
    onRefreshRestorePoints_ = std::move(cb);
}

void SettingsView::SetOnExportProfile(std::function<void()> cb) {
    onExportProfile_ = std::move(cb);
}

void SettingsView::SetOnImportProfile(std::function<void()> cb) {
    onImportProfile_ = std::move(cb);
}

void SettingsView::SetOnAllocateVss10(std::function<void()> cb) {
    onAllocateVss10_ = std::move(cb);
}

void SettingsView::SetOnRefreshLogs(std::function<void()> cb) {
    onRefreshLogs_ = std::move(cb);
}

void SettingsView::SetOnClearLogsAndCache(std::function<void()> cb) {
    onClearLogsAndCache_ = std::move(cb);
}

void SettingsView::SetCallbacks(const SettingsViewCallbacks& callbacks) {
    onSignOut_ = callbacks.onSignOut;
    onOpenLegal_ = callbacks.onOpenLegal;
    onShowInfoToast_ = callbacks.onShowInfoToast;
}

void SettingsView::SetOnSignOut(std::function<void()> cb) {
    onSignOut_ = std::move(cb);
}

void SettingsView::SetOnOpenLegal(std::function<void()> cb) {
    onOpenLegal_ = std::move(cb);
}

void SettingsView::SetOnShowInfoToast(std::function<void(const std::wstring& message)> cb) {
    onShowInfoToast_ = std::move(cb);
}

void SettingsView::SetUpdateUiState(bool autoCheckOnStartup,
                                    const std::wstring& statusText,
                                    bool hasUpdateAvailable,
                                    bool checkingNow,
                                    bool unconfigured) {
    updateAutoCheck_ = autoCheckOnStartup;
    updateAvailable_ = hasUpdateAvailable;
    updateChecking_ = checkingNow;
    updateUnconfigured_ = unconfigured;
    if (!statusText.empty()) {
        updateStatusText_ = statusText;
    } else if (checkingNow) {
        updateStatusText_ = L"Đang kiểm tra...";
    } else if (unconfigured) {
        updateStatusText_ = L"Chưa cấu hình nguồn cập nhật";
    } else if (hasUpdateAvailable) {
        updateStatusText_ = L"Có phiên bản mới sẵn sàng cập nhật";
    } else {
        updateStatusText_ = L"Đang ở phiên bản mới nhất";
    }
}

void SettingsView::SetOnCheckUpdatesNow(std::function<void()> cb) {
    onCheckUpdatesNow_ = std::move(cb);
}

void SettingsView::SetOnToggleAutoUpdate(std::function<void(bool enabled)> cb) {
    onToggleAutoUpdate_ = std::move(cb);
}

void SettingsView::SetOnThemeChanged(
    std::function<void(int presetId, uint32_t customAccentRgb, bool sparkleEnabled)> cb) {
    onThemeChanged_ = std::move(cb);
}

void SettingsView::SetFileSafetyState(std::vector<FileSafetyEntry> entries, bool loading) {
    fileSafetyEntries_ = std::move(entries);
    fileSafetyLoading_ = loading;
    if (!loading) {
        fileSafetyLoadedOnce_ = true;
    }
}

void SettingsView::SetDefenderScanResult(const std::wstring&, bool ok, const std::wstring& summary, bool scanning) {
    defenderScanning_ = scanning;
    defenderLastOk_ = ok;
    defenderScanStatus_ = summary;
}

void SettingsView::SetOnInspectFileSafety(std::function<void()> cb) {
    onInspectFileSafety_ = std::move(cb);
}

void SettingsView::SetOnCopySha256(std::function<void(const std::string& sha256Hex)> cb) {
    onCopySha256_ = std::move(cb);
}

void SettingsView::SetOnOpenVirusTotal(std::function<void(const std::string& sha256Hex)> cb) {
    onOpenVirusTotal_ = std::move(cb);
}

void SettingsView::SetOnScanDefenderFile(std::function<void(const std::wstring& filePath)> cb) {
    onScanDefenderFile_ = std::move(cb);
}

void SettingsView::OpenCustomColorDialog(int roleIdx) {
    static COLORREF s_customColors[16] = {
        RGB(0x09, 0x0B, 0x10), RGB(0x11, 0x15, 0x1D), RGB(0x3B, 0x82, 0xF6), RGB(0xF1, 0xF5, 0xF9),
        RGB(0x2B, 0x84, 0xE6), RGB(0x10, 0xB9, 0x81), RGB(0x7C, 0x3A, 0xED), RGB(0xEC, 0x48, 0x99),
        RGB(0x0E, 0xA5, 0xE9), RGB(0x25, 0x63, 0xEB), RGB(0xD9, 0x77, 0x06), RGB(0xE1, 0x1D, 0x48),
        RGB(0xF2, 0xF8, 0xFF), RGB(0xFF, 0xFF, 0xFF), RGB(0x16, 0x26, 0x3A), RGB(0x64, 0x74, 0x8B)
    };
    uint32_t cur = settings_.customAccentRgb & 0xFFFFFFu;
    if (roleIdx == 0) cur = settings_.customBgHex & 0xFFFFFFu;
    else if (roleIdx == 1) cur = settings_.customCardHex & 0xFFFFFFu;
    else if (roleIdx == 3) cur = settings_.customTextHex & 0xFFFFFFu;
    CHOOSECOLORW cc{};
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = ::GetActiveWindow();
    cc.lpCustColors = s_customColors;
    cc.rgbResult = RGB((cur >> 16) & 0xFFu, (cur >> 8) & 0xFFu, cur & 0xFFu);
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (::ChooseColorW(&cc)) {
        const uint32_t rgb =
            (static_cast<uint32_t>(GetRValue(cc.rgbResult)) << 16) |
            (static_cast<uint32_t>(GetGValue(cc.rgbResult)) << 8) |
            static_cast<uint32_t>(GetBValue(cc.rgbResult));
        settings_.themePresetId = static_cast<int>(Theme::ThemePresetId::Custom);
        if (roleIdx == 0) {
            settings_.customBgHex = rgb;
        } else if (roleIdx == 1) {
            settings_.customCardHex = rgb;
        } else if (roleIdx == 3) {
            settings_.customTextHex = rgb;
        } else {
            settings_.customAccentRgb = rgb;
        }
        Theme::SetFullCustomTheme(settings_.themePresetId, settings_.customBgHex,
                                  settings_.customCardHex, settings_.customAccentRgb,
                                  settings_.customTextHex, settings_.sparkleEnabled);
        if (onThemeChanged_) {
            onThemeChanged_(settings_.themePresetId, settings_.customAccentRgb, settings_.sparkleEnabled);
        } else if (onSettingsChanged_) {
            onSettingsChanged_(settings_);
        }
    }
}

void SettingsView::SetExpertMode(bool enabled) noexcept {
    expertMode_ = enabled;
}

void SettingsView::SetOnExpertModeChanged(std::function<void(bool)> cb) {
    onExpertModeChanged_ = std::move(cb);
}

void SettingsView::RebuildTelemetryStrings() {
    // 0. Hệ điều hành + Build
    std::wstring osBase = L"Windows";
    if (!hw_.windowsVersionLabel.empty()) {
        if (hw_.windowsVersionLabel == L"Win 11") {
            osBase = L"Windows 11";
        } else if (hw_.windowsVersionLabel == L"Win 10") {
            osBase = L"Windows 10";
        } else {
            osBase = hw_.windowsVersionLabel;
        }
    }
    if (!osBuildNumber_.empty()) {
        telemetryValues_[0] = osBase + L" (Build " + osBuildNumber_ + L")";
    } else {
        telemetryValues_[0] = osBase + L" (64-bit)";
    }

    // 1. CPU
    telemetryValues_[1] = !hw_.cpuName.empty() ? hw_.cpuName : L"Đang nhận diện...";

    // 2. GPU
    telemetryValues_[2] = !hw_.gpuName.empty() ? hw_.gpuName : L"Đang nhận diện...";

    // 3. Bộ nhớ RAM
    if (hw_.ramTotalGB > 0.1) {
        std::wstring ramStr = FormatOneDecimal(hw_.ramTotalGB) + L" GB";
        if (!hw_.ramChannelLabel.empty() && hw_.ramChannelLabel != L"Không rõ") {
            ramStr += L" (" + hw_.ramChannelLabel + L")";
        }
        telemetryValues_[3] = std::move(ramStr);
    } else {
        telemetryValues_[3] = L"Đang kiểm tra...";
    }

    // 4. Ổ đĩa C:
    if (drive_.valid && drive_.totalGB > 0.1) {
        telemetryValues_[4] = L"Còn trống " + FormatOneDecimal(drive_.freeGB) +
                              L" / " + FormatOneDecimal(drive_.totalGB) + L" GB";
    } else if (hw_.cDriveFreeGB > 0.1) {
        telemetryValues_[4] = L"Còn trống " + FormatOneDecimal(hw_.cDriveFreeGB) + L" GB";
    } else {
        telemetryValues_[4] = L"Đang kiểm tra...";
    }

    // 5. Bộ nhớ VSS
    telemetryValues_[5] = vssStorageSummary_.empty() ? L"Đang kiểm tra..." : vssStorageSummary_;
}

void SettingsView::RebuildFilter() {
    filteredIndices_.clear();
    filteredIndices_.reserve(restorePoints_.size());

    const std::wstring qLower = ToLowerVi(searchQuery_);
    for (size_t i = 0; i < restorePoints_.size(); ++i) {
        if (qLower.empty() ||
            lowerDescriptions_[i].find(qLower) != std::wstring::npos ||
            lowerTimes_[i].find(qLower) != std::wstring::npos) {
            filteredIndices_.push_back(i);
        }
    }

    if (hasLastBounds_) {
        const LayoutMetrics m = ComputeLayout(lastBounds_);
        scroll_.SetMaxScroll(m.maxScroll);
    }
}

void SettingsView::ToggleSettingAt(int index) {
    if (index < 0 || index >= kSettingCount) {
        return;
    }
    if (index == 7) {
        expertMode_ = !expertMode_;
        if (onExpertModeChanged_) {
            onExpertModeChanged_(expertMode_);
        }
        return;
    }
    const bool nextVal = !GetSettingField(settings_, index);
    SetSettingField(settings_, index, nextVal);
    if (onSettingsChanged_) {
        onSettingsChanged_(settings_);
    }
}

void SettingsView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (!ui.rt || !ui.factory) {
        return;
    }
    if (cachedRt_ != ui.rt) {
        SafeRelease(brCardBg_);
        SafeRelease(brIceBtn_);
        SafeRelease(brIceBtnHover_);
        SafeRelease(brPrimaryCyan_);
        SafeRelease(brPrimaryCyanHover_);
        SafeRelease(brBottomFade_);
        SafeRelease(brLogBottomFade_);
        cachedRt_ = ui.rt;
    }

    if (!roundStrokeStyle_) {
        const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND);
        ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStrokeStyle_);
    }
    if (!refreshGeo_) {
        refreshGeo_ = BuildRefreshArrowGeometry(ui.factory);
    }
    if (!tagGeo_) {
        tagGeo_ = BuildMiniTagGeometry(ui.factory);
    }
    for (int i = 0; i < kSettingCount; ++i) {
        if (!settingIconGeos_[static_cast<size_t>(i)]) {
            settingIconGeos_[static_cast<size_t>(i)] = BuildSettingIconGeometry(ui.factory, i);
        }
    }

    if (!brCardBg_) {
        brCardBg_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PRO_CARD_TOP, Theme::TURBO_PRO_CARD_BOT);
    }
    if (!brIceBtn_) {
        brIceBtn_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_TOP, Theme::TURBO_PURGE_ICE_BOT);
    }
    if (!brIceBtnHover_) {
        brIceBtnHover_ = CreateVerticalLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_HOVER_TOP, Theme::TURBO_PURGE_ICE_HOVER_BOT);
    }
    if (!brPrimaryCyan_) {
        brPrimaryCyan_ = CreateHorizontalLinearBrush(ui.rt, Theme::ACCENT_PRIMARY, Theme::PRIMARY_BTN_END_CYAN);
    }
    if (!brPrimaryCyanHover_) {
        brPrimaryCyanHover_ = CreateHorizontalLinearBrush(ui.rt, Theme::ACCENT_HOVER, Theme::PRIMARY_BTN_END_CYAN);
    }
    if (!brBottomFade_) {
        brBottomFade_ = CreateVerticalLinearBrush(
            ui.rt,
            Theme::WithAlpha(Theme::BG_CARD, 0.0f),
            Theme::WithAlpha(Theme::BG_CARD, 0.94f));
    }
    if (!brLogBottomFade_) {
        brLogBottomFade_ = CreateVerticalLinearBrush(
            ui.rt,
            Theme::WithAlpha(Theme::LOG_BG, 0.0f),
            Theme::WithAlpha(Theme::LOG_BG, 0.94f));
    }

    if (ui.dw) {
        if (!fontTitle18Bold_) {
            fontTitle18Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 18.0f);
        }
        if (!fontModalTitle16Bold_) {
            fontModalTitle16Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 16.0f);
        }
        if (!fontCardHeader15Bold_) {
            fontCardHeader15Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 15.0f);
        }
        if (!fontSection135Semi_) {
            fontSection135Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.5f);
        }
        if (!fontRow13Semi_) {
            fontRow13Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f);
        }
        if (!fontCardTitle125Semi_) {
            fontCardTitle125Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.5f);
        }
        if (!fontBtn12Semi_) {
            fontBtn12Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.0f);
        }
        if (!fontTblHeader115Semi_) {
            fontTblHeader115Semi_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.5f);
        }
        if (!fontBadge11Bold_) {
            fontBadge11Bold_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_BOLD, 11.0f);
        }
        if (!fontCardSub105_) {
            fontCardSub105_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_REGULAR, 10.5f);
        }
        if (!fontLogMono115_) {
            fontLogMono115_ = CreateFormat(ui.dw, DWRITE_FONT_WEIGHT_REGULAR, 11.5f, L"Consolas");
        }
    }
}

void SettingsView::ReleaseCachedResources() noexcept {
    cachedRt_ = nullptr;
    SafeRelease(roundStrokeStyle_);
    SafeRelease(refreshGeo_);
    SafeRelease(tagGeo_);
    for (auto*& g : settingIconGeos_) {
        SafeRelease(g);
    }
    SafeRelease(brCardBg_);
    SafeRelease(brIceBtn_);
    SafeRelease(brIceBtnHover_);
    SafeRelease(brPrimaryCyan_);
    SafeRelease(brPrimaryCyanHover_);
    SafeRelease(brBottomFade_);
    SafeRelease(brLogBottomFade_);
    SafeRelease(fontTitle18Bold_);
    SafeRelease(fontModalTitle16Bold_);
    SafeRelease(fontCardHeader15Bold_);
    SafeRelease(fontSection135Semi_);
    SafeRelease(fontRow13Semi_);
    SafeRelease(fontCardTitle125Semi_);
    SafeRelease(fontBtn12Semi_);
    SafeRelease(fontTblHeader115Semi_);
    SafeRelease(fontBadge11Bold_);
    SafeRelease(fontCardSub105_);
    SafeRelease(fontLogMono115_);
}

SettingsView::LayoutMetrics SettingsView::ComputeLayout(const D2D1_RECT_F& bounds) const noexcept {
    LayoutMetrics m{};

    const float extraPadX = (bounds.left < kMarginX) ? (kMarginX - bounds.left) : 0.0f;
    const float x0 = bounds.left + extraPadX;
    const float x1 = (std::max)(x0 + 600.0f, bounds.right - extraPadX);
    const float innerW = x1 - x0;
    const float bodyTop = bounds.top;
    const float bodyBottom = (std::max)(bodyTop + 340.0f, bounds.bottom - kViewportBottomMargin);

    // Full-width unified Settings card (duplicate right-side Tạo khôi phục panel removed — RepairView owns VSS!)
    m.leftCard = D2D1::RectF(x0, bodyTop, x1, bodyBottom);

    const float lPadX = 22.0f;
    const float lix0 = m.leftCard.left + lPadX;
    const float lix1 = m.leftCard.right - lPadX;
    const float lInnerW = (std::max)(420.0f, lix1 - lix0);

    // Top 5-Segment Switcher centered cleanly across the full-width card
    m.segWrapRect = D2D1::RectF(m.leftCard.left + 18.0f, m.leftCard.top + 14.0f,
                                m.leftCard.right - 18.0f, m.leftCard.top + 54.0f);
    {
        const float segPad = 3.0f;
        const float segGap = 4.0f;
        const float availW = (std::max)(360.0f, (m.segWrapRect.right - m.segWrapRect.left) - 2.0f * segPad - static_cast<float>(kLeftSubTabCount - 1) * segGap);
        constexpr std::array<float, 7> kWeights = {0.12f, 0.19f, 0.17f, 0.11f, 0.13f, 0.14f, 0.14f};
        const float stTop = m.segWrapRect.top + segPad;
        const float stBot = m.segWrapRect.bottom - segPad;
        float cx = m.segWrapRect.left + segPad;
        float usedW = 0.0f;
        for (int i = 0; i < kLeftSubTabCount; ++i) {
            const float wi = (i == kLeftSubTabCount - 1) ? (availW - usedW) : std::round(availW * kWeights[static_cast<size_t>(i)]);
            m.subTabRects[static_cast<size_t>(i)] = D2D1::RectF(cx, stTop, cx + wi, stBot);
            cx += wi + segGap;
            usedW += wi;
        }
    }
    m.leftHeaderDividerY = m.segWrapRect.bottom + 10.0f;

    // Sub-tab 0: Ứng dụng — clean balanced 2-column × 5-row grid (kSettingCount = 10, fits safely above BottomDock)
    {
        m.shortcutStripRect = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);

        const float areaTop = m.leftHeaderDividerY + 12.0f;
        const float areaBot = m.leftCard.bottom - 14.0f;
        const float availH = (std::max)(260.0f, areaBot - areaTop);
        constexpr float kGridGapX = 14.0f;
        constexpr float kGridGapY = 10.0f;
        constexpr int kRows = (kSettingCount + 1) / 2; // 5 rows for 10 settings
        const float colW = (lInnerW - kGridGapX) * 0.5f;
        const float rowH = (std::clamp)(
            std::floor((availH - static_cast<float>(kRows - 1) * kGridGapY) / static_cast<float>(kRows)),
            50.0f, 70.0f);
        const float totalGridH = rowH * static_cast<float>(kRows) + static_cast<float>(kRows - 1) * kGridGapY;
        const float startY = areaTop + (std::max)(0.0f, (availH - totalGridH) * 0.5f);

        constexpr float kPillW = 44.0f;
        constexpr float kPillH = 24.0f;
        for (int i = 0; i < kSettingCount; ++i) {
            const int col = i % 2;
            const int row = i / 2;
            const float cl = lix0 + static_cast<float>(col) * (colW + kGridGapX);
            const float ct = startY + static_cast<float>(row) * (rowH + kGridGapY);
            const float cr = cl + colW;
            const float cb = ct + rowH;
            m.settingCards[static_cast<size_t>(i)] = D2D1::RectF(cl, ct, cr, cb);
            const float cy = (ct + cb) * 0.5f;
            m.settingBadges[static_cast<size_t>(i)] = D2D1::RectF(
                cr - 16.0f - kPillW,
                cy - kPillH * 0.5f,
                cr - 16.0f,
                cy + kPillH * 0.5f);
        }
    }

    // Sub-tab 1: Giao diện & Màu sắc — 4+4 Full Theme Cards + 4-Color Custom Card + Sparkle Card
    {
        const float tTop = m.leftHeaderDividerY + 14.0f;
        const float cardGap = 12.0f;
        const float gridTop = tTop + 26.0f;
        const float cardH = 82.0f;
        const float colW = (lInnerW - 3.0f * cardGap) / 4.0f;
        for (int i = 0; i < kThemePresetCount; ++i) {
            const int row = i / 4;
            const int col = i % 4;
            const float pl = lix0 + static_cast<float>(col) * (colW + cardGap);
            const float pt = gridTop + static_cast<float>(row) * (cardH + cardGap);
            m.themePresetCards[static_cast<size_t>(i)] = D2D1::RectF(pl, pt, pl + colW, pt + cardH);
        }
        const float row2Y = gridTop + cardH + cardGap;

        // Custom 4-color card area
        const float customCardTop = row2Y + cardH + 14.0f;
        const float customCardH = 124.0f;
        m.themePreviewCard = D2D1::RectF(lix0, customCardTop, lix1, customCardTop + customCardH);

        const float roleGap = 8.0f;
        const float autoBtnW = 132.0f;
        const float roleAreaW = (lix1 - lix0) - 32.0f - autoBtnW - 10.0f;
        const float roleW = (roleAreaW - roleGap * static_cast<float>(kCustomRoleCount - 1)) / static_cast<float>(kCustomRoleCount);
        const float roleY = customCardTop + 40.0f;
        for (int i = 0; i < kCustomRoleCount; ++i) {
            const float rl = lix0 + 16.0f + static_cast<float>(i) * (roleW + roleGap);
            m.themeCustomRoleBtns[static_cast<size_t>(i)] = D2D1::RectF(rl, roleY, rl + roleW, roleY + 32.0f);
        }
        m.btnThemeAutoContrast = D2D1::RectF(lix1 - 16.0f - autoBtnW, roleY, lix1 - 16.0f, roleY + 32.0f);

        const float swatchSz = 26.0f;
        const float swatchGap = 8.0f;
        const float swatchY = customCardTop + 84.0f;
        for (int i = 0; i < kCustomSwatchCount; ++i) {
            const float sl = lix0 + 16.0f + static_cast<float>(i) * (swatchSz + swatchGap);
            m.themeCustomSwatches[static_cast<size_t>(i)] = D2D1::RectF(sl, swatchY, sl + swatchSz, swatchY + swatchSz);
        }
        m.btnThemeColorPicker = D2D1::RectF(lix1 - 168.0f, swatchY - 3.0f, lix1 - 16.0f, swatchY + 29.0f);

        // Ambient effects selector card (5 modes + Nhẹ/Vừa + live preview)
        const float sparkTop = m.themePreviewCard.bottom + 14.0f;
        const float sparkH = 108.0f;
        m.themeSparkleCard = D2D1::RectF(lix0, sparkTop, lix1, sparkTop + sparkH);
        const float btnY = sparkTop + 56.0f;
        const float btnH = 34.0f;
        const float btnGap = 8.0f;
        const float rightAreaW = 148.0f;
        const float effectsAreaW = (std::max)(260.0f, (lix1 - lix0) - 32.0f - rightAreaW - 14.0f);
        const float ebW = (effectsAreaW - btnGap * static_cast<float>(kAmbientEffectCount - 1)) / static_cast<float>(kAmbientEffectCount);
        for (int i = 0; i < kAmbientEffectCount; ++i) {
            const float ex = lix0 + 16.0f + static_cast<float>(i) * (ebW + btnGap);
            m.ambientEffectBtns[static_cast<size_t>(i)] = D2D1::RectF(ex, btnY, ex + ebW, btnY + btnH);
        }
        const float intStart = lix1 - 16.0f - rightAreaW;
        const float intW = (rightAreaW - 6.0f) * 0.5f;
        m.ambientIntensityBtns[0] = D2D1::RectF(intStart, btnY, intStart + intW, btnY + btnH);
        m.ambientIntensityBtns[1] = D2D1::RectF(intStart + intW + 6.0f, btnY, intStart + rightAreaW, btnY + btnH);
        m.themeSparkleBadge = D2D1::RectF(lix1 - 110.0f, sparkTop + 14.0f, lix1 - 16.0f, sparkTop + 44.0f);
    }

    // Sub-tab 5: Gói & Key (Miễn phí | Pro | Premium + SORA-XXXX-XXXX-XXXX input)
    {
        const float licTop = m.leftHeaderDividerY + 18.0f;
        const float tierGap = 14.0f;
        const float tierW = (lInnerW - 2.0f * tierGap) / 3.0f;
        const float tierH = 196.0f;
        for (int i = 0; i < 3; ++i) {
            const float tx = lix0 + static_cast<float>(i) * (tierW + tierGap);
            m.licenseTierCards[static_cast<size_t>(i)] = D2D1::RectF(tx, licTop, tx + tierW, licTop + tierH);
        }
        const float cardTop = licTop + tierH + 18.0f;
        const float cardH = 154.0f;
        m.licenseCard = D2D1::RectF(lix0, cardTop, lix1, cardTop + cardH);
        const float rowY = cardTop + 58.0f;
        const float rowH = 42.0f;
        const float actW = 152.0f;
        const float pasteW = 86.0f;
        m.btnLicenseActivate = D2D1::RectF(lix1 - 18.0f - actW, rowY, lix1 - 18.0f, rowY + rowH);
        m.btnLicensePaste = D2D1::RectF(m.btnLicenseActivate.left - 10.0f - pasteW, rowY, m.btnLicenseActivate.left - 10.0f, rowY + rowH);
        m.licenseInputRect = D2D1::RectF(lix0 + 18.0f, rowY, m.btnLicensePaste.left - 10.0f, rowY + rowH);
    }

    // Sub-tab 2: Hồ sơ & Hệ thống — balanced 2-column layout
    {
        const float areaTop = m.leftHeaderDividerY + 14.0f;
        const float areaBot = m.leftCard.bottom - 16.0f;
        constexpr float kTwoColGap = 20.0f;
        const float colW = (lInnerW - kTwoColGap) * 0.5f;
        const float c0L = lix0;
        const float c0R = c0L + colW;
        const float c1L = c0R + kTwoColGap;
        const float c1R = lix1;

        // Left sub-col: Account + Profile
        const float accH = 112.0f;
        m.accountBoxRect = D2D1::RectF(c0L, areaTop, c0R, areaTop + accH);
        {
            const float aBtnGap = 10.0f;
            const float aInnerW = (c0R - c0L) - 28.0f - aBtnGap;
            const float wLegal = std::round(aInnerW * 0.58f);
            const float aBtnBot = m.accountBoxRect.bottom - 14.0f;
            const float aBtnTop = aBtnBot - 34.0f;
            m.btnOpenLegal = D2D1::RectF(c0L + 14.0f, aBtnTop, c0L + 14.0f + wLegal, aBtnBot);
            m.btnSignOut = D2D1::RectF(m.btnOpenLegal.right + aBtnGap, aBtnTop, c0R - 14.0f, aBtnBot);
        }

        const float pTop = m.accountBoxRect.bottom + 14.0f;
        const float pBot = pTop + 104.0f;
        m.profileBoxRect = D2D1::RectF(c0L, pTop, c0R, pBot);
        {
            const float pBtnGap = 10.0f;
            const float pBtnW = ((c0R - c0L) - 28.0f - pBtnGap) * 0.5f;
            const float pBtnBot = pBot - 14.0f;
            const float pBtnTop = pBtnBot - 34.0f;
            m.btnExportProfile = D2D1::RectF(c0L + 14.0f, pBtnTop, c0L + 14.0f + pBtnW, pBtnBot);
            m.btnImportProfile = D2D1::RectF(m.btnExportProfile.right + pBtnGap, pBtnTop, c0R - 14.0f, pBtnBot);
        }

        // Right sub-col: Hardware/VSS telemetry + Allocate VSS 10%
        m.infoHeadingY = areaTop;
        const float rowsTop = m.infoHeadingY + 28.0f;
        const float allocBot = pBot;
        const float allocTop = allocBot - 34.0f;
        m.btnAllocateVss10 = D2D1::RectF(c1L, allocTop, c1R, allocBot);
        const float availRowsH = (std::max)(120.0f, allocTop - 10.0f - rowsTop);
        const float rowStep = (std::clamp)(availRowsH / static_cast<float>(kTelemetryCount), 24.0f, 34.0f);
        for (int i = 0; i < kTelemetryCount; ++i) {
            const float rt = rowsTop + static_cast<float>(i) * rowStep;
            m.infoRows[static_cast<size_t>(i)] = D2D1::RectF(c1L, rt, c1R, rt + rowStep);
        }

        // Bottom full-width quick action strip
        const float qBtnH = 38.0f;
        const float qBtnBot = areaBot;
        const float qBtnTop = qBtnBot - qBtnH;
        const float qGap = 12.0f;
        const float qAvailW = lInnerW - 2.0f * qGap;
        const float wClean = std::round(qAvailW * 0.34f);
        const float wConfig = std::round(qAvailW * 0.32f);
        const float wReset = qAvailW - wClean - wConfig;

        m.btnQuickClean = D2D1::RectF(lix0, qBtnTop, lix0 + wClean, qBtnBot);
        m.btnOpenConfig = D2D1::RectF(m.btnQuickClean.right + qGap, qBtnTop,
                                      m.btnQuickClean.right + qGap + wConfig, qBtnBot);
        m.btnRestoreDefaults = D2D1::RectF(m.btnOpenConfig.right + qGap, qBtnTop,
                                           m.btnOpenConfig.right + qGap + wReset, qBtnBot);
        m.toolsDividerY = qBtnTop - 14.0f;
    }

    // Sub-tab 3: Nhật ký & Chẩn đoán (full width)
    {
        m.logHeaderRect = D2D1::RectF(lix0, m.leftHeaderDividerY + 12.0f, lix1, m.leftHeaderDividerY + 36.0f);

        const float lbH = 36.0f;
        const float lbBot = m.leftCard.bottom - 16.0f;
        const float lbTop = lbBot - lbH;
        const float lbGap = 10.0f;
        const float lbAvailW = (std::max)(300.0f, lInnerW - 2.0f * lbGap);
        const float wRef = std::round(lbAvailW * 0.28f);
        const float wOpen = std::round(lbAvailW * 0.34f);
        const float wClr = lbAvailW - wRef - wOpen;

        m.btnRefreshLogs = D2D1::RectF(lix0, lbTop, lix0 + wRef, lbBot);
        m.btnOpenLogsFolder = D2D1::RectF(m.btnRefreshLogs.right + lbGap, lbTop,
                                          m.btnRefreshLogs.right + lbGap + wOpen, lbBot);
        m.btnClearLogsAndCache = D2D1::RectF(m.btnOpenLogsFolder.right + lbGap, lbTop,
                                             m.btnOpenLogsFolder.right + lbGap + wClr, lbBot);

        m.logBoxFrame = D2D1::RectF(lix0, m.logHeaderRect.bottom + 10.0f, lix1, lbTop - 12.0f);
        m.logViewport = D2D1::RectF(m.logBoxFrame.left + 10.0f, m.logBoxFrame.top + 8.0f,
                                    m.logBoxFrame.right - kScrollbarLaneW - 4.0f, m.logBoxFrame.bottom - 8.0f);

        const float vpH = (std::max)(1.0f, m.logViewport.bottom - m.logViewport.top);
        m.logContentHeight = static_cast<float>(logLines_.size()) * kLogLineH;
        m.logMaxScroll = (std::max)(0.0f, m.logContentHeight - vpH);

        m.logScrollTrack = D2D1::RectF(
            m.logBoxFrame.right - kScrollbarLaneW,
            m.logBoxFrame.top + 6.0f,
            m.logBoxFrame.right - 3.0f,
            m.logBoxFrame.bottom - 6.0f);
        if (m.logMaxScroll > 0.5f) {
            const float trackH = (std::max)(16.0f, m.logScrollTrack.bottom - m.logScrollTrack.top);
            const float visRatio = (std::clamp)(vpH / (std::max)(vpH, m.logContentHeight), 0.14f, 1.0f);
            const float thumbH = (std::max)(26.0f, trackH * visRatio);
            const float ratio = (std::clamp)(logScroll_.CurrentY() / m.logMaxScroll, 0.0f, 1.0f);
            const float thumbTop = m.logScrollTrack.top + (trackH - thumbH) * ratio;
            m.logScrollThumb = D2D1::RectF(m.logScrollTrack.left, thumbTop, m.logScrollTrack.right, thumbTop + thumbH);
        }
    }

    // Sub-tab 4: Cập nhật ứng dụng — balanced 2-column layout
    {
        const float uTop = m.leftHeaderDividerY + 18.0f;
        constexpr float kTwoColGap = 18.0f;
        const float colW = (lInnerW - kTwoColGap) * 0.5f;
        const float c0L = lix0;
        const float c0R = c0L + colW;
        const float c1L = c0R + kTwoColGap;
        const float c1R = lix1;

        m.updateHeroCard = D2D1::RectF(c0L, uTop, c0R, uTop + 178.0f);
        m.btnCheckUpdatesNow = D2D1::RectF(c0L, m.updateHeroCard.bottom + 12.0f, c0R, m.updateHeroCard.bottom + 54.0f);

        m.updateAutoToggleCard = D2D1::RectF(c1L, uTop, c1R, uTop + 72.0f);
        const float togCy = (m.updateAutoToggleCard.top + m.updateAutoToggleCard.bottom) * 0.5f;
        m.updateAutoToggleBadge = D2D1::RectF(
            c1R - 14.0f - kBadgeW,
            togCy - kBadgeH * 0.5f,
            c1R - 14.0f,
            togCy + kBadgeH * 0.5f);
        m.updateInfoCard = D2D1::RectF(c1L, m.updateAutoToggleCard.bottom + 12.0f, c1R, m.btnCheckUpdatesNow.bottom);
    }

    // Sub-tab 6: BugFixed • An toàn tệp — clean 2-column layout above BottomDock
    {
        const float bTop = m.leftHeaderDividerY + 14.0f;
        const float bBot = m.leftCard.bottom - 14.0f;
        constexpr float kTwoColGap = 16.0f;
        const float colW = (lInnerW - kTwoColGap) * 0.5f;
        const float c0L = lix0;
        const float c0R = c0L + colW;
        const float c1L = c0R + kTwoColGap;
        const float c1R = lix1;

        m.bugFixedHeaderRect = D2D1::RectF(c0L, bTop, c0R, bTop + 30.0f);
        m.btnBugFixedRefresh = D2D1::RectF(c0R - 92.0f, bTop + 1.0f, c0R, bTop + 29.0f);

        const float cardTop0 = m.bugFixedHeaderRect.bottom + 10.0f;
        const float cardGap = 12.0f;
        const float maxCardH = (std::clamp)(std::floor((bBot - cardTop0 - cardGap) * 0.5f), 146.0f, 198.0f);
        for (int i = 0; i < 2; ++i) {
            const float ct = cardTop0 + static_cast<float>(i) * (maxCardH + cardGap);
            const D2D1_RECT_F cr = D2D1::RectF(c0L, ct, c0R, ct + maxCardH);
            m.bugFixedCards[static_cast<size_t>(i)] = cr;
            const float btnH = 28.0f;
            const float btnBot = cr.bottom - 12.0f;
            const float btnTop = btnBot - btnH;
            const float btnGap = 8.0f;
            const float cardInnerW = (cr.right - cr.left) - 24.0f;
            const float wCopy = std::round(cardInnerW * 0.34f);
            const float wVt = std::round(cardInnerW * 0.32f);
            const float bx0 = cr.left + 12.0f;
            m.bugFixedCopyBtns[static_cast<size_t>(i)] = D2D1::RectF(bx0, btnTop, bx0 + wCopy, btnBot);
            m.bugFixedVtBtns[static_cast<size_t>(i)] = D2D1::RectF(bx0 + wCopy + btnGap, btnTop, bx0 + wCopy + btnGap + wVt, btnBot);
            m.bugFixedScanBtns[static_cast<size_t>(i)] = D2D1::RectF(
                m.bugFixedVtBtns[static_cast<size_t>(i)].right + btnGap, btnTop, cr.right - 12.0f, btnBot);
        }

        const float discH = (std::min)(184.0f, (bBot - bTop) * 0.48f);
        m.bugFixedDisclaimerCard = D2D1::RectF(c1L, bTop, c1R, bTop + discH);
        m.btnBugFixedOpenLegal = D2D1::RectF(c1L + 14.0f, m.bugFixedDisclaimerCard.bottom - 40.0f,
                                             c1L + 188.0f, m.bugFixedDisclaimerCard.bottom - 12.0f);
        const float statusH = 44.0f;
        m.bugFixedScanStatusRect = D2D1::RectF(c1L, bBot - statusH, c1R, bBot);
        m.bugFixedChangelogCard = D2D1::RectF(c1L, m.bugFixedDisclaimerCard.bottom + 12.0f,
                                              c1R, m.bugFixedScanStatusRect.top - 10.0f);
    }

    // Right VSS panel intentionally removed — zero unused layout rect
    m.vssCard = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    m.maxScroll = 0.0f;
    m.contentHeight = 0.0f;

    // 3. Centered Modal geometry (centered dynamically in bounds & clamped safely for smaller screens)
    const float mcx = (bounds.left + bounds.right) * 0.5f;
    const float mcy = (bodyTop + bodyBottom) * 0.5f;
    float modalW = 446.0f;
    float modalH = 216.0f;
    float confirmBtnW = 148.0f;
    float cancelBtnW = 94.0f;

    if (activeModal_ == ActiveModal::CreateRestore) {
        modalW = 472.0f;
        modalH = 246.0f;
        confirmBtnW = 166.0f;
        cancelBtnW = 88.0f;
    } else if (activeModal_ == ActiveModal::ConfirmRestore) {
        modalW = 472.0f;
        modalH = 266.0f;
        confirmBtnW = 196.0f;
        cancelBtnW = 88.0f;
    } else if (activeModal_ == ActiveModal::VssOrphanInfo) {
        modalW = 486.0f;
        modalH = 276.0f;
        confirmBtnW = 166.0f;
        cancelBtnW = 88.0f;
    }

    modalW = (std::min)(modalW, (std::max)(320.0f, innerW - 40.0f));
    modalH = (std::min)(modalH, (std::max)(190.0f, (bodyBottom - bodyTop) - 24.0f));

    m.modalRect = D2D1::RectF(mcx - modalW * 0.5f, mcy - modalH * 0.5f,
                              mcx + modalW * 0.5f, mcy + modalH * 0.5f);
    m.modalInputRect = D2D1::RectF(m.modalRect.left + 22.0f, m.modalRect.top + 96.0f,
                                   m.modalRect.right - 22.0f, m.modalRect.top + 136.0f);

    const float mBtnH = 36.0f;
    const float mBtnBot = m.modalRect.bottom - 20.0f;
    const float mBtnTop = mBtnBot - mBtnH;
    m.modalConfirmRect = D2D1::RectF(m.modalRect.right - 22.0f - confirmBtnW, mBtnTop,
                                     m.modalRect.right - 22.0f, mBtnBot);
    m.modalCancelRect = D2D1::RectF(m.modalConfirmRect.left - 10.0f - cancelBtnW, mBtnTop,
                                    m.modalConfirmRect.left - 10.0f, mBtnBot);

    return m;
}

D2D1_RECT_F SettingsView::ComputeTableRowRect(const LayoutMetrics& m, size_t visiblePos) const noexcept {
    const float top = m.tableBodyViewport.top + static_cast<float>(visiblePos) * kTableRowH - scroll_.CurrentY();
    return D2D1::RectF(m.tableBodyViewport.left, top, m.tableBodyViewport.right, top + kTableRowH);
}

D2D1_RECT_F SettingsView::ComputeRowCheckboxRect(const LayoutMetrics& m, const D2D1_RECT_F& rowRect) const noexcept {
    const float cx = (m.selectAllCheck.left + m.selectAllCheck.right) * 0.5f;
    const float cy = (rowRect.top + rowRect.bottom) * 0.5f;
    return D2D1::RectF(cx - kCheckboxSize * 0.5f, cy - kCheckboxSize * 0.5f,
                       cx + kCheckboxSize * 0.5f, cy + kCheckboxSize * 0.5f);
}

D2D1_RECT_F SettingsView::ComputeRowRestoreBtnRect(const LayoutMetrics& m, const D2D1_RECT_F& rowRect) const noexcept {
    constexpr float kBtnW = 82.0f;
    constexpr float kBtnH = 28.0f;
    const float cx = m.colActionX + m.colActionW * 0.5f;
    const float cy = (rowRect.top + rowRect.bottom) * 0.5f;
    return D2D1::RectF(cx - kBtnW * 0.5f, cy - kBtnH * 0.5f, cx + kBtnW * 0.5f, cy + kBtnH * 0.5f);
}

SettingsView::HitResult SettingsView::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (activeModal_ != ActiveModal::None) {
        if (activeModal_ == ActiveModal::CreateRestore && draw::PointInRect(x, y, m.modalInputRect)) {
            return {HitKind::ModalInput, 0};
        }
        if (draw::PointInRect(x, y, m.modalConfirmRect)) {
            const bool canSubmit = (activeModal_ != ActiveModal::CreateRestore) ||
                                   (!creatingPoint_ && !TrimSpaces(createNameInput_).empty());
            if (canSubmit) {
                return {HitKind::ModalConfirm, 0};
            }
            return {};
        }
        if (draw::PointInRect(x, y, m.modalCancelRect)) {
            return {HitKind::ModalCancel, 0};
        }
        if (!draw::PointInRect(x, y, m.modalRect)) {
            return {HitKind::ModalBackdrop, 0};
        }
        return {};
    }

    // Left Sub-Tabs
    for (int i = 0; i < kLeftSubTabCount; ++i) {
        if (draw::PointInRect(x, y, m.subTabRects[static_cast<size_t>(i)])) {
            return {HitKind::LeftSubTab, i};
        }
    }

    // Active Sub-Tab controls (right VSS panel removed — RepairView owns restore points)
    if (leftSubTab_ == 0) {
        for (int i = 0; i < kSettingCount; ++i) {
            if (draw::PointInRect(x, y, m.settingCards[static_cast<size_t>(i)])) {
                return {HitKind::SettingRow, i};
            }
        }
    } else if (leftSubTab_ == 1) {
        for (int i = 0; i < kThemePresetCount; ++i) {
            if (draw::PointInRect(x, y, m.themePresetCards[static_cast<size_t>(i)])) {
                return {HitKind::ThemePresetCard, i};
            }
        }
        for (int i = 0; i < kCustomRoleCount; ++i) {
            if (draw::PointInRect(x, y, m.themeCustomRoleBtns[static_cast<size_t>(i)])) {
                return {HitKind::ThemeCustomRoleBtn, i};
            }
        }
        if (draw::PointInRect(x, y, m.btnThemeAutoContrast)) {
            return {HitKind::BtnThemeAutoContrast, 0};
        }
        for (int i = 0; i < kCustomSwatchCount; ++i) {
            if (draw::PointInRect(x, y, m.themeCustomSwatches[static_cast<size_t>(i)])) {
                return {HitKind::ThemeCustomSwatch, i};
            }
        }
        if (draw::PointInRect(x, y, m.btnThemeColorPicker)) {
            return {HitKind::BtnThemeColorPicker, 0};
        }
        for (int i = 0; i < kAmbientEffectCount; ++i) {
            if (draw::PointInRect(x, y, m.ambientEffectBtns[static_cast<size_t>(i)])) {
                return {HitKind::ThemeAmbientBtn, i};
            }
        }
        for (int i = 0; i < 2; ++i) {
            if (draw::PointInRect(x, y, m.ambientIntensityBtns[static_cast<size_t>(i)])) {
                return {HitKind::ThemeAmbientIntensity, i};
            }
        }
    } else if (leftSubTab_ == 5) {
        if (draw::PointInRect(x, y, m.licenseInputRect)) {
            return {HitKind::LicenseKeyInput, 0};
        }
        if (draw::PointInRect(x, y, m.btnLicensePaste)) {
            return {HitKind::BtnLicensePaste, 0};
        }
        if (draw::PointInRect(x, y, m.btnLicenseActivate)) {
            return {HitKind::BtnLicenseActivate, 0};
        }
    } else if (leftSubTab_ == 2) {
        if (draw::PointInRect(x, y, m.btnOpenLegal)) {
            return {HitKind::BtnOpenLegal, 0};
        }
        if (draw::PointInRect(x, y, m.btnSignOut)) {
            return {HitKind::BtnSignOut, 0};
        }
        if (!profileBusy_ && draw::PointInRect(x, y, m.btnExportProfile)) {
            return {HitKind::BtnExportProfile, 0};
        }
        if (!profileBusy_ && draw::PointInRect(x, y, m.btnImportProfile)) {
            return {HitKind::BtnImportProfile, 0};
        }
        if (!repairingVss_ && !creatingPoint_ && !deletingPoints_ && draw::PointInRect(x, y, m.btnAllocateVss10)) {
            return {HitKind::BtnAllocateVss10, 0};
        }
        if (!cleaningTemp_ && draw::PointInRect(x, y, m.btnQuickClean)) {
            return {HitKind::BtnQuickClean, 0};
        }
        if (draw::PointInRect(x, y, m.btnOpenConfig)) {
            return {HitKind::BtnOpenConfig, 0};
        }
        if (draw::PointInRect(x, y, m.btnRestoreDefaults)) {
            return {HitKind::BtnRestoreDefaults, 0};
        }
    } else if (leftSubTab_ == 3) {
        if (m.logMaxScroll > 0.5f) {
            const D2D1_RECT_F thumbHit = D2D1::RectF(
                m.logScrollThumb.left - 4.0f, m.logScrollThumb.top,
                m.logScrollThumb.right + 3.0f, m.logScrollThumb.bottom);
            if (draw::PointInRect(x, y, thumbHit)) {
                return {HitKind::LogScrollbarThumb, 0};
            }
            const D2D1_RECT_F trackHit = D2D1::RectF(
                m.logScrollTrack.left - 4.0f, m.logScrollTrack.top,
                m.logScrollTrack.right + 3.0f, m.logScrollTrack.bottom);
            if (draw::PointInRect(x, y, trackHit)) {
                return {HitKind::LogScrollbarTrack, 0};
            }
        }
        if (draw::PointInRect(x, y, m.btnRefreshLogs)) {
            return {HitKind::BtnRefreshLogs, 0};
        }
        if (draw::PointInRect(x, y, m.btnOpenLogsFolder)) {
            return {HitKind::BtnOpenLogsFolder, 0};
        }
        if (draw::PointInRect(x, y, m.btnClearLogsAndCache)) {
            return {HitKind::BtnClearLogsAndCache, 0};
        }
    } else if (leftSubTab_ == 4) {
        if (draw::PointInRect(x, y, m.updateAutoToggleCard)) {
            return {HitKind::UpdateAutoToggle, 0};
        }
        if (!updateChecking_ && draw::PointInRect(x, y, m.btnCheckUpdatesNow)) {
            return {HitKind::BtnCheckUpdatesNow, 0};
        }
    } else if (leftSubTab_ == 6) {
        const bool safetyBusy = fileSafetyLoading_ || defenderScanning_;
        if (!safetyBusy && draw::PointInRect(x, y, m.btnBugFixedRefresh)) {
            return {HitKind::BtnBugFixedRefresh, 0};
        }
        if (draw::PointInRect(x, y, m.btnBugFixedOpenLegal)) {
            return {HitKind::BtnBugFixedOpenLegal, 0};
        }
        const size_t n = (std::min)(fileSafetyEntries_.size(), size_t{2});
        for (size_t i = 0; i < n; ++i) {
            const auto& e = fileSafetyEntries_[i];
            if (!e.exists) continue;
            if (!e.sha256Hex.empty() && draw::PointInRect(x, y, m.bugFixedCopyBtns[i])) {
                return {HitKind::BtnBugFixedCopySha, static_cast<int>(i)};
            }
            if (!e.sha256Hex.empty() && draw::PointInRect(x, y, m.bugFixedVtBtns[i])) {
                return {HitKind::BtnBugFixedVirusTotal, static_cast<int>(i)};
            }
            if (!safetyBusy && draw::PointInRect(x, y, m.bugFixedScanBtns[i])) {
                return {HitKind::BtnBugFixedDefenderScan, static_cast<int>(i)};
            }
        }
    }

    return {};
}

void SettingsView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    lastBounds_ = bounds;
    hasLastBounds_ = true;

    EnsureCachedResources(ui);
    icons::EnsureResources(ui.factory);

    const LayoutMetrics m = ComputeLayout(bounds);
    scroll_.SetMaxScroll(m.maxScroll);
    logScroll_.SetMaxScroll(m.logMaxScroll);

    ui.rt->PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_ALIASED);

    RenderLeftColumnCard(ui, m);

    if (activeModal_ != ActiveModal::None) {
        RenderActiveModal(ui, bounds, m);
    }

    ui.rt->PopAxisAlignedClip();
}

void SettingsView::RenderElevatedCard(const UiResources& ui,
                                      const D2D1_RECT_F& rect,
                                      float radius) const noexcept {
    // 2-layer ultra-soft elevation shadow (ZERO PushLayer!)
    draw::FillRoundRect(
        ui,
        D2D1::RectF(rect.left - 1.0f, rect.top + 4.0f, rect.right + 1.0f, rect.bottom + 7.0f),
        radius + 2.0f,
        Theme::TURBO_ELEV_SHADOW_2);
    draw::FillRoundRect(
        ui,
        D2D1::RectF(rect.left, rect.top + 2.0f, rect.right, rect.bottom + 4.0f),
        radius + 1.0f,
        Theme::TURBO_ELEV_SHADOW_1);

    FillRoundRectCachedVert(ui, brCardBg_, rect, radius, Theme::TURBO_PRO_CARD_TOP);
    draw::DrawRoundRect(ui, rect, radius, Theme::BORDER_DEFAULT, 1.0f);
    draw::DrawLine(
        ui,
        rect.left + radius,
        rect.top + 1.0f,
        rect.right - radius,
        rect.top + 1.0f,
        Theme::TURBO_CARD_TOP_HIGHLIGHT,
        1.0f);
}

void SettingsView::RenderLeftColumnCard(const UiResources& ui, const LayoutMetrics& m) const {
    RenderElevatedCard(ui, m.leftCard, kCardRadius);

    // 3-Segment Obsidian Control at top (SET32_SEG_WRAP_BG + SET32_SEG_ACTIVE_BG)
    draw::FillRoundRect(ui, m.segWrapRect, 11.0f, Theme::SET32_SEG_WRAP_BG);
    draw::DrawRoundRect(ui, m.segWrapRect, 11.0f, Theme::BORDER_DEFAULT, 1.0f);

    IDWriteTextFormat* tabFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    for (int i = 0; i < kLeftSubTabCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& r = m.subTabRects[idx];
        const bool active = (leftSubTab_ == i);
        const bool hov = (activeModal_ == ActiveModal::None && hover_.kind == HitKind::LeftSubTab && hover_.index == i);

        if (active) {
            draw::FillRoundRect(ui, r, 8.5f, Theme::SET32_SEG_ACTIVE_BG);
        } else if (hov) {
            draw::FillRoundRect(ui, r, 8.5f, Theme::BG_SURFACE_HOVER);
        }

        const D2D1_COLOR_F txtCol = active
            ? Theme::SET32_SEG_ACTIVE_TEXT
            : (hov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY);
        DrawTextSingleLineTrimmed(
            ui,
            kLeftSubTabLabels[idx],
            tabFmt,
            r,
            txtCol,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        if (i == 4 && updateAvailable_) {
            draw::FillCircle(ui, r.right - 8.0f, r.top + 8.0f, 3.2f, Theme::VSS36_OK_DOT);
        }
    }

    draw::DrawLine(
        ui,
        m.leftCard.left + 1.0f,
        m.leftHeaderDividerY,
        m.leftCard.right - 1.0f,
        m.leftHeaderDividerY,
        Theme::ROW_DIVIDER,
        1.0f);

    if (leftSubTab_ == 0) {
        RenderLeftSubTabApp(ui, m);
    } else if (leftSubTab_ == 1) {
        RenderLeftSubTabTheme(ui, m);
    } else if (leftSubTab_ == 2) {
        RenderLeftSubTabProfileSystem(ui, m);
    } else if (leftSubTab_ == 3) {
        RenderLeftSubTabLogs(ui, m);
    } else if (leftSubTab_ == 4) {
        RenderLeftSubTabUpdates(ui, m);
    } else if (leftSubTab_ == 5) {
        RenderLeftSubTabLicense(ui, m);
    } else {
        RenderLeftSubTabBugFixed(ui, m);
    }
}

void SettingsView::RenderLeftSubTabBugFixed(const UiResources& ui, const LayoutMetrics& m) const {
    IDWriteTextFormat* hdrFmt = fontCardHeader15Bold_ ? fontCardHeader15Bold_ : ui.fontCardTitle;
    IDWriteTextFormat* titleFmt = fontCardTitle125Semi_ ? fontCardTitle125Semi_ : ui.fontBody;
    IDWriteTextFormat* subFmt = fontCardSub105_ ? fontCardSub105_ : ui.fontBadge;
    IDWriteTextFormat* monoFmt = fontLogMono115_ ? fontLogMono115_ : ui.fontSmall;

    // Header + Refresh button
    draw::DrawTextClipped(
        ui, L"BugFixed • An toàn tệp", hdrFmt,
        D2D1::RectF(m.bugFixedHeaderRect.left, m.bugFixedHeaderRect.top,
                    m.btnBugFixedRefresh.left - 8.0f, m.bugFixedHeaderRect.bottom),
        Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawSecondaryButton(
        ui, m.btnBugFixedRefresh,
        fileSafetyLoading_ ? L"Đang quét..." : L"Làm mới",
        hover_.kind == HitKind::BtnBugFixedRefresh,
        pressed_.kind == HitKind::BtnBugFixedRefresh, 7.0f);

    // Left column: Binary integrity cards (SoraUtility.exe + SoraUtility_Setup.exe)
    if (fileSafetyEntries_.empty()) {
        const D2D1_RECT_F& cr = m.bugFixedCards[0];
        draw::FillRoundRect(ui, cr, 12.0f, Theme::BG_CARD_TINT);
        draw::DrawRoundRect(ui, cr, 12.0f, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextClipped(
            ui,
            fileSafetyLoading_
                ? L"Đang tính mã SHA-256 & kiểm tra chữ ký số..."
                : L"Bấm \"Làm mới\" để kiểm tra SHA-256 & Authenticode.",
            titleFmt, cr, Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        const size_t n = (std::min)(fileSafetyEntries_.size(), size_t{2});
        for (size_t i = 0; i < n; ++i) {
            const auto& e = fileSafetyEntries_[i];
            const D2D1_RECT_F& cr = m.bugFixedCards[i];
            draw::FillRoundRect(ui, cr, 12.0f, Theme::BG_CARD_TINT);
            draw::DrawRoundRect(ui, cr, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

            const D2D1_COLOR_F sigBg = e.isSigned ? Theme::STATUS_OK_BG : Theme::RISK_WARN_BG;
            const D2D1_COLOR_F sigBd = e.isSigned ? Theme::BTN_OK_BORDER : Theme::VSS_BADGE_BORDER;
            const D2D1_COLOR_F sigTx = e.isSigned ? Theme::STATUS_OK : Theme::VSS36_MISSING_TEXT;
            const float sigW = (std::clamp)(
                draw::MeasureTextWidth(ui, e.signatureStatusText, ui.fontBadge, 180.0f) + 20.0f,
                84.0f, 180.0f);
            const D2D1_RECT_F sigPill = D2D1::RectF(
                cr.right - 12.0f - sigW, cr.top + 11.0f, cr.right - 12.0f, cr.top + 33.0f);
            draw::DrawPastelBadge(ui, sigPill, e.signatureStatusText, sigBg, sigBd, sigTx, 6.0f);

            draw::DrawTextEllipsis(
                ui, e.displayName, titleFmt,
                D2D1::RectF(cr.left + 12.0f, cr.top + 10.0f, sigPill.left - 8.0f, cr.top + 32.0f),
                Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

            wchar_t metaBuf[160]{};
            const double sizeMB = static_cast<double>(e.sizeBytes) / (1024.0 * 1024.0);
            swprintf_s(metaBuf, L"Phiên bản %s  •  %.2f MB  •  %s",
                       e.versionStr.empty() ? L"N/A" : e.versionStr.c_str(),
                       sizeMB,
                       e.modifiedTimeStr.empty() ? L"N/A" : e.modifiedTimeStr.c_str());
            draw::DrawTextEllipsis(
                ui, metaBuf, subFmt,
                D2D1::RectF(cr.left + 12.0f, cr.top + 34.0f, cr.right - 12.0f, cr.top + 52.0f),
                Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

            draw::DrawTextEllipsis(
                ui, e.filePath, subFmt,
                D2D1::RectF(cr.left + 12.0f, cr.top + 52.0f, cr.right - 12.0f, cr.top + 70.0f),
                Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

            const std::wstring shaWide(e.sha256Hex.begin(), e.sha256Hex.end());
            const std::wstring shaL1 = (shaWide.size() > 32) ? (L"SHA-256: " + shaWide.substr(0, 32)) : (L"SHA-256: " + shaWide);
            const std::wstring shaL2 = (shaWide.size() > 32) ? (L"         " + shaWide.substr(32)) : L"";
            const D2D1_RECT_F shaBox = D2D1::RectF(
                cr.left + 12.0f, cr.top + 72.0f, cr.right - 12.0f, m.bugFixedCopyBtns[i].top - 8.0f);
            draw::FillRoundRect(ui, shaBox, 7.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, shaBox, 7.0f, Theme::BORDER_DEFAULT, 1.0f);
            draw::DrawTextClipped(
                ui, shaL1, monoFmt,
                D2D1::RectF(shaBox.left + 8.0f, shaBox.top + 3.0f, shaBox.right - 8.0f, (shaBox.top + shaBox.bottom) * 0.5f + 1.0f),
                Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            if (!shaL2.empty()) {
                draw::DrawTextClipped(
                    ui, shaL2, monoFmt,
                    D2D1::RectF(shaBox.left + 8.0f, (shaBox.top + shaBox.bottom) * 0.5f - 1.0f, shaBox.right - 8.0f, shaBox.bottom - 3.0f),
                    Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }

            draw::DrawSecondaryButton(
                ui, m.bugFixedCopyBtns[i], L"Sao chép SHA-256",
                hover_.kind == HitKind::BtnBugFixedCopySha && hover_.index == static_cast<int>(i),
                pressed_.kind == HitKind::BtnBugFixedCopySha && pressed_.index == static_cast<int>(i),
                7.0f);
            draw::DrawSecondaryButton(
                ui, m.bugFixedVtBtns[i], L"VirusTotal",
                hover_.kind == HitKind::BtnBugFixedVirusTotal && hover_.index == static_cast<int>(i),
                pressed_.kind == HitKind::BtnBugFixedVirusTotal && pressed_.index == static_cast<int>(i),
                7.0f);
            draw::DrawSecondaryButton(
                ui, m.bugFixedScanBtns[i],
                defenderScanning_ ? L"Đang quét..." : L"Quét Defender",
                hover_.kind == HitKind::BtnBugFixedDefenderScan && hover_.index == static_cast<int>(i),
                pressed_.kind == HitKind::BtnBugFixedDefenderScan && pressed_.index == static_cast<int>(i),
                7.0f);
        }
    }

    // Right column 1: Honest disclaimer card (NO fake "0/70" badge!)
    {
        const D2D1_RECT_F& dc = m.bugFixedDisclaimerCard;
        draw::FillRoundRect(ui, dc, 12.0f, Theme::HC52_WARN_BG);
        draw::DrawRoundRect(ui, dc, 12.0f, Theme::HC52_WARN_BORDER, 1.0f);
        draw::DrawTextClipped(
            ui, L"Minh bạch & Miễn trừ trách nhiệm", titleFmt,
            D2D1::RectF(dc.left + 14.0f, dc.top + 10.0f, dc.right - 14.0f, dc.top + 30.0f),
            Theme::W53_CORP_TEXT, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        const std::wstring disclaimer =
            L"Sora Utility không chứa mã độc. Một số phần mềm diệt virus có thể gắn cờ nhầm (false positive) do ứng dụng chưa ký số và có chứa các tinh chỉnh bỏ qua/tắt bảo mật Windows. Mọi tính năng tắt bảo mật đều do người dùng chủ động bật (opt-in); người dùng tự chịu trách nhiệm khi sử dụng các tùy chọn đó. Bấm Kiểm tra trên VirusTotal để đối chiếu trực tiếp mã SHA-256.";
        draw::DrawTextClipped(
            ui, disclaimer, subFmt,
            D2D1::RectF(dc.left + 14.0f, dc.top + 32.0f, dc.right - 14.0f, m.btnBugFixedOpenLegal.top - 8.0f),
            Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        draw::DrawSecondaryButton(
            ui, m.btnBugFixedOpenLegal, L"Điều khoản & Pháp lý",
            hover_.kind == HitKind::BtnBugFixedOpenLegal,
            pressed_.kind == HitKind::BtnBugFixedOpenLegal, 7.0f);
    }

    // Right column 2: Short BugFixed changelog
    {
        const D2D1_RECT_F& cc = m.bugFixedChangelogCard;
        draw::FillRoundRect(ui, cc, 12.0f, Theme::BG_CARD_TINT);
        draw::DrawRoundRect(ui, cc, 12.0f, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextClipped(
            ui, L"Bản vá lỗi mới nhất (v3.3.5)", titleFmt,
            D2D1::RectF(cc.left + 14.0f, cc.top + 10.0f, cc.right - 14.0f, cc.top + 30.0f),
            Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        const std::wstring notes =
            L"• Mở ứng dụng không tự đòi quyền Admin; thêm nút 'Chạy với quyền Admin' cạnh thu nhỏ.\n"
            L"• Tách manifest setup.manifest (requireAdministrator) riêng cho trình cài đặt.\n"
            L"• Khóa phạm vi nút batch Zone 7 HyperCore (không áp lây bản nháp Zone 0–6, 8).\n"
            L"• Sửa parser CSV RFC-4180 cho auditpol.\n"
            L"• Chỉ ghi nhận gốc Mod 21 Overdrive sau khi ghi Registry thành công & sửa timeout stop service.";
        draw::DrawTextClipped(
            ui, notes, subFmt,
            D2D1::RectF(cc.left + 14.0f, cc.top + 34.0f, cc.right - 14.0f, cc.bottom - 10.0f),
            Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    }

    // Right column 3: Real Defender quick scan output strip
    {
        const D2D1_RECT_F& sr = m.bugFixedScanStatusRect;
        const bool hasMsg = !defenderScanStatus_.empty();
        const D2D1_COLOR_F bg = !hasMsg ? Theme::BG_SURFACE_SUBTLE : (defenderLastOk_ ? Theme::STATUS_OK_BG : Theme::RISK_WARN_BG);
        const D2D1_COLOR_F bd = !hasMsg ? Theme::BORDER_DEFAULT : (defenderLastOk_ ? Theme::BTN_OK_BORDER : Theme::VSS_BADGE_BORDER);
        const D2D1_COLOR_F tx = !hasMsg ? Theme::TEXT_SECONDARY : (defenderLastOk_ ? Theme::STATUS_OK : Theme::VSS36_MISSING_TEXT);
        draw::FillRoundRect(ui, sr, 9.0f, bg);
        draw::DrawRoundRect(ui, sr, 9.0f, bd, 1.0f);
        draw::DrawTextEllipsis(
            ui,
            hasMsg ? defenderScanStatus_ : L"Sẵn sàng quét nhanh bằng Windows Defender (MpCmdRun.exe, chạy ẩn).",
            subFmt,
            D2D1::RectF(sr.left + 12.0f, sr.top, sr.right - 12.0f, sr.bottom),
            tx, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    }
}

void SettingsView::FormatAndSetLicenseKeyInput(const std::wstring& raw) {
    std::wstring alnum;
    alnum.reserve(16);
    for (wchar_t c : raw) {
        if (c >= L'a' && c <= L'z') c = static_cast<wchar_t>(c - (L'a' - L'A'));
        if ((c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9')) {
            alnum.push_back(c);
            if (alnum.size() >= 16u) break;
        }
    }
    std::wstring out;
    for (size_t i = 0; i < alnum.size(); ++i) {
        if (i > 0u && (i % 4u) == 0u) out.push_back(L'-');
        out.push_back(alnum[i]);
    }
    licenseKeyInput_ = std::move(out);
}

void SettingsView::PasteClipboardIntoLicenseKey() {
    if (!::OpenClipboard(nullptr)) return;
    if (HANDLE hData = ::GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* txt = static_cast<const wchar_t*>(::GlobalLock(hData))) {
            FormatAndSetLicenseKeyInput(txt);
            ::GlobalUnlock(hData);
        }
    }
    ::CloseClipboard();
}

void SettingsView::RenderLeftSubTabLicense(const UiResources& ui, const LayoutMetrics& m) const {
    const auto& pal = Theme::GetActiveTheme();
    IDWriteTextFormat* secFmt = fontSection135Semi_ ? fontSection135Semi_ : ui.fontCardTitle;
    IDWriteTextFormat* titleFmt = fontCardTitle125Semi_ ? fontCardTitle125Semi_ : ui.fontBody;
    IDWriteTextFormat* subFmt = fontCardSub105_ ? fontCardSub105_ : ui.fontBadge;
    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    IDWriteTextFormat* badgeFmt = fontBadge11Bold_ ? fontBadge11Bold_ : ui.fontBadge;

    struct TierSpec {
        const wchar_t* name;
        const wchar_t* badge;
        const wchar_t* price;
        const wchar_t* lines[3];
        bool highlight;
    };
    static constexpr std::array<TierSpec, 3> kTiers = {{
        {L"Miễn phí", L"Đang dùng", L"0đ",
         {L"• Đủ mọi tinh chỉnh hệ thống & Overdrive",
          L"• Dọn dẹp, Phân vùng & Sao lưu VSS",
          L"• Mở toàn bộ tính năng bản hiện tại"}, false},
        {L"Pro", L"Phổ biến", L"Sắp ra mắt",
         {L"• Đồng bộ hồ sơ cá nhân lên mây",
          L"• Hồ sơ game nâng cao theo từng máy",
          L"• Ưu tiên hỗ trợ kỹ thuật Discord"}, true},
        {L"Premium", L"Toàn diện", L"Sắp ra mắt",
         {L"• Gồm toàn bộ quyền lợi của gói Pro",
          L"• Preset HYPERCORE chuyên sâu riêng",
          L"• Cập nhật tính năng sớm nhất"}, false}
    }};

    for (int i = 0; i < 3; ++i) {
        const auto& t = kTiers[static_cast<size_t>(i)];
        const D2D1_RECT_F& r = m.licenseTierCards[static_cast<size_t>(i)];
        draw::FillRoundRect(ui, r, 14.0f, t.highlight ? pal.accentSoftBg : Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, r, 14.0f, t.highlight ? pal.accent : Theme::BORDER_DEFAULT, t.highlight ? 1.5f : 1.0f);

        // Top badge
        const D2D1_RECT_F bd = D2D1::RectF(r.right - 92.0f, r.top + 14.0f, r.right - 14.0f, r.top + 34.0f);
        draw::FillRoundRect(ui, bd, 7.0f, t.highlight ? pal.accent : (i == 0 ? Theme::STATUS_OK_BG : Theme::BG_SURFACE_SUBTLE));
        DrawTextSingleLineTrimmed(ui, t.badge, badgeFmt, bd,
            t.highlight ? pal.onAccentText : (i == 0 ? Theme::STATUS_OK : Theme::TEXT_SECONDARY),
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        DrawTextSingleLineTrimmed(ui, t.name, secFmt,
            D2D1::RectF(r.left + 16.0f, r.top + 14.0f, bd.left - 8.0f, r.top + 36.0f), Theme::TEXT_PRIMARY);
        DrawTextSingleLineTrimmed(ui, t.price, fontCardHeader15Bold_ ? fontCardHeader15Bold_ : secFmt,
            D2D1::RectF(r.left + 16.0f, r.top + 44.0f, r.right - 16.0f, r.top + 68.0f),
            t.highlight ? pal.accentText : Theme::TEXT_PRIMARY);

        draw::DrawLine(ui, r.left + 16.0f, r.top + 78.0f, r.right - 16.0f, r.top + 78.0f, Theme::DIVIDER_SOFT, 1.0f);
        for (int li = 0; li < 3; ++li) {
            const float ly = r.top + 90.0f + static_cast<float>(li) * 28.0f;
            DrawTextSingleLineTrimmed(ui, t.lines[li], subFmt,
                D2D1::RectF(r.left + 16.0f, ly, r.right - 16.0f, ly + 22.0f), Theme::TEXT_SECONDARY);
        }
    }

    // Activation card
    const D2D1_RECT_F& lc = m.licenseCard;
    draw::FillRoundRect(ui, lc, 14.0f, Theme::BG_CARD_TOP);
    draw::DrawRoundRect(ui, lc, 14.0f, Theme::BORDER_DEFAULT, 1.0f);
    DrawTextSingleLineTrimmed(ui, L"Kích hoạt mã bản quyền", titleFmt,
        D2D1::RectF(lc.left + 18.0f, lc.top + 14.0f, lc.right - 18.0f, lc.top + 36.0f), Theme::TEXT_PRIMARY);
    DrawTextSingleLineTrimmed(ui, L"Nhập mã dạng SORA-XXXX-XXXX-XXXX (chế độ xem trước — chưa khóa tính năng nào).", subFmt,
        D2D1::RectF(lc.left + 18.0f, lc.top + 34.0f, lc.right - 18.0f, lc.top + 52.0f), Theme::TEXT_SECONDARY);

    // Input box
    const D2D1_RECT_F& inp = m.licenseInputRect;
    draw::FillRoundRect(ui, inp, 9.0f, Theme::BG_SURFACE_SUBTLE);
    draw::DrawRoundRect(ui, inp, 9.0f, licenseKeyFocused_ ? pal.accent : Theme::BORDER_DEFAULT, licenseKeyFocused_ ? 1.5f : 1.0f);
    const std::wstring shown = licenseKeyInput_.empty() ? L"SORA-XXXX-XXXX-XXXX" : licenseKeyInput_;
    DrawTextSingleLineTrimmed(ui, shown, fontRow13Semi_ ? fontRow13Semi_ : ui.fontBody,
        D2D1::RectF(inp.left + 14.0f, inp.top, inp.right - 14.0f, inp.bottom),
        licenseKeyInput_.empty() ? Theme::TEXT_MUTED : Theme::TEXT_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Paste button
    const bool pasteHov = (activeModal_ == ActiveModal::None && hover_.kind == HitKind::BtnLicensePaste);
    draw::FillRoundRect(ui, m.btnLicensePaste, 9.0f, pasteHov ? pal.accentSoftBg : Theme::BTN_SEC_BG);
    draw::DrawRoundRect(ui, m.btnLicensePaste, 9.0f, pasteHov ? pal.accent : pal.cardBorder, 1.0f);
    DrawTextSingleLineTrimmed(ui, L"Dán", btnFmt, m.btnLicensePaste, pal.accentText,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Activate button
    const bool actHov = (activeModal_ == ActiveModal::None && hover_.kind == HitKind::BtnLicenseActivate);
    draw::FillRoundRect(ui, m.btnLicenseActivate, 9.0f, actHov ? pal.accentHover : pal.accent);
    DrawTextSingleLineTrimmed(ui, L"Kích hoạt Key", btnFmt, m.btnLicenseActivate, pal.onAccentText,
        DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Honest preview notice strip
    const std::wstring_view note = licenseNoticeShown_
        ? std::wstring_view(licenseNoticeText_)
        : std::wstring_view(L"Hiện mọi chức năng của Sora Utility đều đang mở miễn phí cho anh trải nghiệm.");
    const D2D1_RECT_F noteR = D2D1::RectF(lc.left + 18.0f, m.licenseInputRect.bottom + 12.0f, lc.right - 18.0f, lc.bottom - 12.0f);
    draw::FillRoundRect(ui, noteR, 8.0f, licenseNoticeShown_ ? Theme::STATUS_WARN_BG : pal.accentSoftBg);
    DrawTextSingleLineTrimmed(ui, note, subFmt,
        D2D1::RectF(noteR.left + 12.0f, noteR.top, noteR.right - 12.0f, noteR.bottom),
        licenseNoticeShown_ ? Theme::STATUS_WARN : pal.accentText,
        DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void SettingsView::RenderLeftSubTabTheme(const UiResources& ui, const LayoutMetrics& m) const {
    IDWriteTextFormat* secFmt = fontSection135Semi_ ? fontSection135Semi_ : ui.fontCardTitle;
    IDWriteTextFormat* titleFmt = fontCardTitle125Semi_ ? fontCardTitle125Semi_ : ui.fontBody;
    IDWriteTextFormat* subFmt = fontCardSub105_ ? fontCardSub105_ : ui.fontBadge;
    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    IDWriteTextFormat* badgeFmt = fontBadge11Bold_ ? fontBadge11Bold_ : ui.fontBadge;

    const auto& curPal = Theme::GetActiveTheme();
    const float lx0 = m.themePresetCards[0].left;
    const float lx1 = m.themePresetCards[kThemePresetCount - 1].right;

    // 1. Theme Preview Cards Grid (4 + 3)
    DrawTextSingleLineTrimmed(
        ui,
        L"Chọn phong cách màu sắc",
        secFmt,
        D2D1::RectF(lx0, m.leftHeaderDividerY + 12.0f, lx1, m.leftHeaderDividerY + 34.0f),
        Theme::TITLE_GENZ);

    for (int i = 0; i < kThemePresetCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& r = m.themePresetCards[idx];
        const bool selected = (settings_.themePresetId == i);
        const bool hov = (activeModal_ == ActiveModal::None &&
                          hover_.kind == HitKind::ThemePresetCard && hover_.index == i);
        const auto pal = Theme::BuildFullThemePalette(
            i, settings_.customBgHex, settings_.customCardHex,
            settings_.customAccentRgb, settings_.customTextHex);

        // Card shell (mini real app background)
        draw::FillRoundRect(ui, r, 14.0f, pal.bgStop1);
        draw::DrawRoundRect(ui, r, 14.0f,
                            selected ? pal.accent : (hov ? pal.borderActive : pal.borderDefault),
                            selected ? 2.0f : 1.0f);

        // Mini inner preview bar using REAL card/text/button colors!
        const D2D1_RECT_F miniWin = D2D1::RectF(r.left + 10.0f, r.top + 10.0f, r.right - 10.0f, r.bottom - 30.0f);
        draw::FillRoundRect(ui, miniWin, 8.0f, pal.cardBgTop);
        draw::DrawRoundRect(ui, miniWin, 8.0f, pal.borderDefault, 0.9f);
        draw::FillRoundRect(ui, D2D1::RectF(miniWin.left + 6.0f, miniWin.top + 6.0f, miniWin.left + 10.0f, miniWin.bottom - 6.0f),
                            2.0f, pal.accent);
        draw::FillCircle(ui, miniWin.left + 20.0f, miniWin.top + 13.0f, 3.0f, pal.accent);
        draw::FillCircle(ui, miniWin.left + 29.0f, miniWin.top + 13.0f, 3.0f, pal.okFg);
        draw::FillRoundRect(ui, D2D1::RectF(miniWin.left + 17.0f, miniWin.top + 22.0f, miniWin.right - 14.0f, miniWin.top + 26.5f),
                            2.2f, Theme::WithAlpha(pal.textPrimary, 0.45f));
        draw::FillRoundRect(ui, D2D1::RectF(miniWin.right - 40.0f, miniWin.top + 8.0f, miniWin.right - 8.0f, miniWin.top + 17.0f),
                            4.0f, pal.accent);

        DrawTextSingleLineTrimmed(
            ui,
            kThemePresetLabels[idx],
            titleFmt,
            D2D1::RectF(r.left + 12.0f, r.bottom - 26.0f, r.right - 12.0f, r.bottom - 5.0f),
            selected ? pal.accentText : pal.textPrimary,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        if (selected) {
            const float bx = r.right - 13.0f;
            const float by = r.top + 13.0f;
            draw::FillCircle(ui, bx, by, 9.0f, pal.accent);
            ui.brush->SetColor(pal.onAccentText);
            ui.rt->DrawLine(D2D1::Point2F(bx - 3.5f, by + 0.2f), D2D1::Point2F(bx - 1.0f, by + 2.8f), ui.brush, 1.7f, roundStrokeStyle_);
            ui.rt->DrawLine(D2D1::Point2F(bx - 1.0f, by + 2.8f), D2D1::Point2F(bx + 3.8f, by - 2.6f), ui.brush, 1.7f, roundStrokeStyle_);
        }
    }

    // 2. Full Custom 4-Color Card (Bg, Card, Accent, Text + Auto Contrast + 12 accent dots)
    {
        const D2D1_RECT_F& cc = m.themePreviewCard;
        draw::FillRoundRect(ui, cc, 14.0f, Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, cc, 14.0f, Theme::BORDER_DEFAULT, 1.0f);

        wchar_t hexBuf[16]{};
        std::swprintf(hexBuf, 16, L"#%06X", static_cast<unsigned int>(curPal.accentHex & 0xFFFFFFu));
        DrawTextSingleLineTrimmed(
            ui,
            L"Tự phối 4 màu gốc (Nền / Thẻ / Nhấn / Chữ)",
            titleFmt,
            D2D1::RectF(cc.left + 16.0f, cc.top + 11.0f, cc.right - 100.0f, cc.top + 31.0f),
            Theme::TEXT_PRIMARY);

        const D2D1_RECT_F hexPill = D2D1::RectF(cc.right - 88.0f, cc.top + 11.0f, cc.right - 16.0f, cc.top + 31.0f);
        draw::FillRoundRect(ui, hexPill, 6.0f, curPal.accentSoftBg);
        DrawTextSingleLineTrimmed(ui, hexBuf, badgeFmt, hexPill, curPal.accentText,
                                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        const std::array<uint32_t, 4> roleHexes = {
            curPal.bgHex, curPal.cardHex, curPal.accentHex, curPal.textHex
        };
        for (int i = 0; i < kCustomRoleCount; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const D2D1_RECT_F& rr = m.themeCustomRoleBtns[idx];
            const bool hovR = (activeModal_ == ActiveModal::None &&
                               hover_.kind == HitKind::ThemeCustomRoleBtn && hover_.index == i);
            draw::FillRoundRect(ui, rr, 8.0f, hovR ? Theme::BG_SURFACE_HOVER : Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, rr, 8.0f, hovR ? curPal.accent : Theme::BORDER_DEFAULT, 1.0f);
            draw::FillCircle(ui, rr.left + 14.0f, (rr.top + rr.bottom) * 0.5f, 7.0f, Theme::HexColor(roleHexes[idx]));
            draw::DrawCircle(ui, rr.left + 14.0f, (rr.top + rr.bottom) * 0.5f, 7.0f, Theme::BORDER_ACTIVE, 1.0f);
            DrawTextSingleLineTrimmed(
                ui, kCustomRoleLabels[idx], btnFmt,
                D2D1::RectF(rr.left + 26.0f, rr.top, rr.right - 6.0f, rr.bottom),
                Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        const bool hovAuto = (activeModal_ == ActiveModal::None && hover_.kind == HitKind::BtnThemeAutoContrast);
        draw::FillRoundRect(ui, m.btnThemeAutoContrast, 8.0f, hovAuto ? curPal.accentHover : curPal.accent);
        DrawTextSingleLineTrimmed(
            ui, L"Tự cân chữ", btnFmt, m.btnThemeAutoContrast, curPal.onAccentText,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        for (int i = 0; i < kCustomSwatchCount; ++i) {
            const size_t idx = static_cast<size_t>(i);
            const D2D1_RECT_F& sr = m.themeCustomSwatches[idx];
            const uint32_t rgb = kCustomAccentSwatches[idx];
            const bool isActive = (settings_.themePresetId == static_cast<int>(Theme::ThemePresetId::Custom) &&
                                   (settings_.customAccentRgb & 0xFFFFFFu) == rgb);
            const bool hov = (activeModal_ == ActiveModal::None &&
                              hover_.kind == HitKind::ThemeCustomSwatch && hover_.index == i);
            const float cx = (sr.left + sr.right) * 0.5f;
            const float cy = (sr.top + sr.bottom) * 0.5f;
            if (isActive || hov) {
                draw::DrawCircle(ui, cx, cy, 12.5f, Theme::HexColor(rgb), isActive ? 2.0f : 1.2f);
            }
            draw::FillCircle(ui, cx, cy, 9.5f, Theme::HexColor(rgb));
            if (isActive) {
                draw::DrawCircle(ui, cx, cy, 9.5f, Theme::HexColor(0xFFFFFF, 0.9f), 1.4f);
            }
        }

        const bool hov = (activeModal_ == ActiveModal::None && hover_.kind == HitKind::BtnThemeColorPicker);
        draw::FillRoundRect(ui, m.btnThemeColorPicker, 9.0f, hov ? Theme::BTN_SEC_HOVER_BG : Theme::BTN_SEC_BG);
        draw::DrawRoundRect(ui, m.btnThemeColorPicker, 9.0f, hov ? curPal.accent : Theme::BTN_SEC_BORDER, 1.0f);
        draw::FillCircle(ui, m.btnThemeColorPicker.left + 16.0f, (m.btnThemeColorPicker.top + m.btnThemeColorPicker.bottom) * 0.5f, 5.0f, curPal.accent);
        DrawTextSingleLineTrimmed(
            ui,
            L"Chọn màu nhấn...",
            btnFmt,
            D2D1::RectF(m.btnThemeColorPicker.left + 24.0f, m.btnThemeColorPicker.top, m.btnThemeColorPicker.right - 8.0f, m.btnThemeColorPicker.bottom),
            curPal.accentText,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // 3. Ambient Background Effect selector card (5 modes + Nhẹ/Vừa + live preview)
    {
        const int curEff = (std::clamp)(settings_.ambientEffect, 0, kAmbientEffectCount - 1);
        const int curInt = (std::clamp)(settings_.ambientIntensity, 0, 1);
        const D2D1_RECT_F& sc = m.themeSparkleCard;
        draw::FillRoundRect(ui, sc, 14.0f, Theme::BG_CARD_TOP);
        draw::DrawRoundRect(ui, sc, 14.0f, Theme::BORDER_DEFAULT, 1.0f);

        // Mini preview box on the top-right
        const D2D1_RECT_F& spPrev = m.themeSparkleBadge;
        draw::FillRoundRect(ui, spPrev, 8.0f, curPal.bgStop1);
        draw::DrawRoundRect(ui, spPrev, 8.0f, curPal.cardBorder, 0.9f);
        const D2D1_COLOR_F spCol = (curEff > 0) ? curPal.sparkleColor : Theme::WithAlpha(Theme::TEXT_MUTED, 0.35f);
        if (curEff == 1) {
            icons::DrawSparkleMini(ui, D2D1::RectF(spPrev.left + 10.0f, spPrev.top + 6.0f, spPrev.left + 21.0f, spPrev.top + 17.0f), spCol);
            icons::DrawSparkleMini(ui, D2D1::RectF(spPrev.left + 38.0f, spPrev.top + 13.0f, spPrev.left + 48.0f, spPrev.top + 23.0f), Theme::WithAlpha(curPal.accent, 0.72f));
            icons::DrawSparkleMini(ui, D2D1::RectF(spPrev.right - 22.0f, spPrev.top + 5.0f, spPrev.right - 12.0f, spPrev.top + 15.0f), spCol);
        } else if (curEff == 2) {
            draw::FillCircle(ui, spPrev.left + 18.0f, spPrev.top + 11.0f, 2.2f, spCol);
            draw::FillCircle(ui, spPrev.left + 46.0f, spPrev.top + 19.0f, 2.8f, Theme::WithAlpha(curPal.accent, 0.45f));
            draw::FillCircle(ui, spPrev.right - 20.0f, spPrev.top + 10.0f, 1.9f, spCol);
        } else if (curEff == 3) {
            draw::FillRoundRect(ui, D2D1::RectF(spPrev.left + 8.0f, spPrev.top + 4.0f, spPrev.right - 34.0f, spPrev.top + 18.0f), 7.0f, Theme::WithAlpha(curPal.accent, 0.22f));
            draw::FillRoundRect(ui, D2D1::RectF(spPrev.left + 34.0f, spPrev.top + 8.0f, spPrev.right - 8.0f, spPrev.top + 22.0f), 7.0f, Theme::WithAlpha(curPal.dockCircleTop, 0.22f));
        } else if (curEff == 4) {
            draw::DrawLine(ui, spPrev.left + 8.0f, spPrev.bottom - 9.0f, spPrev.left + 38.0f, spPrev.bottom - 14.0f, Theme::WithAlpha(curPal.accent, 0.55f), 1.4f);
            draw::DrawLine(ui, spPrev.left + 38.0f, spPrev.bottom - 14.0f, spPrev.right - 8.0f, spPrev.bottom - 8.0f, Theme::WithAlpha(curPal.accent, 0.55f), 1.4f);
        }

        DrawTextSingleLineTrimmed(
            ui,
            L"Hiệu ứng nền dịu nhẹ",
            titleFmt,
            D2D1::RectF(sc.left + 16.0f, sc.top + 12.0f, spPrev.left - 12.0f, sc.top + 32.0f),
            Theme::TEXT_PRIMARY);
        DrawTextSingleLineTrimmed(
            ui,
            L"Tự dừng hoàn toàn khi ẩn / thu nhỏ xuống khay (0.0% CPU Idle).",
            subFmt,
            D2D1::RectF(sc.left + 16.0f, sc.top + 31.0f, spPrev.left - 12.0f, sc.top + 48.0f),
            Theme::TEXT_SECONDARY);

        static constexpr std::array<std::wstring_view, kAmbientEffectCount> kEffLabels = {
            L"Tắt", L"Lấp lánh", L"Bụi băng", L"Cực quang", L"Sóng sáng"
        };
        for (int i = 0; i < kAmbientEffectCount; ++i) {
            const D2D1_RECT_F& br = m.ambientEffectBtns[static_cast<size_t>(i)];
            const bool active = (curEff == i);
            const bool hov = (activeModal_ == ActiveModal::None && hover_.kind == HitKind::ThemeAmbientBtn && hover_.index == i);
            draw::FillRoundRect(ui, br, 8.0f, active ? curPal.accent : (hov ? curPal.accentSoftBg : Theme::BG_SURFACE_SUBTLE));
            draw::DrawRoundRect(ui, br, 8.0f, active ? curPal.accent : (hov ? curPal.dockBorder : Theme::BORDER_DEFAULT), 1.0f);
            DrawTextSingleLineTrimmed(ui, kEffLabels[static_cast<size_t>(i)], btnFmt, br,
                active ? curPal.onAccentText : Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        static constexpr std::array<std::wstring_view, 2> kIntLabels = { L"Nhẹ", L"Vừa" };
        for (int i = 0; i < 2; ++i) {
            const D2D1_RECT_F& ir = m.ambientIntensityBtns[static_cast<size_t>(i)];
            const bool active = (curInt == i);
            const bool hov = (activeModal_ == ActiveModal::None && hover_.kind == HitKind::ThemeAmbientIntensity && hover_.index == i);
            draw::FillRoundRect(ui, ir, 8.0f, active ? curPal.accentSoftBg : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_SURFACE_SUBTLE));
            draw::DrawRoundRect(ui, ir, 8.0f, active ? curPal.accent : Theme::BORDER_DEFAULT, active ? 1.2f : 1.0f);
            DrawTextSingleLineTrimmed(ui, kIntLabels[static_cast<size_t>(i)], btnFmt, ir,
                active ? curPal.accentText : Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }
}

void SettingsView::RenderLeftSubTabApp(const UiResources& ui, const LayoutMetrics& m) const {
    IDWriteTextFormat* titleFmt = fontCardTitle125Semi_ ? fontCardTitle125Semi_ : ui.fontBody;
    IDWriteTextFormat* subFmt = fontCardSub105_ ? fontCardSub105_ : ui.fontBadge;

    // Hard clip strictly inside Settings card so cards NEVER bleed behind BottomDock or AccountWidget
    const D2D1_RECT_F clipR = D2D1::RectF(
        m.leftCard.left + 1.0f, m.leftHeaderDividerY + 2.0f,
        m.leftCard.right - 1.0f, m.leftCard.bottom - 4.0f);
    ui.rt->PushAxisAlignedClip(clipR, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    for (int i = 0; i < kSettingCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& cardR = m.settingCards[idx];
        const D2D1_RECT_F& badgeR = m.settingBadges[idx];
        const bool isOn = (i == 7) ? expertMode_ : GetSettingField(settings_, i);
        const bool hovered = (activeModal_ == ActiveModal::None &&
                              hover_.kind == HitKind::SettingRow && hover_.index == i);

        // Distinct individual tech card (r = 11px) — ZERO pill toggle sliders!
        const D2D1_COLOR_F cardBg = isOn ? Theme::SET32_CARD_ON_BG : Theme::SET32_CARD_OFF_BG;
        const D2D1_COLOR_F cardBd = hovered
            ? Theme::BORDER_ACTIVE
            : (isOn ? Theme::SET32_CARD_ON_BORDER : Theme::BORDER_DEFAULT);
        draw::FillRoundRect(ui, cardR, 11.0f, cardBg);
        draw::DrawRoundRect(ui, cardR, 11.0f, cardBd, 1.0f);

        // Left 3.0px vertical active indicator bar (#2563EB) when ON
        const float cardH = cardR.bottom - cardR.top;
        if (isOn) {
            const float barPadY = (std::min)(8.0f, cardH * 0.18f);
            draw::FillRoundRect(
                ui,
                D2D1::RectF(cardR.left + 2.0f, cardR.top + barPadY,
                            cardR.left + 5.0f, cardR.bottom - barPadY),
                1.5f,
                Theme::VERTICAL_BAR_ACTIVE);
        }

        // Left rounded icon box with distinct cached thin vector icon
        const float cy = (cardR.top + cardR.bottom) * 0.5f;
        const float icoHalf = (cardH < 42.0f) ? 13.0f : 15.0f;
        const D2D1_RECT_F icoBox = D2D1::RectF(
            cardR.left + 12.0f,
            cy - icoHalf,
            cardR.left + 12.0f + icoHalf * 2.0f,
            cy + icoHalf);
        draw::FillRoundRect(ui, icoBox, 7.5f, isOn ? Theme::ICON_BOX_BG : Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, icoBox, 7.5f, isOn ? Theme::ICON_BOX_BORDER : Theme::BORDER_DEFAULT, 1.0f);

        DrawTranslatedSettingIcon(
            ui,
            settingIconGeos_[idx],
            (icoBox.left + icoBox.right) * 0.5f,
            (icoBox.top + icoBox.bottom) * 0.5f,
            isOn ? Theme::VERTICAL_BAR_ACTIVE : Theme::TEXT_SECONDARY,
            roundStrokeStyle_);

        // Title (12.5px SemiBold) + 1-line Subtitle (10.5px Regular, ellipsis-trimmed)
        const float textLeft = icoBox.right + 10.0f;
        const float textRight = badgeR.left - 10.0f;
        const float titleH = (cardH < 42.0f) ? 16.0f : 18.0f;
        const float subH = (cardH < 42.0f) ? 14.0f : 15.0f;
        const float gapY = (cardH >= 48.0f) ? 2.0f : 0.5f;
        const float blockTop = cy - (titleH + gapY + subH) * 0.5f;

        DrawTextSingleLineTrimmed(
            ui,
            kSettingItems[idx].title,
            titleFmt,
            D2D1::RectF(textLeft, blockTop, textRight, blockTop + titleH),
            Theme::TEXT_PRIMARY);
        DrawTextSingleLineTrimmed(
            ui,
            kSettingItems[idx].subtitle,
            subFmt,
            D2D1::RectF(textLeft, blockTop + titleH + gapY, textRight, blockTop + titleH + gapY + subH),
            Theme::TEXT_SECONDARY);

        // Right smooth pill switch (synchronized with TweaksView)
        const auto& curPal = Theme::GetActiveTheme();
        const float ph = badgeR.bottom - badgeR.top;
        draw::FillRoundRect(ui, badgeR, ph * 0.5f, isOn ? curPal.accent : Theme::TOGGLE_OFF_BG);
        if (!isOn) {
            draw::DrawRoundRect(ui, badgeR, ph * 0.5f, Theme::TOGGLE_OFF_BORDER, 1.0f);
        }
        const float kx = isOn ? (badgeR.right - ph * 0.5f) : (badgeR.left + ph * 0.5f);
        draw::FillCircle(ui, kx, (badgeR.top + badgeR.bottom) * 0.5f, ph * 0.5f - 3.0f, Theme::HexColor(0xFFFFFF));
    }
    ui.rt->PopAxisAlignedClip();
}

void SettingsView::RenderLeftSubTabProfileSystem(const UiResources& ui, const LayoutMetrics& m) const {
    IDWriteTextFormat* secFmt = fontSection135Semi_ ? fontSection135Semi_ : ui.fontCardTitle;
    IDWriteTextFormat* cardTitleFmt = fontCardTitle125Semi_ ? fontCardTitle125Semi_ : ui.fontCardTitle;
    IDWriteTextFormat* subFmt = fontCardSub105_ ? fontCardSub105_ : ui.fontSmall;
    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;

    // 0. Tài khoản & Phiên đăng nhập card
    {
        const D2D1_RECT_F& ab = m.accountBoxRect;
        draw::FillRoundRect(ui, ab, 12.0f, Theme::BG_CARD_TINT);
        draw::DrawRoundRect(ui, ab, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

        const std::wstring providerLabel = AuthManager::ProviderDisplayName(authSession_.provider);
        const float provW = (std::clamp)(
            draw::MeasureTextWidth(ui, providerLabel, ui.fontBadge, 140.0f) + 18.0f,
            58.0f,
            134.0f);
        const D2D1_RECT_F provPill = D2D1::RectF(
            ab.right - 12.0f - provW,
            ab.top + 6.0f,
            ab.right - 12.0f,
            ab.top + 24.0f);

        D2D1_COLOR_F provBg = Theme::LOCK36_PILL_BG;
        D2D1_COLOR_F provBd = Theme::BORDER_DEFAULT;
        D2D1_COLOR_F provTx = Theme::LOCK36_PILL_TEXT;
        if (authSession_.provider == AuthProvider::Local) {
            provBg = Theme::HEADER_PILL_BG;
            provBd = Theme::HEADER_PILL_BORDER;
            provTx = Theme::HEADER_PILL_TEXT;
        } else if (authSession_.provider == AuthProvider::Discord) {
            provBg = Theme::WithAlpha(Theme::AUTH36_DISCORD_BG, 0.12f);
            provBd = Theme::WithAlpha(Theme::AUTH36_DISCORD_BG, 0.35f);
            provTx = Theme::AUTH36_DISCORD_BG;
        } else if (authSession_.provider == AuthProvider::Google) {
            provBg = Theme::DNS_GG_BG;
            provBd = Theme::BORDER_ACTIVE;
            provTx = Theme::AUTH36_GOOGLE_BLUE;
        }

        draw::DrawTextEllipsis(
            ui,
            L"Tài khoản & Phiên đăng nhập",
            cardTitleFmt,
            D2D1::RectF(ab.left + 12.0f, ab.top + 5.0f, provPill.left - 8.0f, ab.top + 25.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        draw::FillRoundRect(ui, provPill, Theme::RADIUS_BADGE, provBg);
        draw::DrawRoundRect(ui, provPill, Theme::RADIUS_BADGE, provBd, 1.0f);
        draw::DrawTextEllipsis(
            ui,
            providerLabel,
            ui.fontBadge,
            D2D1::RectF(provPill.left + 4.0f, provPill.top, provPill.right - 4.0f, provPill.bottom),
            provTx,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const float userRowTop = ab.top + 25.0f;
        const float userRowBot = (std::max)(userRowTop + 16.0f, m.btnOpenLegal.top - 4.0f);
        const float userCy = (userRowTop + userRowBot) * 0.5f;
        const bool isSignedAccount = authSession_.loggedIn &&
                                     authSession_.provider != AuthProvider::Guest &&
                                     authSession_.provider != AuthProvider::None;
        draw::FillCircle(
            ui,
            ab.left + 16.0f,
            userCy,
            3.5f,
            isSignedAccount ? Theme::VSS36_OK_DOT : Theme::LOCK36_PILL_TEXT);

        std::wstring userLine = !authSession_.displayName.empty()
            ? authSession_.displayName
            : (!authSession_.username.empty() ? authSession_.username : std::wstring(L"Chế độ Khách"));
        if (isSignedAccount &&
            !authSession_.username.empty() &&
            authSession_.username != userLine) {
            userLine += L"  (" + authSession_.username + L")";
        }
        draw::DrawTextEllipsis(
            ui,
            userLine,
            btnFmt,
            D2D1::RectF(ab.left + 26.0f, userRowTop, ab.right - 12.0f, userRowBot),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        DrawWhiteSecondaryButton(
            ui,
            m.btnOpenLegal,
            8.0f,
            hover_.kind == HitKind::BtnOpenLegal,
            pressed_.kind == HitKind::BtnOpenLegal,
            true,
            L"Điều khoản & Chính sách",
            btnFmt);

        DrawSoftDangerButton(
            ui,
            m.btnSignOut,
            8.0f,
            hover_.kind == HitKind::BtnSignOut,
            pressed_.kind == HitKind::BtnSignOut,
            true,
            L"Đăng xuất",
            btnFmt);
    }

    // 1. Quản lý Hồ sơ Cấu hình box
    draw::FillRoundRect(ui, m.profileBoxRect, 12.0f, Theme::BG_CARD_TINT);
    draw::DrawRoundRect(ui, m.profileBoxRect, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

    draw::DrawTextEllipsis(
        ui,
        L"Quản lý Hồ sơ Cấu hình",
        cardTitleFmt,
        D2D1::RectF(m.profileBoxRect.left + 12.0f, m.profileBoxRect.top + 6.0f,
                    m.profileBoxRect.right - 12.0f, m.profileBoxRect.top + 24.0f),
        Theme::TITLE_GENZ,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    draw::DrawTextEllipsis(
        ui,
        L"Xuất hoặc nhập nhanh toàn bộ thiết lập Tối ưu, Overdrive & DNS.",
        subFmt,
        D2D1::RectF(m.profileBoxRect.left + 12.0f, m.profileBoxRect.top + 24.0f,
                    m.profileBoxRect.right - 12.0f, m.btnExportProfile.top - 4.0f),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    // Export button (Tactile Ice-Blue)
    {
        const bool hov = !profileBusy_ && hover_.kind == HitKind::BtnExportProfile;
        const bool prs = !profileBusy_ && pressed_.kind == HitKind::BtnExportProfile;
        DrawTactileIceButton(ui, m.btnExportProfile, 9.0f, hov, prs, profileBusy_, brIceBtn_, brIceBtnHover_);
        const D2D1_COLOR_F txtCol = profileBusy_
            ? Theme::TEXT_MUTED
            : ((hov || prs) ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT);
        DrawTextSingleLineTrimmed(
            ui,
            profileBusy_ ? L"Đang xử lý..." : L"Xuất hồ sơ (.json)",
            btnFmt,
            m.btnExportProfile,
            txtCol,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Import button (White secondary)
    DrawWhiteSecondaryButton(
        ui,
        m.btnImportProfile,
        9.0f,
        !profileBusy_ && hover_.kind == HitKind::BtnImportProfile,
        !profileBusy_ && pressed_.kind == HitKind::BtnImportProfile,
        !profileBusy_,
        L"Nhập hồ sơ (.json)",
        btnFmt);

    // 2. Thông tin Máy tính & Bộ nhớ VSS
    DrawTextSingleLineTrimmed(
        ui,
        L"Thông tin Máy tính & Bộ nhớ VSS",
        secFmt,
        D2D1::RectF(m.infoRows[0].left, m.infoHeadingY,
                    m.infoRows[0].right, m.infoHeadingY + 22.0f),
        Theme::TITLE_GENZ);

    for (int i = 0; i < kTelemetryCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const D2D1_RECT_F& r = m.infoRows[idx];
        const float labelW = 92.0f;

        DrawTextSingleLineTrimmed(
            ui,
            kTelemetryLabels[idx],
            ui.fontSmall,
            D2D1::RectF(r.left, r.top, r.left + labelW, r.bottom),
            Theme::TEXT_SECONDARY);

        D2D1_COLOR_F valCol = Theme::TEXT_PRIMARY;
        if (i == 4 && drive_.valid && drive_.freeGB < 10.0) {
            valCol = Theme::RISK_WARN_TEXT;
        } else if (i == 5 && vssStorageSummary_.find(L"Chưa cấp") != std::wstring::npos) {
            valCol = Theme::RISK_WARN_TEXT;
        }

        draw::DrawTextEllipsis(
            ui,
            telemetryValues_[idx],
            btnFmt,
            D2D1::RectF(r.left + labelW + 6.0f, r.top, r.right, r.bottom),
            valCol,
            DWRITE_TEXT_ALIGNMENT_TRAILING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
    }

    // Compact button: Cấp 10% ổ C cho VSS
    {
        const bool canAlloc = !repairingVss_ && !creatingPoint_ && !deletingPoints_;
        const bool hov = canAlloc && hover_.kind == HitKind::BtnAllocateVss10;
        const bool prs = canAlloc && pressed_.kind == HitKind::BtnAllocateVss10;
        DrawWhiteSecondaryButton(
            ui,
            m.btnAllocateVss10,
            8.0f,
            hov,
            prs,
            canAlloc,
            repairingVss_ ? L"Đang cấu hình VSS..." : L"Cấp 10% ổ C cho VSS",
            btnFmt);
    }

    // 3. Cụm công cụ nhanh (bottom 3 buttons)
    draw::DrawLine(
        ui,
        m.leftCard.left + 16.0f,
        m.toolsDividerY,
        m.leftCard.right - 16.0f,
        m.toolsDividerY,
        Theme::ROW_DIVIDER,
        1.0f);

    // Dọn rác nhanh (Tactile Ice-Blue)
    {
        const bool hov = !cleaningTemp_ && hover_.kind == HitKind::BtnQuickClean;
        const bool prs = !cleaningTemp_ && pressed_.kind == HitKind::BtnQuickClean;
        DrawTactileIceButton(ui, m.btnQuickClean, 9.0f, hov, prs, cleaningTemp_, brIceBtn_, brIceBtnHover_);

        const std::wstring_view lbl = cleaningTemp_ ? L"Đang dọn..." : L"Dọn rác nhanh";
        const D2D1_COLOR_F txtCol = cleaningTemp_
            ? Theme::TEXT_MUTED
            : ((hov || prs) ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT);
        const float cy = (m.btnQuickClean.top + m.btnQuickClean.bottom) * 0.5f;
        const D2D1_RECT_F icoR = D2D1::RectF(m.btnQuickClean.left + 8.0f, cy - 6.0f,
                                             m.btnQuickClean.left + 20.0f, cy + 6.0f);
        icons::DrawSparkleMini(ui, icoR, cleaningTemp_ ? Theme::TEXT_MUTED : Theme::TURBO_PURGE_ICE_ICON);
        DrawTextSingleLineTrimmed(
            ui,
            lbl,
            btnFmt,
            D2D1::RectF(icoR.right + 3.0f, m.btnQuickClean.top, m.btnQuickClean.right - 6.0f, m.btnQuickClean.bottom),
            txtCol,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    DrawWhiteSecondaryButton(
        ui,
        m.btnOpenConfig,
        9.0f,
        hover_.kind == HitKind::BtnOpenConfig,
        pressed_.kind == HitKind::BtnOpenConfig,
        true,
        L"Mở cấu hình",
        btnFmt);

    DrawSoftDangerButton(
        ui,
        m.btnRestoreDefaults,
        9.0f,
        hover_.kind == HitKind::BtnRestoreDefaults,
        pressed_.kind == HitKind::BtnRestoreDefaults,
        true,
        L"Khôi phục mặc định",
        btnFmt);
}

void SettingsView::RenderLeftSubTabLogs(const UiResources& ui, const LayoutMetrics& m) const {
    IDWriteTextFormat* secFmt = fontSection135Semi_ ? fontSection135Semi_ : ui.fontCardTitle;
    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;

    DrawTextSingleLineTrimmed(
        ui,
        L"Nhật ký & Chẩn đoán",
        secFmt,
        D2D1::RectF(m.logHeaderRect.left, m.logHeaderRect.top, m.logHeaderRect.right - 76.0f, m.logHeaderRect.bottom),
        Theme::TITLE_GENZ);

    const std::wstring countStr = std::to_wstring(logLines_.size()) + L" dòng";
    const D2D1_RECT_F badgeR = D2D1::RectF(m.logHeaderRect.right - 72.0f, m.logHeaderRect.top + 1.0f,
                                           m.logHeaderRect.right, m.logHeaderRect.bottom - 1.0f);
    draw::DrawPastelBadge(
        ui,
        badgeR,
        countStr,
        Theme::HEADER_PILL_BG,
        Theme::HEADER_PILL_BORDER,
        Theme::HEADER_PILL_TEXT,
        Theme::RADIUS_BADGE);

    // Scrollable Log Box (#F7FAFE LOG_BG, 1px LOG_BORDER)
    draw::FillRoundRect(ui, m.logBoxFrame, 12.0f, Theme::LOG_BG);

    const float logScrollY = logScroll_.SnappedY(ui.dpiScale);
    ui.rt->PushAxisAlignedClip(m.logViewport, D2D1_ANTIALIAS_MODE_ALIASED);
    {
        draw::ScopedScrollTextMode scrollMode(ui, logScroll_.IsAnimating());
        const UiResources scrollUi = scrollMode.MakeUi(ui);

        if (logLines_.empty()) {
            const float cy = (m.logViewport.top + m.logViewport.bottom) * 0.5f;
            DrawTextSingleLineTrimmed(
                scrollUi,
                L"Chưa có dữ liệu nhật ký hệ thống.",
                fontRow13Semi_ ? fontRow13Semi_ : scrollUi.fontBody,
                D2D1::RectF(m.logViewport.left + 8.0f, cy - 16.0f, m.logViewport.right - 8.0f, cy + 4.0f),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DrawTextSingleLineTrimmed(
                scrollUi,
                L"Nhấn \"Làm mới log\" để nạp nhật ký mới nhất.",
                scrollUi.fontSmall,
                D2D1::RectF(m.logViewport.left + 8.0f, cy + 6.0f, m.logViewport.right - 8.0f, cy + 24.0f),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            IDWriteTextFormat* logFmt = fontLogMono115_ ? fontLogMono115_ : scrollUi.fontSmall;
            for (size_t i = 0; i < logLines_.size(); ++i) {
                const float top = m.logViewport.top + static_cast<float>(i) * kLogLineH - logScrollY;
                const float bot = top + kLogLineH;
                if (bot < m.logViewport.top || top > m.logViewport.bottom) {
                    continue;
                }
                const D2D1_COLOR_F lineCol = ClassifyLogLineColor(logLines_[i]);
                DrawTextSingleLineTrimmed(
                    scrollUi,
                    logLines_[i],
                    logFmt,
                    D2D1::RectF(m.logViewport.left + 2.0f, top, m.logViewport.right - 2.0f, bot),
                    lineCol);
            }
        }

        if (brLogBottomFade_ && m.logMaxScroll > 0.5f) {
            const float rem = m.logMaxScroll - logScrollY;
            if (rem > 1.0f) {
                const float strength = (std::clamp)(rem / kBottomFadeH, 0.0f, 1.0f) *
                                       (std::clamp)(scrollUi.contentAlpha, 0.0f, 1.0f);
                if (strength > 0.005f) {
                    const D2D1_RECT_F fadeR = D2D1::RectF(
                        m.logViewport.left,
                        (std::max)(m.logViewport.top, m.logViewport.bottom - kBottomFadeH),
                        m.logViewport.right,
                        m.logViewport.bottom);
                    brLogBottomFade_->SetStartPoint(D2D1::Point2F(fadeR.left, fadeR.top));
                    brLogBottomFade_->SetEndPoint(D2D1::Point2F(fadeR.left, fadeR.bottom));
                    brLogBottomFade_->SetOpacity(strength);
                    scrollUi.rt->FillRectangle(fadeR, brLogBottomFade_);
                }
            }
        }
    }

    ui.rt->PopAxisAlignedClip();

    D2D1_RECT_F snappedLogThumb = m.logScrollThumb;
    if (m.logMaxScroll > 0.5f) {
        const float trackH = (std::max)(1.0f, m.logScrollTrack.bottom - m.logScrollTrack.top);
        const float thumbH = (std::max)(24.0f, m.logScrollThumb.bottom - m.logScrollThumb.top);
        const float ratio = (std::clamp)(logScrollY / m.logMaxScroll, 0.0f, 1.0f);
        const float thumbTop = m.logScrollTrack.top + (trackH - thumbH) * ratio;
        snappedLogThumb = D2D1::RectF(m.logScrollTrack.left, thumbTop, m.logScrollTrack.right, thumbTop + thumbH);
    }
    RenderScrollbar(ui, snappedLogThumb, m.logMaxScroll, draggingLogScrollbar_,
                    hover_.kind == HitKind::LogScrollbarThumb);
    draw::DrawRoundRect(ui, m.logBoxFrame, 12.0f, Theme::LOG_BORDER, 1.0f);

    // Bottom 3 Log Buttons
    {
        const bool hov = hover_.kind == HitKind::BtnRefreshLogs;
        const bool prs = pressed_.kind == HitKind::BtnRefreshLogs;
        DrawTactileIceButton(ui, m.btnRefreshLogs, 9.0f, hov, prs, false, brIceBtn_, brIceBtnHover_);
        DrawTextSingleLineTrimmed(
            ui,
            L"Làm mới log",
            btnFmt,
            m.btnRefreshLogs,
            (hov || prs) ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    DrawWhiteSecondaryButton(
        ui,
        m.btnOpenLogsFolder,
        9.0f,
        hover_.kind == HitKind::BtnOpenLogsFolder,
        pressed_.kind == HitKind::BtnOpenLogsFolder,
        true,
        L"Mở thư mục log",
        btnFmt);

    DrawSoftDangerButton(
        ui,
        m.btnClearLogsAndCache,
        9.0f,
        hover_.kind == HitKind::BtnClearLogsAndCache,
        pressed_.kind == HitKind::BtnClearLogsAndCache,
        true,
        L"Xóa sạch log & cache",
        btnFmt);
}

void SettingsView::RenderLeftSubTabUpdates(const UiResources& ui, const LayoutMetrics& m) const {
    IDWriteTextFormat* hdrFmt = fontCardHeader15Bold_ ? fontCardHeader15Bold_ : ui.fontCardTitle;
    IDWriteTextFormat* titleFmt = fontCardTitle125Semi_ ? fontCardTitle125Semi_ : ui.fontBody;
    IDWriteTextFormat* subFmt = fontCardSub105_ ? fontCardSub105_ : ui.fontBadge;
    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    IDWriteTextFormat* badgeFmt = fontBadge11Bold_ ? fontBadge11Bold_ : ui.fontBadge;

    // 1. Hero Card: Cập nhật ứng dụng + VOLT Engine v3.0.0 + Live Status
    {
        const D2D1_RECT_F& hc = m.updateHeroCard;
        draw::FillRoundRect(ui, hc, 12.0f, Theme::BG_CARD_TINT);
        draw::DrawRoundRect(ui, hc, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

        const D2D1_RECT_F icoBox = D2D1::RectF(
            hc.left + 14.0f, hc.top + 14.0f,
            hc.left + 48.0f, hc.top + 48.0f);
        draw::FillRoundRect(ui, icoBox, 9.0f, Theme::ICON_BOX_BG);
        draw::DrawRoundRect(ui, icoBox, 9.0f, Theme::ICON_BOX_BORDER, 1.0f);
        DrawCachedRefreshArrow(
            ui,
            refreshGeo_,
            (icoBox.left + icoBox.right) * 0.5f,
            (icoBox.top + icoBox.bottom) * 0.5f,
            7.0f,
            1.65f,
            Theme::VERTICAL_BAR_ACTIVE,
            roundStrokeStyle_);

        // Live status pill (top-right)
        std::wstring_view pillLbl = L"Bản mới nhất";
        D2D1_COLOR_F pillBg = Theme::STATUS_OK_BG;
        D2D1_COLOR_F pillBd = Theme::BTN_OK_BORDER;
        D2D1_COLOR_F pillTx = Theme::STATUS_OK;
        D2D1_COLOR_F pillDot = Theme::VSS36_OK_DOT;

        if (updateChecking_) {
            pillLbl = L"Đang kiểm tra...";
            pillBg = Theme::HEADER_PILL_BG;
            pillBd = Theme::HEADER_PILL_BORDER;
            pillTx = Theme::HEADER_PILL_TEXT;
            pillDot = Theme::ACCENT_PRIMARY;
        } else if (updateAvailable_) {
            pillLbl = L"Có bản mới";
            pillBg = Theme::STATUS_OK_BG;
            pillBd = Theme::BTN_OK_BORDER;
            pillTx = Theme::STATUS_OK;
            pillDot = Theme::VSS36_OK_DOT;
        } else if (updateUnconfigured_) {
            pillLbl = L"Chưa cấu hình";
            pillBg = Theme::RISK_WARN_BG;
            pillBd = Theme::VSS_BADGE_BORDER;
            pillTx = Theme::VSS36_MISSING_TEXT;
            pillDot = Theme::VSS36_MISSING_TEXT;
        }

        const float pillW = (std::clamp)(
            draw::MeasureTextWidth(ui, pillLbl, ui.fontBadge, 140.0f) + 26.0f,
            82.0f,
            138.0f);
        const D2D1_RECT_F statusPill = D2D1::RectF(
            hc.right - 14.0f - pillW,
            hc.top + 14.0f,
            hc.right - 14.0f,
            hc.top + 36.0f);

        draw::FillRoundRect(ui, statusPill, Theme::RADIUS_BADGE, pillBg);
        draw::DrawRoundRect(ui, statusPill, Theme::RADIUS_BADGE, pillBd, 1.0f);
        const float pillCy = (statusPill.top + statusPill.bottom) * 0.5f;
        draw::FillCircle(ui, statusPill.left + 9.0f, pillCy, 3.0f, pillDot);
        draw::DrawTextEllipsis(
            ui,
            pillLbl,
            ui.fontBadge,
            D2D1::RectF(statusPill.left + 15.0f, statusPill.top, statusPill.right - 5.0f, statusPill.bottom),
            pillTx,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        draw::DrawTextEllipsis(
            ui,
            L"Cập nhật ứng dụng",
            hdrFmt,
            D2D1::RectF(icoBox.right + 10.0f, hc.top + 12.0f, statusPill.left - 8.0f, hc.top + 32.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const std::wstring versionLine =
            std::wstring(kAppBrandName) + L" " + std::wstring(kVoltVersionDisplay);
        draw::DrawTextEllipsis(
            ui,
            versionLine,
            btnFmt,
            D2D1::RectF(icoBox.right + 10.0f, hc.top + 32.0f, hc.right - 14.0f, hc.top + 50.0f),
            Theme::ACCENT_TEXT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        const float divY = hc.top + 60.0f;
        draw::DrawLine(ui, hc.left + 12.0f, divY, hc.right - 12.0f, divY, Theme::DIVIDER_SOFT, 1.0f);

        // Live status strip showing exact statusText from AutoUpdateEngine / MainWindow
        const float stripTop = divY + 10.0f;
        const float stripH = 34.0f;
        const D2D1_RECT_F statusStrip = D2D1::RectF(
            hc.left + 14.0f, stripTop,
            hc.right - 14.0f, stripTop + stripH);
        draw::FillRoundRect(ui, statusStrip, 8.0f, Theme::BG_CARD);
        draw::DrawRoundRect(ui, statusStrip, 8.0f,
                            updateAvailable_ ? Theme::BTN_OK_BORDER : (updateUnconfigured_ ? Theme::VSS_BADGE_BORDER : Theme::BORDER_DEFAULT),
                            1.0f);
        const float scy = (statusStrip.top + statusStrip.bottom) * 0.5f;
        draw::FillCircle(ui, statusStrip.left + 11.0f, scy, 3.5f, pillDot);

        const std::wstring_view liveMsg = updateStatusText_.empty()
            ? std::wstring_view(L"Đang ở phiên bản mới nhất")
            : std::wstring_view(updateStatusText_);
        draw::DrawTextEllipsis(
            ui,
            liveMsg,
            btnFmt,
            D2D1::RectF(statusStrip.left + 21.0f, statusStrip.top, statusStrip.right - 10.0f, statusStrip.bottom),
            updateUnconfigured_ ? Theme::VSS36_MISSING_TEXT : (updateAvailable_ ? Theme::STATUS_OK : Theme::TEXT_PRIMARY),
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        if (updateUnconfigured_) {
            draw::DrawTextEllipsis(
                ui,
                L"Khai báo githubRepo hoặc manifestUrl trong config/update_config.json",
                subFmt,
                D2D1::RectF(hc.left + 14.0f, statusStrip.bottom + 5.0f, hc.right - 14.0f, hc.bottom - 6.0f),
                Theme::VSS36_MISSING_TEXT,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
        } else {
            draw::DrawTextEllipsis(
                ui,
                L"Nguồn phát hành chính thức qua HTTPS + xác thực SHA-256",
                subFmt,
                D2D1::RectF(hc.left + 14.0f, statusStrip.bottom + 5.0f, hc.right - 14.0f, hc.bottom - 6.0f),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
        }
    }

    // 2. Interactive Toggle Card: Tự động kiểm tra cập nhật khi mở ứng dụng
    {
        const D2D1_RECT_F& cardR = m.updateAutoToggleCard;
        const D2D1_RECT_F& badgeR = m.updateAutoToggleBadge;
        const bool isOn = updateAutoCheck_;
        const bool hovered = (activeModal_ == ActiveModal::None && hover_.kind == HitKind::UpdateAutoToggle);

        const D2D1_COLOR_F cardBg = isOn ? Theme::SET32_CARD_ON_BG : Theme::SET32_CARD_OFF_BG;
        const D2D1_COLOR_F cardBd = hovered
            ? Theme::BORDER_ACTIVE
            : (isOn ? Theme::SET32_CARD_ON_BORDER : Theme::BORDER_DEFAULT);
        draw::FillRoundRect(ui, cardR, 11.0f, cardBg);
        draw::DrawRoundRect(ui, cardR, 11.0f, cardBd, 1.0f);

        if (isOn) {
            const float barPadY = (std::min)(9.0f, (cardR.bottom - cardR.top) * 0.18f);
            draw::FillRoundRect(
                ui,
                D2D1::RectF(cardR.left + 2.0f, cardR.top + barPadY,
                            cardR.left + 5.0f, cardR.bottom - barPadY),
                1.5f,
                Theme::VERTICAL_BAR_ACTIVE);
        }

        const float cy = (cardR.top + cardR.bottom) * 0.5f;
        const float textLeft = cardR.left + 14.0f;
        const float textRight = badgeR.left - 10.0f;
        draw::DrawTextEllipsis(
            ui,
            L"Tự động kiểm tra cập nhật khi mở ứng dụng",
            titleFmt,
            D2D1::RectF(textLeft, cy - 17.0f, textRight, cy + 1.0f),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);
        draw::DrawTextEllipsis(
            ui,
            L"Kiểm tra nhẹ ở nền sau khi mở app, im lặng khi ngoại tuyến",
            subFmt,
            D2D1::RectF(textLeft, cy + 1.0f, textRight, cy + 16.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        if (isOn) {
            draw::FillRoundRect(ui, badgeR, kBadgeRadius, Theme::SET32_BADGE_ON_BG);
            DrawTextSingleLineTrimmed(
                ui,
                L"BẬT",
                badgeFmt,
                badgeR,
                Theme::SET32_BADGE_ON_TEXT,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            draw::FillRoundRect(ui, badgeR, kBadgeRadius, Theme::SET32_BADGE_OFF_BG);
            draw::DrawRoundRect(ui, badgeR, kBadgeRadius, Theme::SET32_BADGE_OFF_BORDER, 1.0f);
            DrawTextSingleLineTrimmed(
                ui,
                L"TẮT",
                badgeFmt,
                badgeR,
                Theme::SET32_BADGE_OFF_TEXT,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }

    // 3. Action Row: Kiểm tra cập nhật ngay (full-width)
    {
        const bool canCheck = !updateChecking_;
        const bool hov = canCheck && hover_.kind == HitKind::BtnCheckUpdatesNow;
        const bool prs = canCheck && pressed_.kind == HitKind::BtnCheckUpdatesNow;
        const std::wstring_view lbl = updateChecking_ ? L"Đang kiểm tra..." : L"Kiểm tra cập nhật ngay";

        if (canCheck) {
            ID2D1LinearGradientBrush* br = (hov || prs) ? brPrimaryCyanHover_ : brPrimaryCyan_;
            FillRoundRectCachedHoriz(ui, br, m.btnCheckUpdatesNow, 9.0f, Theme::ACCENT_PRIMARY);
            const float bcy = (m.btnCheckUpdatesNow.top + m.btnCheckUpdatesNow.bottom) * 0.5f;
            const float bcx = (m.btnCheckUpdatesNow.left + m.btnCheckUpdatesNow.right) * 0.5f;
            const float icoCx = (std::max)(m.btnCheckUpdatesNow.left + 18.0f, bcx - 84.0f);
            DrawCachedRefreshArrow(ui, refreshGeo_, icoCx, bcy, 5.2f, 1.45f, Theme::TEXT_ON_ACCENT, roundStrokeStyle_);
            draw::DrawTextEllipsis(
                ui,
                lbl,
                btnFmt,
                D2D1::RectF(m.btnCheckUpdatesNow.left + 16.0f, m.btnCheckUpdatesNow.top, m.btnCheckUpdatesNow.right, m.btnCheckUpdatesNow.bottom),
                Theme::TEXT_ON_ACCENT,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
        } else {
            draw::FillRoundRect(ui, m.btnCheckUpdatesNow, 9.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, m.btnCheckUpdatesNow, 9.0f, Theme::BORDER_DEFAULT, 1.0f);
            draw::DrawTextEllipsis(
                ui,
                lbl,
                btnFmt,
                m.btnCheckUpdatesNow,
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
        }
    }

    // 4. Compact Integrity & Safety Summary Card
    {
        const D2D1_RECT_F& ic = m.updateInfoCard;
        draw::FillRoundRect(ui, ic, 12.0f, Theme::BG_CARD_TINT);
        draw::DrawRoundRect(ui, ic, 12.0f, Theme::BORDER_DEFAULT, 1.0f);

        const float hCy = ic.top + 20.0f;
        icons::DrawShieldCheckMini(
            ui,
            D2D1::RectF(ic.left + 13.0f, hCy - 6.5f, ic.left + 26.0f, hCy + 6.5f),
            Theme::RISK_SAFE_ICON);
        draw::DrawTextEllipsis(
            ui,
            L"Cơ chế cập nhật an toàn của Sora Utility",
            titleFmt,
            D2D1::RectF(ic.left + 32.0f, ic.top + 10.0f, ic.right - 12.0f, ic.top + 30.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false);

        static constexpr std::array<std::wstring_view, 3> kUpdateNotes = {
            L"Xác thực mã băm SHA-256 (CNG) & tệp PE trước khi thay thế",
            L"Tự sao lưu bản cũ (.bak) và hoàn tác tự động nếu gặp lỗi",
            L"Giữ nguyên cấu hình cá nhân và kho khôi phục Sora Hybrid VSS"
        };

        const float listTop = ic.top + 36.0f;
        const float listBot = ic.bottom - 10.0f;
        const float step = (std::max)(18.0f, (listBot - listTop) / 3.0f);
        for (size_t i = 0; i < kUpdateNotes.size(); ++i) {
            const float rt = listTop + static_cast<float>(i) * step;
            const float rb = rt + step;
            const float rcy = (rt + rb) * 0.5f;
            draw::FillCircle(ui, ic.left + 19.0f, rcy, 2.3f, Theme::VERTICAL_BAR_ACTIVE);
            draw::DrawTextEllipsis(
                ui,
                kUpdateNotes[i],
                subFmt,
                D2D1::RectF(ic.left + 28.0f, rt, ic.right - 12.0f, rb),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false);
        }
    }
}

void SettingsView::RenderRestorePointsCard(const UiResources& ui, const LayoutMetrics& m) const {
    RenderElevatedCard(ui, m.vssCard, kCardRadius);

    IDWriteTextFormat* titleFmt = fontTitle18Bold_ ? fontTitle18Bold_ : ui.fontTitle;
    DrawTextSingleLineTrimmed(
        ui,
        L"Tạo khôi phục",
        titleFmt,
        m.vssTitleRect,
        Theme::TITLE_GENZ);

    DrawTextSingleLineTrimmed(
        ui,
        L"Tạo và quản lý điểm khôi phục hệ thống Windows trước khi tối ưu sâu",
        ui.fontSmall,
        m.vssSubtitleRect,
        Theme::HEADER_SUBTITLE);

    // Toolbar 1: Search Box (harmonized Phase 32 radius r = 9px)
    {
        const bool searchHov = activeModal_ == ActiveModal::None &&
                               (hover_.kind == HitKind::SearchBox || hover_.kind == HitKind::SearchClear);
        const D2D1_COLOR_F bdCol = searchFocused_
            ? Theme::VERTICAL_BAR_ACTIVE
            : (searchHov ? Theme::SET32_CARD_ON_BORDER : Theme::BORDER_DEFAULT);
        draw::FillRoundRect(ui, m.searchBox, 9.0f, Theme::SET32_CARD_ON_BG);
        draw::DrawRoundRect(ui, m.searchBox, 9.0f, bdCol, searchFocused_ ? 1.4f : 1.0f);

        const float cy = (m.searchBox.top + m.searchBox.bottom) * 0.5f;
        const D2D1_RECT_F glassR = D2D1::RectF(
            m.searchBox.left + 10.0f,
            cy - 6.0f,
            m.searchBox.left + 22.0f,
            cy + 6.0f);
        icons::DrawSearchGlass(ui, glassR, searchFocused_ ? Theme::ACCENT_PRIMARY : Theme::TEXT_MUTED);

        const float textRight = searchQuery_.empty() ? (m.searchBox.right - 8.0f) : (m.searchClearBtn.left - 3.0f);
        const D2D1_RECT_F textR = D2D1::RectF(glassR.right + 7.0f, m.searchBox.top, textRight, m.searchBox.bottom);

        if (searchQuery_.empty()) {
            DrawTextSingleLineTrimmed(ui, L"Tìm kiếm bản sao lưu...", ui.fontSmall, textR, Theme::TEXT_MUTED);
        } else {
            DrawTextSingleLineTrimmed(ui, searchQuery_, ui.fontSmall, textR, Theme::TEXT_PRIMARY);
        }

        if (searchFocused_ && activeModal_ == ActiveModal::None) {
            const float measuredW = searchQuery_.empty()
                ? 0.0f
                : draw::MeasureTextWidth(ui, searchQuery_, ui.fontSmall, (std::max)(10.0f, textR.right - textR.left));
            const float caretX = (std::min)(textR.right - 1.0f, textR.left + measuredW + 1.0f);
            draw::DrawLine(ui, caretX, cy - 7.5f, caretX, cy + 7.5f, Theme::ACCENT_PRIMARY, 1.4f);
        }

        if (!searchQuery_.empty()) {
            const bool clrHov = hover_.kind == HitKind::SearchClear;
            const float ccx = (m.searchClearBtn.left + m.searchClearBtn.right) * 0.5f;
            const float ccy = (m.searchClearBtn.top + m.searchClearBtn.bottom) * 0.5f;
            if (clrHov) {
                draw::FillCircle(ui, ccx, ccy, 8.5f, Theme::BG_SURFACE_HOVER);
            }
            DrawCloseCross(ui, ccx, ccy, clrHov ? Theme::TEXT_PRIMARY : Theme::TEXT_MUTED, roundStrokeStyle_);
        }
    }

    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    const bool vssBusy = creatingPoint_ || deletingPoints_ || repairingVss_;

    // Toolbar 2: Xóa đã chọn
    {
        const bool canDelete = !vssBusy && !selectedSeqs_.empty();
        std::wstring delLabel;
        if (deletingPoints_) {
            delLabel = L"Đang xóa...";
        } else if (!selectedSeqs_.empty()) {
            delLabel = L"Xóa (" + std::to_wstring(selectedSeqs_.size()) + L")";
        } else {
            delLabel = L"Xóa đã chọn";
        }
        DrawSoftDangerButton(
            ui,
            m.btnDeleteSelected,
            9.0f,
            canDelete && hover_.kind == HitKind::BtnDeleteSelected,
            canDelete && pressed_.kind == HitKind::BtnDeleteSelected,
            canDelete || deletingPoints_,
            delLabel,
            btnFmt);
    }

    // Toolbar 3: + Tạo khôi phục (Tactile Ice-Blue -> opens Modal 1)
    {
        const bool hov = !vssBusy && hover_.kind == HitKind::BtnCreatePoint;
        const bool prs = !vssBusy && pressed_.kind == HitKind::BtnCreatePoint;
        DrawTactileIceButton(ui, m.btnCreatePoint, 9.0f, hov, prs, vssBusy, brIceBtn_, brIceBtnHover_);

        const std::wstring_view lbl = creatingPoint_ ? L"Đang tạo..." : L"Tạo khôi phục";
        const D2D1_COLOR_F txtCol = vssBusy
            ? Theme::TEXT_MUTED
            : ((hov || prs) ? Theme::TURBO_PURGE_ICE_HOVER_TEXT : Theme::TURBO_PURGE_ICE_TEXT);
        const float cy = (m.btnCreatePoint.top + m.btnCreatePoint.bottom) * 0.5f;
        const float plusCx = m.btnCreatePoint.left + 14.0f;
        DrawPlusIcon(ui, plusCx, cy, 4.3f, vssBusy ? Theme::TEXT_MUTED : Theme::TURBO_PURGE_ICE_ICON, roundStrokeStyle_);
        DrawTextSingleLineTrimmed(
            ui,
            lbl,
            btnFmt,
            D2D1::RectF(plusCx + 7.0f, m.btnCreatePoint.top, m.btnCreatePoint.right - 6.0f, m.btnCreatePoint.bottom),
            txtCol,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Toolbar 4: Sửa VSS button
    DrawWhiteSecondaryButton(
        ui,
        m.btnRepairVss,
        9.0f,
        !vssBusy && hover_.kind == HitKind::BtnRepairVss,
        !vssBusy && pressed_.kind == HitKind::BtnRepairVss,
        !vssBusy,
        repairingVss_ ? L"Đang sửa..." : L"Sửa VSS",
        btnFmt);

    // Toolbar 5: Refresh icon button (34x36)
    {
        const bool enabled = !loadingList_ && !vssBusy;
        const bool hov = enabled && hover_.kind == HitKind::BtnRefreshList;
        const bool prs = enabled && pressed_.kind == HitKind::BtnRefreshList;
        const D2D1_COLOR_F bg = !enabled
            ? Theme::BG_SURFACE_SUBTLE
            : (prs ? Theme::ACCENT_SOFT_BG : (hov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD));
        const D2D1_COLOR_F bd = (hov || prs) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT;
        const D2D1_COLOR_F ico = !enabled
            ? Theme::TEXT_MUTED
            : ((hov || prs) ? Theme::ACCENT_TEXT : Theme::TURBO_REFRESH_TEXT);

        draw::FillRoundRect(ui, m.btnRefreshList, 9.0f, bg);
        draw::DrawRoundRect(ui, m.btnRefreshList, 9.0f, bd, 1.0f);
        DrawCachedRefreshArrow(
            ui,
            refreshGeo_,
            (m.btnRefreshList.left + m.btnRefreshList.right) * 0.5f,
            (m.btnRefreshList.top + m.btnRefreshList.bottom) * 0.5f,
            6.2f,
            1.6f,
            ico,
            roundStrokeStyle_);
    }

    RenderRestoreTable(ui, m);
}

void SettingsView::RenderRestoreTable(const UiResources& ui, const LayoutMetrics& m) const {
    const float tblR = 11.0f;

    draw::FillRoundRect(ui, m.tableFrame, tblR, Theme::SET32_CARD_ON_BG);

    // Table Header (harmonized Phase 32 soft ice surface) with rounded top corners and crisp flat bottom edge
    draw::FillRoundRect(ui, m.tableHeader, tblR, Theme::SET32_SEG_WRAP_BG);
    const D2D1_COLOR_F hdrFill = draw::ApplyContentAlpha(ui, Theme::SET32_SEG_WRAP_BG);
    if (hdrFill.a > 0.001f) {
        ui.brush->SetColor(hdrFill);
        ui.rt->FillRectangle(
            D2D1::RectF(m.tableHeader.left, m.tableHeader.bottom - tblR, m.tableHeader.right, m.tableHeader.bottom),
            ui.brush);
    }
    draw::DrawLine(
        ui,
        m.tableHeader.left + 1.0f,
        m.tableHeader.bottom,
        m.tableHeader.right - 1.0f,
        m.tableHeader.bottom,
        Theme::ROW_DIVIDER,
        1.0f);

    size_t selectedVisibleCount = 0;
    for (size_t idx : filteredIndices_) {
        if (selectedSeqs_.find(restorePoints_[idx].sequenceNumber) != selectedSeqs_.end()) {
            ++selectedVisibleCount;
        }
    }
    CheckboxState allState = CheckboxState::Unchecked;
    if (!filteredIndices_.empty() && selectedVisibleCount == filteredIndices_.size()) {
        allState = CheckboxState::Checked;
    } else if (selectedVisibleCount > 0) {
        allState = CheckboxState::Indeterminate;
    }
    DrawCheckbox(
        ui,
        m.selectAllCheck,
        allState,
        hover_.kind == HitKind::SelectAllCheckbox,
        roundStrokeStyle_);

    IDWriteTextFormat* tblHdrFmt = fontTblHeader115Semi_ ? fontTblHeader115Semi_ : ui.fontBadge;
    const float hCy = (m.tableHeader.top + m.tableHeader.bottom) * 0.5f;

    DrawCachedMiniTag(ui, tagGeo_, m.colNameX + 7.2f, hCy, Theme::TEXT_SECONDARY, roundStrokeStyle_);
    DrawTextSingleLineTrimmed(
        ui,
        L"Tên bản sao lưu",
        tblHdrFmt,
        D2D1::RectF(m.colNameX + 18.0f, m.tableHeader.top, m.colNameX + m.colNameW - 6.0f, m.tableHeader.bottom),
        Theme::TEXT_SECONDARY);

    DrawMiniCalendarIcon(ui, m.colTimeX + 2.0f, hCy, Theme::TEXT_SECONDARY, roundStrokeStyle_);
    DrawTextSingleLineTrimmed(
        ui,
        L"Thời gian tạo",
        tblHdrFmt,
        D2D1::RectF(m.colTimeX + 18.0f, m.tableHeader.top, m.colTimeX + m.colTimeW - 4.0f, m.tableHeader.bottom),
        Theme::TEXT_SECONDARY);

    icons::DrawShieldCheckMini(
        ui,
        D2D1::RectF(m.colTypeX + 6.0f, hCy - 5.5f, m.colTypeX + 17.0f, hCy + 5.5f),
        Theme::TEXT_SECONDARY);
    DrawTextSingleLineTrimmed(
        ui,
        L"Loại bảo vệ",
        tblHdrFmt,
        D2D1::RectF(m.colTypeX + 21.0f, m.tableHeader.top, m.colTypeX + m.colTypeW - 2.0f, m.tableHeader.bottom),
        Theme::TEXT_SECONDARY);

    DrawCachedRefreshArrow(ui, refreshGeo_, m.colActionX + 18.0f, hCy, 4.6f, 1.25f, Theme::TEXT_SECONDARY, roundStrokeStyle_);
    DrawTextSingleLineTrimmed(
        ui,
        L"Thao tác",
        tblHdrFmt,
        D2D1::RectF(m.colActionX + 28.0f, m.tableHeader.top, m.colActionX + m.colActionW - 4.0f, m.tableHeader.bottom),
        Theme::TEXT_SECONDARY);

    // Scrollable Table Body (clipped with ALIASED mode + ScopedScrollTextMode — ZERO PushLayer!)
    const float snappedTableY = scroll_.SnappedY(ui.dpiScale);
    const float tableDy = scroll_.CurrentY() - snappedTableY;
    ui.rt->PushAxisAlignedClip(m.tableBodyViewport, D2D1_ANTIALIAS_MODE_ALIASED);
    {
        draw::ScopedScrollTextMode scrollMode(ui, scroll_.IsAnimating());
        const UiResources scrollUi = scrollMode.MakeUi(ui);

        if (loadingList_ && restorePoints_.empty()) {
            const float cy = (m.tableBodyViewport.top + m.tableBodyViewport.bottom) * 0.5f;
            DrawTextSingleLineTrimmed(
                scrollUi,
                L"Đang tải danh sách điểm khôi phục...",
                fontRow13Semi_ ? fontRow13Semi_ : scrollUi.fontBody,
                D2D1::RectF(m.tableBodyViewport.left + 20.0f, cy - 22.0f, m.tableBodyViewport.right - 20.0f, cy + 2.0f),
                Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DrawTextSingleLineTrimmed(
                scrollUi,
                L"Đang truy vấn Windows Volume Shadow Copy (VSS)",
                scrollUi.fontSmall,
                D2D1::RectF(m.tableBodyViewport.left + 20.0f, cy + 4.0f, m.tableBodyViewport.right - 20.0f, cy + 24.0f),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else if (filteredIndices_.empty()) {
            const float cy = (m.tableBodyViewport.top + m.tableBodyViewport.bottom) * 0.5f;
            const float cx = (m.tableBodyViewport.left + m.tableBodyViewport.right) * 0.5f;
            draw::FillCircle(scrollUi, cx, cy - 34.0f, 20.0f, Theme::ICON_BOX_BG);
            icons::DrawShieldCheckMini(
                scrollUi,
                D2D1::RectF(cx - 9.0f, cy - 43.0f, cx + 9.0f, cy - 25.0f),
                Theme::ICON_STROKE);
            const std::wstring_view emptyTitle = restorePoints_.empty()
                ? L"Chưa có điểm khôi phục nào trên máy."
                : L"Không tìm thấy bản sao lưu phù hợp.";
            const std::wstring_view emptySub = restorePoints_.empty()
                ? L"Nhấn \"Tạo khôi phục\" để tạo điểm sao lưu Windows VSS trước khi tối ưu sâu."
                : L"Thử nhập từ khóa khác hoặc xóa bộ lọc tìm kiếm.";
            DrawTextSingleLineTrimmed(
                scrollUi,
                emptyTitle,
                fontRow13Semi_ ? fontRow13Semi_ : scrollUi.fontBody,
                D2D1::RectF(m.tableBodyViewport.left + 20.0f, cy - 6.0f, m.tableBodyViewport.right - 20.0f, cy + 16.0f),
                Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DrawTextSingleLineTrimmed(
                scrollUi,
                emptySub,
                scrollUi.fontSmall,
                D2D1::RectF(m.tableBodyViewport.left + 20.0f, cy + 18.0f, m.tableBodyViewport.right - 20.0f, cy + 38.0f),
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        } else {
            IDWriteTextFormat* nameFmt = fontRow13Semi_ ? fontRow13Semi_ : scrollUi.fontBody;
            IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : scrollUi.fontSmall;
            const bool vssBusy = creatingPoint_ || deletingPoints_ || repairingVss_;

            for (size_t pos = 0; pos < filteredIndices_.size(); ++pos) {
                D2D1_RECT_F rowR = ComputeTableRowRect(m, pos);
                rowR.top += tableDy;
                rowR.bottom += tableDy;
                if (rowR.bottom < m.tableBodyViewport.top || rowR.top > m.tableBodyViewport.bottom) {
                    continue;
                }

                const RestorePointEntry& entry = restorePoints_[filteredIndices_[pos]];
                const bool isSelected = (selectedSeqs_.find(entry.sequenceNumber) != selectedSeqs_.end());
                const bool rowHovered = (activeModal_ == ActiveModal::None) &&
                    (hover_.index == static_cast<int>(pos)) &&
                    (hover_.kind == HitKind::RowBody || hover_.kind == HitKind::RowCheckbox || hover_.kind == HitKind::RowRestoreBtn);

                if (rowHovered) {
                    const D2D1_COLOR_F hovBg = draw::ApplyContentAlpha(scrollUi, Theme::ROW_HOVER);
                    if (hovBg.a > 0.001f) {
                        scrollUi.brush->SetColor(hovBg);
                        scrollUi.rt->FillRectangle(rowR, scrollUi.brush);
                    }
                } else if (isSelected) {
                    const D2D1_COLOR_F selBg = draw::ApplyContentAlpha(scrollUi, Theme::WithAlpha(Theme::ROW_HOVER, 0.65f));
                    if (selBg.a > 0.001f) {
                        scrollUi.brush->SetColor(selBg);
                        scrollUi.rt->FillRectangle(rowR, scrollUi.brush);
                    }
                }

                if (pos + 1 < filteredIndices_.size()) {
                    draw::DrawLine(
                        scrollUi,
                        rowR.left + 10.0f,
                        rowR.bottom - 0.5f,
                        rowR.right - 10.0f,
                        rowR.bottom - 0.5f,
                        Theme::ROW_DIVIDER,
                        1.0f);
                }

                const D2D1_RECT_F chkR = ComputeRowCheckboxRect(m, rowR);
                DrawCheckbox(
                    scrollUi,
                    chkR,
                    isSelected ? CheckboxState::Checked : CheckboxState::Unchecked,
                    hover_.kind == HitKind::RowCheckbox && hover_.index == static_cast<int>(pos),
                    roundStrokeStyle_);

                const bool isVoltHybridEntry =
                    (entry.protectionType == L"Sora + VSS") || (entry.protectionType == L"Sora App") ||
                    (entry.protectionType == L"VOLT + VSS") || (entry.protectionType == L"VOLT App");
                const bool isOrphanVss = !entry.vssValid && !isVoltHybridEntry;

                const std::wstring_view descText = entry.description.empty()
                    ? std::wstring_view(L"Điểm khôi phục hệ thống")
                    : std::wstring_view(entry.description);
                if (!isOrphanVss) {
                    draw::DrawTextEllipsis(
                        scrollUi,
                        descText,
                        nameFmt,
                        D2D1::RectF(m.colNameX + 2.0f, rowR.top, m.colNameX + m.colNameW - 10.0f, rowR.bottom),
                        Theme::TEXT_PRIMARY,
                        DWRITE_TEXT_ALIGNMENT_LEADING,
                        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                        false);
                } else {
                    draw::DrawTextEllipsis(
                        scrollUi,
                        descText,
                        nameFmt,
                        D2D1::RectF(m.colNameX + 2.0f, rowR.top + 5.0f, m.colNameX + m.colNameW - 10.0f, rowR.top + 27.0f),
                        Theme::TEXT_PRIMARY,
                        DWRITE_TEXT_ALIGNMENT_LEADING,
                        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                        false);
                    IDWriteTextFormat* warnSubFmt = fontCardSub105_ ? fontCardSub105_ : scrollUi.fontBadge;
                    draw::DrawTextEllipsis(
                        scrollUi,
                        L"Dữ liệu ảnh đĩa đã bị xóa — không thể khôi phục",
                        warnSubFmt,
                        D2D1::RectF(m.colNameX + 2.0f, rowR.top + 27.0f, m.colNameX + m.colNameW - 10.0f, rowR.bottom - 5.0f),
                        Theme::VSS36_MISSING_TEXT,
                        DWRITE_TEXT_ALIGNMENT_LEADING,
                        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                        false);
                }

                const std::wstring_view timeText = entry.creationTimeFormatted.empty()
                    ? std::wstring_view(L"—")
                    : std::wstring_view(entry.creationTimeFormatted);
                DrawTextSingleLineTrimmed(
                    scrollUi,
                    timeText,
                    scrollUi.fontSmall,
                    D2D1::RectF(m.colTimeX + 2.0f, rowR.top, m.colTimeX + m.colTimeW - 6.0f, rowR.bottom),
                    Theme::TEXT_SECONDARY);

                {
                    const float rcy = (rowR.top + rowR.bottom) * 0.5f;
                    const float pillH = 22.0f;
                    if (!isOrphanVss) {
                        D2D1_COLOR_F pillBg = Theme::VSS45_PILL_WIN_VSS_BG;
                        std::wstring_view typeLabel = L"Windows VSS";
                        if (entry.protectionType == L"Sora + VSS" || entry.protectionType == L"VOLT + VSS") {
                            pillBg = Theme::VSS45_PILL_VOLT_VSS_BG;
                            typeLabel = L"Sora + VSS";
                        } else if (entry.protectionType == L"Sora App" || entry.protectionType == L"VOLT App") {
                            pillBg = Theme::VSS45_PILL_VOLT_APP_BG;
                            typeLabel = L"Sora App";
                        } else if (entry.protectionType == L"Windows VSS") {
                            pillBg = Theme::VSS45_PILL_WIN_VSS_BG;
                            typeLabel = L"Windows VSS";
                        } else if (entry.isVoltCreated) {
                            pillBg = Theme::VSS45_PILL_VOLT_APP_BG;
                            typeLabel = entry.protectionType.empty()
                                ? std::wstring_view(L"Sora App")
                                : std::wstring_view(entry.protectionType);
                        } else if (!entry.protectionType.empty()) {
                            pillBg = Theme::VSS45_PILL_WIN_VSS_BG;
                            typeLabel = entry.protectionType;
                        }

                        const float pillW = (std::min)(108.0f, m.colTypeW - 10.0f);
                        const float pillX = m.colTypeX + (m.colTypeW - pillW) * 0.5f;
                        const D2D1_RECT_F pillR = D2D1::RectF(pillX, rcy - pillH * 0.5f, pillX + pillW, rcy + pillH * 0.5f);
                        draw::FillRoundRect(scrollUi, pillR, pillH * 0.5f, pillBg);
                        IDWriteTextFormat* badgeFmt = fontBadge11Bold_ ? fontBadge11Bold_ : scrollUi.fontBadge;
                        draw::DrawTextEllipsis(
                            scrollUi,
                            typeLabel,
                            badgeFmt,
                            D2D1::RectF(pillR.left + 6.0f, pillR.top, pillR.right - 6.0f, pillR.bottom),
                            Theme::VSS45_PILL_TEXT,
                            DWRITE_TEXT_ALIGNMENT_CENTER,
                            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                            false);
                    } else {
                        const float pillW = (std::min)(114.0f, m.colTypeW - 8.0f);
                        const float pillX = m.colTypeX + (m.colTypeW - pillW) * 0.5f;
                        const D2D1_RECT_F pillR = D2D1::RectF(pillX, rcy - pillH * 0.5f, pillX + pillW, rcy + pillH * 0.5f);
                        draw::FillRoundRect(scrollUi, pillR, Theme::RADIUS_BADGE, Theme::RISK_WARN_BG);
                        draw::DrawRoundRect(scrollUi, pillR, Theme::RADIUS_BADGE, Theme::VSS_BADGE_BORDER, 1.0f);
                        draw::FillCircle(scrollUi, pillR.left + 9.0f, rcy, 3.0f, Theme::VSS36_MISSING_TEXT);
                        const std::wstring_view missLbl = entry.vssStatusLabel.empty()
                            ? std::wstring_view(L"Thiếu tệp VSS")
                            : std::wstring_view(entry.vssStatusLabel);
                        draw::DrawTextEllipsis(
                            scrollUi,
                            missLbl,
                            scrollUi.fontBadge,
                            D2D1::RectF(pillR.left + 15.0f, pillR.top, pillR.right - 5.0f, pillR.bottom),
                            Theme::VSS36_MISSING_TEXT,
                            DWRITE_TEXT_ALIGNMENT_LEADING,
                            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                            false);
                    }
                }

                const D2D1_RECT_F restBtn = ComputeRowRestoreBtnRect(m, rowR);
                const bool btnHov = !vssBusy && hover_.kind == HitKind::RowRestoreBtn && hover_.index == static_cast<int>(pos);
                const bool btnPrs = !vssBusy && pressed_.kind == HitKind::RowRestoreBtn && pressed_.index == static_cast<int>(pos);
                if (!isOrphanVss) {
                    DrawWhiteSecondaryButton(scrollUi, restBtn, 8.0f, btnHov, btnPrs, !vssBusy, L"Khôi phục", btnFmt);
                } else {
                    const D2D1_COLOR_F bg = vssBusy
                        ? Theme::BG_SURFACE_SUBTLE
                        : ((btnHov || btnPrs) ? Theme::RISK_WARN_BG : Theme::BG_CARD);
                    const D2D1_COLOR_F bd = vssBusy ? Theme::BORDER_DEFAULT : Theme::VSS_BADGE_BORDER;
                    const D2D1_COLOR_F tx = vssBusy
                        ? Theme::TEXT_MUTED
                        : ((btnHov || btnPrs) ? Theme::VSS36_MISSING_TEXT : Theme::TEXT_SECONDARY);
                    draw::FillRoundRect(scrollUi, restBtn, 8.0f, bg);
                    draw::DrawRoundRect(scrollUi, restBtn, 8.0f, bd, 1.0f);
                    DrawTextSingleLineTrimmed(
                        scrollUi,
                        L"Khôi phục",
                        btnFmt,
                        restBtn,
                        tx,
                        DWRITE_TEXT_ALIGNMENT_CENTER,
                        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                }
            }
        }

        if (brBottomFade_ && m.maxScroll > 0.5f) {
            const float rem = m.maxScroll - snappedTableY;
            if (rem > 1.0f) {
                const float strength = (std::clamp)(rem / kBottomFadeH, 0.0f, 1.0f) *
                                       (std::clamp)(scrollUi.contentAlpha, 0.0f, 1.0f);
                if (strength > 0.005f) {
                    const D2D1_RECT_F fadeR = D2D1::RectF(
                        m.tableBodyViewport.left,
                        (std::max)(m.tableBodyViewport.top, m.tableBodyViewport.bottom - kBottomFadeH),
                        m.tableBodyViewport.right,
                        m.tableBodyViewport.bottom);
                    brBottomFade_->SetStartPoint(D2D1::Point2F(fadeR.left, fadeR.top));
                    brBottomFade_->SetEndPoint(D2D1::Point2F(fadeR.left, fadeR.bottom));
                    brBottomFade_->SetOpacity(strength);
                    scrollUi.rt->FillRectangle(fadeR, brBottomFade_);
                }
            }
        }
    }

    ui.rt->PopAxisAlignedClip();

    D2D1_RECT_F snappedTableThumb = m.scrollThumbRect;
    if (m.maxScroll > 0.5f) {
        const float trackH = (std::max)(16.0f, m.scrollTrackRect.bottom - m.scrollTrackRect.top);
        const float thumbH = (std::max)(28.0f, m.scrollThumbRect.bottom - m.scrollThumbRect.top);
        const float ratio = (std::clamp)(snappedTableY / m.maxScroll, 0.0f, 1.0f);
        const float thumbTop = m.scrollTrackRect.top + (trackH - thumbH) * ratio;
        snappedTableThumb = D2D1::RectF(
            m.scrollTrackRect.left, thumbTop, m.scrollTrackRect.right, thumbTop + thumbH);
    }
    RenderScrollbar(ui, snappedTableThumb, m.maxScroll, draggingScrollbar_,
                    hover_.kind == HitKind::ScrollbarThumb);
    draw::DrawRoundRect(ui, m.tableFrame, tblR, Theme::BORDER_DEFAULT, 1.0f);
}

void SettingsView::RenderScrollbar(const UiResources& ui,
                                   const D2D1_RECT_F& thumbRect,
                                   float maxScroll,
                                   bool dragging,
                                   bool hovered) const {
    if (maxScroll <= 0.5f) {
        return;
    }
    const bool expanded = dragging || hovered;
    const float w = expanded ? kScrollbarHoverW : kScrollbarW;
    const D2D1_RECT_F drawR = D2D1::RectF(
        thumbRect.right - w,
        thumbRect.top,
        thumbRect.right,
        thumbRect.bottom);
    const D2D1_COLOR_F col = dragging
        ? Theme::SCROLL_THUMB_DRAG
        : (hovered ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
    draw::FillRoundRect(ui, drawR, w * 0.5f, col);
}

void SettingsView::RenderActiveModal(const UiResources& ui,
                                     const D2D1_RECT_F& bounds,
                                     const LayoutMetrics& m) const {
    // Solid translucent light scrim (Theme::MODAL_SCRIM_LIGHT — ZERO PushLayer!)
    const D2D1_COLOR_F scrimCol = draw::ApplyContentAlpha(ui, Theme::MODAL_SCRIM_LIGHT);
    if (scrimCol.a > 0.001f) {
        ui.brush->SetColor(scrimCol);
        ui.rt->FillRectangle(bounds, ui.brush);
    }

    switch (activeModal_) {
        case ActiveModal::CreateRestore:
            RenderCreateRestoreModal(ui, m);
            break;
        case ActiveModal::ConfirmRestore:
            RenderConfirmRestoreModal(ui, m);
            break;
        case ActiveModal::ConfirmDefaults:
            RenderConfirmDefaultsModal(ui, m);
            break;
        case ActiveModal::VssOrphanInfo:
            RenderVssOrphanInfoModal(ui, m);
            break;
        default:
            break;
    }
}

void SettingsView::RenderCreateRestoreModal(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& mr = m.modalRect;
    RenderElevatedCard(ui, mr, 16.0f);

    const float ix = mr.left + 22.0f;
    const float ir = mr.right - 22.0f;

    IDWriteTextFormat* titleFmt = fontModalTitle16Bold_ ? fontModalTitle16Bold_ : ui.fontHeading;
    DrawTextSingleLineTrimmed(
        ui,
        L"Tạo điểm khôi phục mới",
        titleFmt,
        D2D1::RectF(ix, mr.top + 18.0f, ir, mr.top + 42.0f),
        Theme::TITLE_GENZ);

    DrawTextSingleLineTrimmed(
        ui,
        L"Nhập tên gợi nhớ (tiếng Việt không dấu, không ký tự đặc biệt).",
        ui.fontSmall,
        D2D1::RectF(ix, mr.top + 44.0f, ir, mr.top + 64.0f),
        Theme::TEXT_SECONDARY);

    const float divY = mr.top + 76.0f;
    draw::DrawLine(ui, mr.left + 1.0f, divY, mr.right - 1.0f, divY, Theme::DIVIDER_SOFT, 1.0f);

    // Interactive Direct2D text input box
    const bool isValid = !TrimSpaces(createNameInput_).empty();
    const D2D1_COLOR_F inputBorder = isValid ? Theme::ACCENT_PRIMARY : Theme::RISK_DANGER_TEXT;
    draw::FillRoundRect(ui, m.modalInputRect, 10.0f, Theme::BG_CARD);
    draw::DrawRoundRect(ui, m.modalInputRect, 10.0f, inputBorder, 1.5f);

    const D2D1_RECT_F textArea = D2D1::RectF(
        m.modalInputRect.left + 12.0f,
        m.modalInputRect.top + 2.0f,
        m.modalInputRect.right - 12.0f,
        m.modalInputRect.bottom - 2.0f);
    IDWriteTextFormat* inputFmt = fontRow13Semi_ ? fontRow13Semi_ : ui.fontBody;
    const float maxTextW = (std::max)(20.0f, textArea.right - textArea.left);
    const float measuredW = createNameInput_.empty()
        ? 0.0f
        : draw::MeasureTextWidth(ui, createNameInput_, inputFmt, maxTextW);

    if (createSelectAll_ && !createNameInput_.empty()) {
        const float selW = (std::min)(maxTextW, measuredW + 2.0f);
        draw::FillRoundRect(
            ui,
            D2D1::RectF(textArea.left - 2.0f, m.modalInputRect.top + 8.0f,
                        textArea.left + selW, m.modalInputRect.bottom - 8.0f),
            4.0f,
            Theme::ACCENT_SOFT_BG);
    }

    if (createNameInput_.empty()) {
        DrawTextSingleLineTrimmed(
            ui,
            L"Ví dụ: Sora_Utility_Backup",
            ui.fontBody,
            textArea,
            Theme::TEXT_MUTED);
    } else {
        DrawTextSingleLineTrimmed(
            ui,
            createNameInput_,
            inputFmt,
            textArea,
            Theme::TEXT_PRIMARY);
    }

    // Blinking caret ONLY while CreateRestore modal is open
    if (caretVisible_ && !createSelectAll_) {
        const float icy = (m.modalInputRect.top + m.modalInputRect.bottom) * 0.5f;
        const float caretX = (std::min)(textArea.right - 1.0f, textArea.left + measuredW + 1.0f);
        draw::DrawLine(ui, caretX, icy - 9.0f, caretX, icy + 9.0f, Theme::ACCENT_PRIMARY, 1.6f);
    }

    // Live validation status + N/48 counter
    const float statusTop = m.modalInputRect.bottom + 8.0f;
    const float statusBot = statusTop + 20.0f;
    const std::wstring_view statusMsg = isValid
        ? std::wstring_view(L"✓ Tên hợp lệ (không dấu)")
        : std::wstring_view(L"Vui lòng nhập tên điểm khôi phục");
    DrawTextSingleLineTrimmed(
        ui,
        statusMsg,
        ui.fontSmall,
        D2D1::RectF(ix, statusTop, ir - 56.0f, statusBot),
        isValid ? Theme::LOG_OK_TEXT : Theme::LOG_ERR_TEXT);

    const std::wstring lenStr = std::to_wstring(createNameInput_.size()) + L"/" + std::to_wstring(kMaxRestoreNameLen);
    DrawTextSingleLineTrimmed(
        ui,
        lenStr,
        ui.fontSmall,
        D2D1::RectF(ir - 54.0f, statusTop, ir, statusBot),
        (createNameInput_.size() >= kMaxRestoreNameLen) ? Theme::RISK_WARN_TEXT : Theme::TEXT_MUTED,
        DWRITE_TEXT_ALIGNMENT_TRAILING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Bottom 2 buttons: Hủy | Tạo khôi phục ngay (ACCENT_PRIMARY -> PRIMARY_BTN_END_CYAN)
    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    DrawWhiteSecondaryButton(
        ui,
        m.modalCancelRect,
        10.0f,
        hover_.kind == HitKind::ModalCancel,
        pressed_.kind == HitKind::ModalCancel,
        true,
        L"Hủy",
        btnFmt);

    const bool canSubmit = isValid && !creatingPoint_;
    if (canSubmit) {
        ID2D1LinearGradientBrush* br = (hover_.kind == HitKind::ModalConfirm || pressed_.kind == HitKind::ModalConfirm)
            ? brPrimaryCyanHover_
            : brPrimaryCyan_;
        FillRoundRectCachedHoriz(ui, br, m.modalConfirmRect, 10.0f, Theme::ACCENT_PRIMARY);
        DrawTextSingleLineTrimmed(
            ui,
            L"Tạo khôi phục ngay",
            btnFmt,
            m.modalConfirmRect,
            Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    } else {
        draw::FillRoundRect(ui, m.modalConfirmRect, 10.0f, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, m.modalConfirmRect, 10.0f, Theme::BORDER_DEFAULT, 1.0f);
        DrawTextSingleLineTrimmed(
            ui,
            L"Tạo khôi phục ngay",
            btnFmt,
            m.modalConfirmRect,
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

void SettingsView::RenderConfirmRestoreModal(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& mr = m.modalRect;
    RenderElevatedCard(ui, mr, 16.0f);

    const float ix = mr.left + 22.0f;
    const float ir = mr.right - 22.0f;

    const float hdrCy = mr.top + 31.0f;
    icons::DrawWarnTriangleMini(
        ui,
        D2D1::RectF(ix, hdrCy - 8.0f, ix + 16.0f, hdrCy + 8.0f),
        Theme::RISK_WARN_ICON);

    IDWriteTextFormat* titleFmt = fontModalTitle16Bold_ ? fontModalTitle16Bold_ : ui.fontHeading;
    DrawTextSingleLineTrimmed(
        ui,
        L"Xác nhận khôi phục hệ thống",
        titleFmt,
        D2D1::RectF(ix + 24.0f, mr.top + 18.0f, ir, mr.top + 44.0f),
        Theme::TITLE_GENZ);

    const float divY = mr.top + 56.0f;
    draw::DrawLine(ui, mr.left + 1.0f, divY, mr.right - 1.0f, divY, Theme::DIVIDER_SOFT, 1.0f);

    // Backup detail summary box (name, creation time, #seq)
    const D2D1_RECT_F sumBox = D2D1::RectF(ix, divY + 14.0f, ir, divY + 78.0f);
    draw::FillRoundRect(ui, sumBox, 10.0f, Theme::BG_CARD_TINT);
    draw::DrawRoundRect(ui, sumBox, 10.0f, Theme::BORDER_DEFAULT, 1.0f);

    const std::wstring seqBadge = L"#" + std::to_wstring(pendingRestoreEntry_.sequenceNumber);
    const D2D1_RECT_F seqPill = D2D1::RectF(sumBox.right - 66.0f, sumBox.top + 10.0f,
                                            sumBox.right - 12.0f, sumBox.top + 30.0f);
    draw::DrawPastelBadge(
        ui,
        seqPill,
        seqBadge,
        Theme::HEADER_PILL_BG,
        Theme::HEADER_PILL_BORDER,
        Theme::HEADER_PILL_TEXT,
        Theme::RADIUS_BADGE);

    const std::wstring_view descText = pendingRestoreEntry_.description.empty()
        ? std::wstring_view(L"Điểm khôi phục hệ thống")
        : std::wstring_view(pendingRestoreEntry_.description);
    draw::DrawTextEllipsis(
        ui,
        descText,
        fontRow13Semi_ ? fontRow13Semi_ : ui.fontBody,
        D2D1::RectF(sumBox.left + 12.0f, sumBox.top + 9.0f, seqPill.left - 8.0f, sumBox.top + 31.0f),
        Theme::TITLE_GENZ,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    const std::wstring statusLabel = !pendingRestoreEntry_.protectionType.empty()
        ? pendingRestoreEntry_.protectionType
        : (pendingRestoreEntry_.vssValid ? std::wstring(L"Hợp lệ (VSS OK)") : std::wstring(L"Thiếu tệp VSS"));
    const std::wstring timeLine = L"Thời gian tạo: " +
        (pendingRestoreEntry_.creationTimeFormatted.empty() ? std::wstring(L"—") : pendingRestoreEntry_.creationTimeFormatted) +
        L"  •  " + statusLabel;
    draw::DrawTextEllipsis(
        ui,
        timeLine,
        ui.fontSmall,
        D2D1::RectF(sumBox.left + 12.0f, sumBox.top + 35.0f, sumBox.right - 12.0f, sumBox.bottom - 8.0f),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    // Reboot warning text
    draw::DrawTextClipped(
        ui,
        L"Máy tính sẽ tự động khởi động lại để khôi phục về mốc này. Hãy lưu các tệp đang làm việc trước khi tiếp tục.",
        ui.fontBody,
        D2D1::RectF(ix, sumBox.bottom + 14.0f, ir, m.modalCancelRect.top - 12.0f),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
        true);

    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    DrawWhiteSecondaryButton(
        ui,
        m.modalCancelRect,
        10.0f,
        hover_.kind == HitKind::ModalCancel,
        pressed_.kind == HitKind::ModalCancel,
        true,
        L"Hủy",
        btnFmt);

    DrawSoftDangerButton(
        ui,
        m.modalConfirmRect,
        10.0f,
        hover_.kind == HitKind::ModalConfirm,
        pressed_.kind == HitKind::ModalConfirm,
        true,
        L"Khôi phục & Khởi động lại",
        btnFmt);
}

void SettingsView::RenderConfirmDefaultsModal(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& mr = m.modalRect;
    RenderElevatedCard(ui, mr, 16.0f);

    const float ix = mr.left + 22.0f;
    const float ir = mr.right - 22.0f;

    const float hdrCy = mr.top + 31.0f;
    icons::DrawShieldAlertMini(
        ui,
        D2D1::RectF(ix, hdrCy - 8.0f, ix + 16.0f, hdrCy + 8.0f),
        Theme::RISK_DANGER_TEXT);

    IDWriteTextFormat* hdrFmt = fontModalTitle16Bold_ ? fontModalTitle16Bold_ : ui.fontHeading;
    DrawTextSingleLineTrimmed(
        ui,
        L"Khôi phục mặc định toàn bộ?",
        hdrFmt,
        D2D1::RectF(ix + 24.0f, mr.top + 18.0f, ir, mr.top + 44.0f),
        Theme::TITLE_GENZ);

    const float divY = mr.top + 54.0f;
    draw::DrawLine(ui, mr.left + 1.0f, divY, mr.right - 1.0f, divY, Theme::DIVIDER_SOFT, 1.0f);

    const std::wstring confirmBody =
        std::wstring(kAppBrandName) +
        L" sẽ hoàn tác toàn bộ các tối ưu Registry & Dịch vụ đã áp dụng về trạng thái nguyên bản của Windows từ bản sao lưu gốc. Bạn có chắc chắn muốn tiếp tục?";
    draw::DrawTextClipped(
        ui,
        confirmBody,
        ui.fontBody,
        D2D1::RectF(ix, divY + 14.0f, ir, m.modalCancelRect.top - 14.0f),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
        true);

    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    DrawWhiteSecondaryButton(
        ui,
        m.modalCancelRect,
        10.0f,
        hover_.kind == HitKind::ModalCancel,
        pressed_.kind == HitKind::ModalCancel,
        true,
        L"Hủy bỏ",
        btnFmt);

    DrawSoftDangerButton(
        ui,
        m.modalConfirmRect,
        10.0f,
        hover_.kind == HitKind::ModalConfirm,
        pressed_.kind == HitKind::ModalConfirm,
        true,
        L"Xác nhận khôi phục",
        btnFmt);
}

void SettingsView::RenderVssOrphanInfoModal(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& mr = m.modalRect;
    RenderElevatedCard(ui, mr, 16.0f);

    const float ix = mr.left + 22.0f;
    const float ir = mr.right - 22.0f;

    const float hdrCy = mr.top + 31.0f;
    icons::DrawWarnTriangleMini(
        ui,
        D2D1::RectF(ix, hdrCy - 8.0f, ix + 16.0f, hdrCy + 8.0f),
        Theme::VSS36_MISSING_TEXT);

    IDWriteTextFormat* hdrFmt = fontModalTitle16Bold_ ? fontModalTitle16Bold_ : ui.fontHeading;
    draw::DrawTextEllipsis(
        ui,
        L"Thiếu tệp ảnh VSS (Lỗi 0x80042308)",
        hdrFmt,
        D2D1::RectF(ix + 24.0f, mr.top + 18.0f, ir, mr.top + 44.0f),
        Theme::TITLE_GENZ,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    const float divY = mr.top + 56.0f;
    draw::DrawLine(ui, mr.left + 1.0f, divY, mr.right - 1.0f, divY, Theme::DIVIDER_SOFT, 1.0f);

    // Orphan restore point detail box
    const D2D1_RECT_F sumBox = D2D1::RectF(ix, divY + 12.0f, ir, divY + 72.0f);
    draw::FillRoundRect(ui, sumBox, 10.0f, Theme::BG_CARD_TINT);
    draw::DrawRoundRect(ui, sumBox, 10.0f, Theme::VSS_BADGE_BORDER, 1.0f);

    const D2D1_RECT_F warnPill = D2D1::RectF(
        sumBox.right - 104.0f, sumBox.top + 9.0f,
        sumBox.right - 10.0f, sumBox.top + 29.0f);
    draw::FillRoundRect(ui, warnPill, Theme::RADIUS_BADGE, Theme::RISK_WARN_BG);
    draw::DrawRoundRect(ui, warnPill, Theme::RADIUS_BADGE, Theme::VSS_BADGE_BORDER, 1.0f);
    draw::DrawTextEllipsis(
        ui,
        L"Thiếu tệp VSS",
        ui.fontBadge,
        warnPill,
        Theme::VSS36_MISSING_TEXT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    const std::wstring_view descText = pendingRestoreEntry_.description.empty()
        ? std::wstring_view(L"Điểm khôi phục hệ thống")
        : std::wstring_view(pendingRestoreEntry_.description);
    draw::DrawTextEllipsis(
        ui,
        descText,
        fontRow13Semi_ ? fontRow13Semi_ : ui.fontBody,
        D2D1::RectF(sumBox.left + 12.0f, sumBox.top + 8.0f, warnPill.left - 8.0f, sumBox.top + 30.0f),
        Theme::TITLE_GENZ,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    const std::wstring metaLine = L"Thời gian tạo: " +
        (pendingRestoreEntry_.creationTimeFormatted.empty() ? std::wstring(L"—") : pendingRestoreEntry_.creationTimeFormatted) +
        L"  •  #" + std::to_wstring(pendingRestoreEntry_.sequenceNumber);
    draw::DrawTextEllipsis(
        ui,
        metaLine,
        ui.fontSmall,
        D2D1::RectF(sumBox.left + 12.0f, sumBox.top + 33.0f, sumBox.right - 12.0f, sumBox.bottom - 7.0f),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false);

    // Clear 0x80042308 explanation & guidance
    draw::DrawTextClipped(
        ui,
        L"Mốc khôi phục này đã mất tệp ảnh Shadow Volume — lỗi 0x80042308. Hãy chọn mốc \"Hợp lệ (VSS OK)\" khác hoặc dùng \"Khôi phục gốc 100%\" của Sora Utility.",
        ui.fontBody,
        D2D1::RectF(ix, sumBox.bottom + 12.0f, ir, m.modalCancelRect.top - 10.0f),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
        true);

    IDWriteTextFormat* btnFmt = fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall;
    DrawWhiteSecondaryButton(
        ui,
        m.modalCancelRect,
        10.0f,
        hover_.kind == HitKind::ModalCancel,
        pressed_.kind == HitKind::ModalCancel,
        true,
        L"Đóng",
        btnFmt);

    ID2D1LinearGradientBrush* br = (hover_.kind == HitKind::ModalConfirm || pressed_.kind == HitKind::ModalConfirm)
        ? brPrimaryCyanHover_
        : brPrimaryCyan_;
    FillRoundRectCachedHoriz(ui, br, m.modalConfirmRect, 10.0f, Theme::ACCENT_PRIMARY);
    DrawTextSingleLineTrimmed(
        ui,
        L"Khôi phục gốc 100%",
        btnFmt,
        m.modalConfirmRect,
        Theme::TEXT_ON_ACCENT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

bool SettingsView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(bounds);
    scroll_.SetMaxScroll(m.maxScroll);
    logScroll_.SetMaxScroll(m.logMaxScroll);

    if (draggingLogScrollbar_) {
        if (leftSubTab_ == 3 && m.logMaxScroll > 0.5f) {
            const float trackH = m.logScrollTrack.bottom - m.logScrollTrack.top;
            const float thumbH = m.logScrollThumb.bottom - m.logScrollThumb.top;
            const float travel = (std::max)(1.0f, trackH - thumbH);
            const float newTop = (std::clamp)(
                y - logScrollbarDragOffsetY_,
                m.logScrollTrack.top,
                m.logScrollTrack.top + travel);
            logScroll_.SetDragTarget(((newTop - m.logScrollTrack.top) / travel) * m.logMaxScroll);
            return true;
        }
        draggingLogScrollbar_ = false;
        return true;
    }

    if (draggingScrollbar_) {
        if (m.maxScroll > 0.5f) {
            const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
            const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
            const float travel = (std::max)(1.0f, trackH - thumbH);
            const float newThumbTop = (std::clamp)(
                y - scrollbarDragOffsetY_,
                m.scrollTrackRect.top,
                m.scrollTrackRect.top + travel);
            const float ratio = (newThumbTop - m.scrollTrackRect.top) / travel;
            scroll_.SetDragTarget(ratio * m.maxScroll);
            return true;
        }
        draggingScrollbar_ = false;
        return true;
    }

    const HitResult nextHover = HitTest(x, y, m);
    if (nextHover != hover_) {
        hover_ = nextHover;
        return true;
    }
    return false;
}

bool SettingsView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(bounds);
    scroll_.SetMaxScroll(m.maxScroll);
    logScroll_.SetMaxScroll(m.logMaxScroll);

    const HitResult hit = HitTest(x, y, m);
    hover_ = hit;
    pressed_ = hit;

    if (activeModal_ != ActiveModal::None) {
        if (hit.kind == HitKind::ModalBackdrop) {
            activeModal_ = ActiveModal::None;
            createSelectAll_ = false;
            pressed_ = {};
            hover_ = HitTest(x, y, m);
            return true;
        }
        if (hit.kind == HitKind::ModalInput) {
            createSelectAll_ = false;
            caretBlinkElapsed_ = 0.0f;
            caretVisible_ = true;
            return true;
        }
        return hit.kind != HitKind::None;
    }

    const bool nextSearchFocus = (hit.kind == HitKind::SearchBox || hit.kind == HitKind::SearchClear);
    const bool focusChanged = (searchFocused_ != nextSearchFocus);
    searchFocused_ = nextSearchFocus;

    if (hit.kind == HitKind::LogScrollbarThumb && m.logMaxScroll > 0.5f) {
        draggingLogScrollbar_ = true;
        logScrollbarDragOffsetY_ = y - m.logScrollThumb.top;
        return true;
    }
    if (hit.kind == HitKind::LogScrollbarTrack && m.logMaxScroll > 0.5f) {
        const float trackH = m.logScrollTrack.bottom - m.logScrollTrack.top;
        const float thumbH = m.logScrollThumb.bottom - m.logScrollThumb.top;
        const float travel = (std::max)(1.0f, trackH - thumbH);
        const float newTop = (std::clamp)(
            y - thumbH * 0.5f,
            m.logScrollTrack.top,
            m.logScrollTrack.top + travel);
        logScroll_.SetDragTarget(((newTop - m.logScrollTrack.top) / travel) * m.logMaxScroll);
        draggingLogScrollbar_ = true;
        logScrollbarDragOffsetY_ = thumbH * 0.5f;
        return true;
    }

    if (hit.kind == HitKind::ScrollbarThumb && m.maxScroll > 0.5f) {
        draggingScrollbar_ = true;
        scrollbarDragOffsetY_ = y - m.scrollThumbRect.top;
        return true;
    }

    if (hit.kind == HitKind::ScrollbarTrack && m.maxScroll > 0.5f) {
        const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float travel = (std::max)(1.0f, trackH - thumbH);
        const float newThumbTop = (std::clamp)(
            y - thumbH * 0.5f,
            m.scrollTrackRect.top,
            m.scrollTrackRect.top + travel);
        const float ratio = (newThumbTop - m.scrollTrackRect.top) / travel;
        scroll_.SetDragTarget(ratio * m.maxScroll);
        draggingScrollbar_ = true;
        scrollbarDragOffsetY_ = thumbH * 0.5f;
        return true;
    }

    return focusChanged || (hit.kind != HitKind::None);
}

bool SettingsView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(bounds);
    scroll_.SetMaxScroll(m.maxScroll);
    logScroll_.SetMaxScroll(m.logMaxScroll);

    if (draggingLogScrollbar_) {
        draggingLogScrollbar_ = false;
        pressed_ = {};
        hover_ = HitTest(x, y, m);
        return true;
    }
    if (draggingScrollbar_) {
        draggingScrollbar_ = false;
        pressed_ = {};
        hover_ = HitTest(x, y, m);
        return true;
    }

    const HitResult releaseHit = HitTest(x, y, m);
    const HitResult downHit = pressed_;
    pressed_ = {};
    hover_ = releaseHit;

    if (downHit.kind == HitKind::None || downHit != releaseHit) {
        return downHit.kind != HitKind::None;
    }

    switch (releaseHit.kind) {
        case HitKind::ModalCancel:
            activeModal_ = ActiveModal::None;
            createSelectAll_ = false;
            hover_ = HitTest(x, y, m);
            return true;

        case HitKind::ModalConfirm:
            if (activeModal_ == ActiveModal::CreateRestore) {
                SubmitCreateRestoreModal();
            } else if (activeModal_ == ActiveModal::ConfirmRestore) {
                ExecuteRestoreSequenceConfirm();
            } else if (activeModal_ == ActiveModal::ConfirmDefaults) {
                ExecuteRestoreDefaultsConfirm();
            } else if (activeModal_ == ActiveModal::VssOrphanInfo) {
                activeModal_ = ActiveModal::ConfirmDefaults;
                hover_ = HitTest(x, y, ComputeLayout(bounds));
                return true;
            }
            hover_ = HitTest(x, y, m);
            return true;

        case HitKind::LeftSubTab:
            SetLeftSubTab(releaseHit.index);
            hover_ = HitTest(x, y, ComputeLayout(bounds));
            return true;

        case HitKind::SettingRow:
            ToggleSettingAt(releaseHit.index);
            return true;

        case HitKind::BtnSignOut:
            if (onSignOut_) {
                onSignOut_();
            }
            return true;

        case HitKind::BtnOpenLegal:
            if (onOpenLegal_) {
                onOpenLegal_();
            }
            return true;

        case HitKind::BtnExportProfile:
            if (!profileBusy_ && onExportProfile_) {
                onExportProfile_();
            }
            return true;

        case HitKind::BtnImportProfile:
            if (!profileBusy_ && onImportProfile_) {
                onImportProfile_();
            }
            return true;

        case HitKind::BtnAllocateVss10:
            if (!repairingVss_ && !creatingPoint_ && !deletingPoints_ && onAllocateVss10_) {
                onAllocateVss10_();
            }
            return true;

        case HitKind::BtnQuickClean:
            if (!cleaningTemp_ && onQuickCleanTemp_) {
                onQuickCleanTemp_();
            }
            return true;

        case HitKind::BtnOpenConfig:
        case HitKind::BtnOpenLogsFolder:
            if (onOpenConfigFolder_) {
                onOpenConfigFolder_();
            }
            return true;

        case HitKind::BtnRestoreDefaults:
            activeModal_ = ActiveModal::ConfirmDefaults;
            searchFocused_ = false;
            hover_ = HitTest(x, y, ComputeLayout(bounds));
            return true;

        case HitKind::BtnRefreshLogs:
            if (onRefreshLogs_) {
                onRefreshLogs_();
            }
            return true;

        case HitKind::BtnClearLogsAndCache:
            if (onClearLogsAndCache_) {
                onClearLogsAndCache_();
            }
            return true;

        case HitKind::UpdateAutoToggle:
            updateAutoCheck_ = !updateAutoCheck_;
            if (onToggleAutoUpdate_) {
                onToggleAutoUpdate_(updateAutoCheck_);
            }
            return true;

        case HitKind::BtnCheckUpdatesNow:
            if (!updateChecking_ && onCheckUpdatesNow_) {
                onCheckUpdatesNow_();
            }
            return true;

        case HitKind::BtnBugFixedRefresh:
            if (!fileSafetyLoading_ && !defenderScanning_ && onInspectFileSafety_) {
                onInspectFileSafety_();
            }
            return true;

        case HitKind::BtnBugFixedOpenLegal:
            if (onOpenLegal_) {
                onOpenLegal_();
            }
            return true;

        case HitKind::BtnBugFixedCopySha:
            if (releaseHit.index >= 0 && static_cast<size_t>(releaseHit.index) < fileSafetyEntries_.size()) {
                const auto& hex = fileSafetyEntries_[static_cast<size_t>(releaseHit.index)].sha256Hex;
                if (!hex.empty() && onCopySha256_) {
                    onCopySha256_(hex);
                }
            }
            return true;

        case HitKind::BtnBugFixedVirusTotal:
            if (releaseHit.index >= 0 && static_cast<size_t>(releaseHit.index) < fileSafetyEntries_.size()) {
                const auto& hex = fileSafetyEntries_[static_cast<size_t>(releaseHit.index)].sha256Hex;
                if (!hex.empty() && onOpenVirusTotal_) {
                    onOpenVirusTotal_(hex);
                }
            }
            return true;

        case HitKind::BtnBugFixedDefenderScan:
            if (!fileSafetyLoading_ && !defenderScanning_ && releaseHit.index >= 0 &&
                static_cast<size_t>(releaseHit.index) < fileSafetyEntries_.size()) {
                const auto& path = fileSafetyEntries_[static_cast<size_t>(releaseHit.index)].filePath;
                if (!path.empty() && onScanDefenderFile_) {
                    onScanDefenderFile_(path);
                }
            }
            return true;

        case HitKind::ThemePresetCard:
            if (releaseHit.index >= 0 && releaseHit.index < kThemePresetCount) {
                settings_.themePresetId = releaseHit.index;
                if (releaseHit.index == static_cast<int>(Theme::ThemePresetId::Custom)) {
                    Theme::SetFullCustomTheme(settings_.themePresetId, settings_.customBgHex,
                                              settings_.customCardHex, settings_.customAccentRgb,
                                              settings_.customTextHex, settings_.sparkleEnabled);
                } else {
                    const auto p = Theme::BuildFullThemePalette(
                        releaseHit.index, settings_.customBgHex, settings_.customCardHex,
                        settings_.customAccentRgb, settings_.customTextHex);
                    Theme::SetFullCustomTheme(releaseHit.index, p.bgHex, p.cardHex, p.accentHex,
                                              p.textHex, settings_.sparkleEnabled);
                }
                if (onThemeChanged_) {
                    onThemeChanged_(settings_.themePresetId, settings_.customAccentRgb, settings_.sparkleEnabled);
                } else if (onSettingsChanged_) {
                    onSettingsChanged_(settings_);
                }
                return true;
            }
            return false;

        case HitKind::ThemeCustomRoleBtn:
            if (releaseHit.index >= 0 && releaseHit.index < kCustomRoleCount) {
                OpenCustomColorDialog(releaseHit.index);
                return true;
            }
            return false;

        case HitKind::BtnThemeAutoContrast: {
            const D2D1_COLOR_F cardC = Theme::HexColor(settings_.customCardHex & 0xFFFFFFu);
            const D2D1_COLOR_F autoTxt = Theme::EnsureReadableTextOnSurface(
                Theme::HexColor(settings_.customTextHex & 0xFFFFFFu), cardC);
            settings_.themePresetId = static_cast<int>(Theme::ThemePresetId::Custom);
            settings_.customTextHex = Theme::ColorToRgb24(autoTxt);
            Theme::SetFullCustomTheme(settings_.themePresetId, settings_.customBgHex,
                                      settings_.customCardHex, settings_.customAccentRgb,
                                      settings_.customTextHex, settings_.sparkleEnabled);
            if (onThemeChanged_) {
                onThemeChanged_(settings_.themePresetId, settings_.customAccentRgb, settings_.sparkleEnabled);
            } else if (onSettingsChanged_) {
                onSettingsChanged_(settings_);
            }
            return true;
        }

        case HitKind::ThemeCustomSwatch:
            if (releaseHit.index >= 0 && releaseHit.index < kCustomSwatchCount) {
                settings_.themePresetId = static_cast<int>(Theme::ThemePresetId::Custom);
                settings_.customAccentRgb = kCustomAccentSwatches[static_cast<size_t>(releaseHit.index)];
                Theme::SetFullCustomTheme(settings_.themePresetId, settings_.customBgHex,
                                          settings_.customCardHex, settings_.customAccentRgb,
                                          settings_.customTextHex, settings_.sparkleEnabled);
                if (onThemeChanged_) {
                    onThemeChanged_(settings_.themePresetId, settings_.customAccentRgb, settings_.sparkleEnabled);
                } else if (onSettingsChanged_) {
                    onSettingsChanged_(settings_);
                }
                return true;
            }
            return false;

        case HitKind::BtnThemeColorPicker:
            OpenCustomColorDialog(2);
            return true;

        case HitKind::ThemeSparkleToggle:
            settings_.sparkleEnabled = !settings_.sparkleEnabled;
            settings_.ambientEffect = settings_.sparkleEnabled ? 1 : 0;
            Theme::SetFullCustomTheme(settings_.themePresetId, settings_.customBgHex,
                                      settings_.customCardHex, settings_.customAccentRgb,
                                      settings_.customTextHex, settings_.sparkleEnabled);
            Theme::SetAmbientEffect(settings_.ambientEffect, settings_.ambientIntensity);
            if (onThemeChanged_) {
                onThemeChanged_(settings_.themePresetId, settings_.customAccentRgb, settings_.sparkleEnabled);
            } else if (onSettingsChanged_) {
                onSettingsChanged_(settings_);
            }
            return true;

        case HitKind::ThemeAmbientBtn:
            if (releaseHit.index >= 0 && releaseHit.index < kAmbientEffectCount) {
                settings_.ambientEffect = releaseHit.index;
                settings_.sparkleEnabled = (releaseHit.index > 0);
                Theme::SetFullCustomTheme(settings_.themePresetId, settings_.customBgHex,
                                          settings_.customCardHex, settings_.customAccentRgb,
                                          settings_.customTextHex, settings_.sparkleEnabled);
                Theme::SetAmbientEffect(settings_.ambientEffect, settings_.ambientIntensity);
                if (onThemeChanged_) {
                    onThemeChanged_(settings_.themePresetId, settings_.customAccentRgb, settings_.sparkleEnabled);
                } else if (onSettingsChanged_) {
                    onSettingsChanged_(settings_);
                }
                return true;
            }
            return false;

        case HitKind::ThemeAmbientIntensity:
            if (releaseHit.index >= 0 && releaseHit.index <= 1) {
                settings_.ambientIntensity = releaseHit.index;
                Theme::SetAmbientEffect(settings_.ambientEffect, settings_.ambientIntensity);
                if (onThemeChanged_) {
                    onThemeChanged_(settings_.themePresetId, settings_.customAccentRgb, settings_.sparkleEnabled);
                } else if (onSettingsChanged_) {
                    onSettingsChanged_(settings_);
                }
                return true;
            }
            return false;

        case HitKind::LicenseKeyInput:
            licenseKeyFocused_ = true;
            searchFocused_ = false;
            return true;

        case HitKind::BtnLicensePaste:
            PasteClipboardIntoLicenseKey();
            licenseKeyFocused_ = true;
            return true;

        case HitKind::BtnLicenseActivate:
            licenseNoticeShown_ = true;
            licenseNoticeText_ = L"Tính năng kích hoạt Key đang ở chế độ xem trước — hiện mọi chức năng của Sora Utility đều đang mở miễn phí.";
            if (onShowInfoToast_) {
                onShowInfoToast_(licenseNoticeText_);
            }
            return true;

        case HitKind::SearchClear:
            if (!searchQuery_.empty()) {
                searchQuery_.clear();
                scroll_.ResetToTop();
                RebuildFilter();
            }
            searchFocused_ = true;
            return true;

        case HitKind::BtnDeleteSelected:
            if (!creatingPoint_ && !deletingPoints_ && !repairingVss_ &&
                !selectedSeqs_.empty() && onDeleteRestorePoints_) {
                std::vector<uint32_t> seqs(selectedSeqs_.begin(), selectedSeqs_.end());
                std::sort(seqs.begin(), seqs.end(), std::greater<uint32_t>{});
                onDeleteRestorePoints_(seqs);
            }
            return true;

        case HitKind::BtnCreatePoint:
            if (!creatingPoint_ && !deletingPoints_ && !repairingVss_) {
                OpenCreateRestoreModal();
                hover_ = HitTest(x, y, ComputeLayout(bounds));
            }
            return true;

        case HitKind::BtnRepairVss:
            if (!creatingPoint_ && !deletingPoints_ && !repairingVss_ && onRepairVss_) {
                onRepairVss_();
            }
            return true;

        case HitKind::BtnRefreshList:
            if (!loadingList_ && !creatingPoint_ && !deletingPoints_ && !repairingVss_ && onRefreshRestorePoints_) {
                onRefreshRestorePoints_();
            }
            return true;

        case HitKind::SelectAllCheckbox: {
            if (filteredIndices_.empty()) {
                return false;
            }
            size_t selectedVisible = 0;
            for (size_t idx : filteredIndices_) {
                if (selectedSeqs_.find(restorePoints_[idx].sequenceNumber) != selectedSeqs_.end()) {
                    ++selectedVisible;
                }
            }
            const bool selectAll = (selectedVisible < filteredIndices_.size());
            for (size_t idx : filteredIndices_) {
                const uint32_t seq = restorePoints_[idx].sequenceNumber;
                if (selectAll) {
                    selectedSeqs_.insert(seq);
                } else {
                    selectedSeqs_.erase(seq);
                }
            }
            return true;
        }

        case HitKind::RowCheckbox:
        case HitKind::RowBody: {
            if (releaseHit.index >= 0 && static_cast<size_t>(releaseHit.index) < filteredIndices_.size()) {
                const uint32_t seq = restorePoints_[filteredIndices_[static_cast<size_t>(releaseHit.index)]].sequenceNumber;
                if (auto it = selectedSeqs_.find(seq); it != selectedSeqs_.end()) {
                    selectedSeqs_.erase(it);
                } else {
                    selectedSeqs_.insert(seq);
                }
                return true;
            }
            return false;
        }

        case HitKind::RowRestoreBtn: {
            if (!creatingPoint_ && !deletingPoints_ && !repairingVss_ &&
                releaseHit.index >= 0 && static_cast<size_t>(releaseHit.index) < filteredIndices_.size()) {
                pendingRestoreEntry_ = restorePoints_[filteredIndices_[static_cast<size_t>(releaseHit.index)]];
                searchFocused_ = false;
                if (!pendingRestoreEntry_.vssValid) {
                    activeModal_ = ActiveModal::VssOrphanInfo;
                } else {
                    activeModal_ = ActiveModal::ConfirmRestore;
                }
                hover_ = HitTest(x, y, ComputeLayout(bounds));
                return true;
            }
            return false;
        }

        default:
            return false;
    }
}

bool SettingsView::OnMouseWheel(float delta, const D2D1_RECT_F& bounds) {
    if (activeModal_ != ActiveModal::None) {
        return false;
    }
    lastBounds_ = bounds;
    hasLastBounds_ = true;

    const LayoutMetrics m = ComputeLayout(bounds);
    scroll_.SetMaxScroll(m.maxScroll);
    logScroll_.SetMaxScroll(m.logMaxScroll);

    // Route wheel to Log Box when pointer is hovering over Sub-tab 3's log container
    if (leftSubTab_ == 3 && draw::PointInRect(lastMouseX_, lastMouseY_, m.logBoxFrame)) {
        if (m.logMaxScroll <= 0.5f) {
            if (logScroll_.CurrentY() > 0.0f || logScroll_.IsAnimating()) {
                logScroll_.ResetToTop();
                return true;
            }
            return false;
        }
        const float prevTarget = logScroll_.TargetY();
        const float prevCur = logScroll_.CurrentY();
        logScroll_.OnWheelDelta(delta);
        return logScroll_.IsAnimating() ||
               (std::fabs(logScroll_.TargetY() - prevTarget) >= 0.05f) ||
               (std::fabs(logScroll_.CurrentY() - prevCur) >= 0.05f);
    }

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

bool SettingsView::OnChar(wchar_t ch) {
    if (ch < 0x20 || ch == 0x7F) {
        return false;
    }

    // Modal 1: real-time Vietnamese diacritic folding + allowed-char filtering
    if (activeModal_ == ActiveModal::CreateRestore) {
        const std::wstring single(1, ch);
        const std::wstring sanitizedPiece = RestorePointManager::SanitizeNoDiacritics(single, kMaxRestoreNameLen);
        if (sanitizedPiece.empty()) {
            return true; // Consume & drop disallowed characters cleanly without disturbing input
        }
        if (createSelectAll_) {
            createNameInput_ = sanitizedPiece;
            createSelectAll_ = false;
        } else {
            createNameInput_ = RestorePointManager::SanitizeNoDiacritics(
                createNameInput_ + sanitizedPiece, kMaxRestoreNameLen);
        }
        caretBlinkElapsed_ = 0.0f;
        caretVisible_ = true;
        return true;
    }

    if (activeModal_ == ActiveModal::None && licenseKeyFocused_ && leftSubTab_ == 5) {
        FormatAndSetLicenseKeyInput(licenseKeyInput_ + std::wstring(1, ch));
        return true;
    }

    if (activeModal_ != ActiveModal::None || !searchFocused_) {
        return false;
    }
    if (searchQuery_.size() >= kMaxSearchLen) {
        return false;
    }
    searchQuery_.push_back(ch);
    scroll_.ResetToTop();
    RebuildFilter();
    return true;
}

bool SettingsView::OnKeyDown(WPARAM vk) {
    const bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;

    if (activeModal_ == ActiveModal::CreateRestore) {
        if (vk == VK_ESCAPE) {
            activeModal_ = ActiveModal::None;
            createSelectAll_ = false;
            return true;
        }
        if (vk == VK_RETURN) {
            SubmitCreateRestoreModal();
            return true;
        }
        if (vk == VK_BACK || vk == VK_DELETE) {
            if (createSelectAll_ || (vk == VK_BACK && ctrl)) {
                createNameInput_.clear();
                createSelectAll_ = false;
            } else if (!createNameInput_.empty()) {
                createNameInput_.pop_back();
            }
            caretBlinkElapsed_ = 0.0f;
            caretVisible_ = true;
            return true;
        }
        if (ctrl && vk == 'A') {
            createSelectAll_ = !createNameInput_.empty();
            caretBlinkElapsed_ = 0.0f;
            caretVisible_ = true;
            return true;
        }
        if (ctrl && vk == 'V') {
            PasteClipboardIntoCreateModal();
            return true;
        }
        return false;
    }

    if (activeModal_ == ActiveModal::ConfirmRestore) {
        if (vk == VK_ESCAPE) {
            activeModal_ = ActiveModal::None;
            return true;
        }
        if (vk == VK_RETURN) {
            ExecuteRestoreSequenceConfirm();
            return true;
        }
        return false;
    }

    if (activeModal_ == ActiveModal::ConfirmDefaults) {
        if (vk == VK_ESCAPE) {
            activeModal_ = ActiveModal::None;
            return true;
        }
        if (vk == VK_RETURN) {
            ExecuteRestoreDefaultsConfirm();
            return true;
        }
        return false;
    }

    if (activeModal_ == ActiveModal::VssOrphanInfo) {
        if (vk == VK_ESCAPE) {
            activeModal_ = ActiveModal::None;
            return true;
        }
        if (vk == VK_RETURN) {
            activeModal_ = ActiveModal::ConfirmDefaults;
            return true;
        }
        return false;
    }

    if (licenseKeyFocused_ && leftSubTab_ == 5 && activeModal_ == ActiveModal::None) {
        if (vk == VK_ESCAPE) {
            licenseKeyFocused_ = false;
            return true;
        }
        if (vk == VK_BACK || vk == VK_DELETE) {
            if (ctrl) {
                licenseKeyInput_.clear();
            } else if (!licenseKeyInput_.empty()) {
                licenseKeyInput_.pop_back();
                if (!licenseKeyInput_.empty() && licenseKeyInput_.back() == L'-') {
                    licenseKeyInput_.pop_back();
                }
            }
            return true;
        }
        if (ctrl && vk == 'V') {
            PasteClipboardIntoLicenseKey();
            return true;
        }
        if (vk == VK_RETURN) {
            licenseNoticeShown_ = true;
            licenseNoticeText_ = L"Tính năng kích hoạt Key đang ở chế độ xem trước — hiện mọi chức năng của Sora Utility đều đang mở miễn phí.";
            if (onShowInfoToast_) {
                onShowInfoToast_(licenseNoticeText_);
            }
            return true;
        }
        return false;
    }

    if (!searchFocused_) {
        return false;
    }

    if (vk == VK_ESCAPE) {
        if (!searchQuery_.empty()) {
            searchQuery_.clear();
            scroll_.ResetToTop();
            RebuildFilter();
        } else {
            searchFocused_ = false;
        }
        return true;
    }

    if (vk == VK_BACK) {
        if (!searchQuery_.empty()) {
            if (ctrl) {
                searchQuery_.clear();
            } else {
                searchQuery_.pop_back();
            }
            scroll_.ResetToTop();
            RebuildFilter();
            return true;
        }
        return false;
    }

    if (ctrl && vk == 'V') {
        PasteClipboardIntoSearch();
        return true;
    }

    return false;
}

void SettingsView::OnDeactivate() {
    searchFocused_ = false;
    draggingScrollbar_ = false;
    draggingLogScrollbar_ = false;
    activeModal_ = ActiveModal::None;
    createSelectAll_ = false;
    caretBlinkElapsed_ = 0.0f;
    caretVisible_ = true;
    scroll_.JumpTo(scroll_.CurrentY());
    logScroll_.JumpTo(logScroll_.CurrentY());
    lastMouseX_ = -1.0f;
    lastMouseY_ = -1.0f;
    hover_ = {};
    pressed_ = {};
}

void SettingsView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

bool SettingsView::WantsHandCursor() const noexcept {
    if (draggingScrollbar_ || draggingLogScrollbar_) {
        return true;
    }
    switch (hover_.kind) {
        case HitKind::LeftSubTab:
        case HitKind::SettingRow:
        case HitKind::BtnSignOut:
        case HitKind::BtnOpenLegal:
        case HitKind::BtnExportProfile:
        case HitKind::BtnImportProfile:
        case HitKind::BtnAllocateVss10:
        case HitKind::BtnQuickClean:
        case HitKind::BtnOpenConfig:
        case HitKind::BtnRestoreDefaults:
        case HitKind::LogScrollbarThumb:
        case HitKind::LogScrollbarTrack:
        case HitKind::BtnRefreshLogs:
        case HitKind::BtnOpenLogsFolder:
        case HitKind::BtnClearLogsAndCache:
        case HitKind::UpdateAutoToggle:
        case HitKind::BtnCheckUpdatesNow:
        case HitKind::ThemePresetCard:
        case HitKind::ThemeCustomSwatch:
        case HitKind::BtnThemeColorPicker:
        case HitKind::ThemeSparkleToggle:
        case HitKind::ThemeAmbientBtn:
        case HitKind::ThemeAmbientIntensity:
        case HitKind::BtnLicensePaste:
        case HitKind::BtnLicenseActivate:
        case HitKind::BtnBugFixedRefresh:
        case HitKind::BtnBugFixedCopySha:
        case HitKind::BtnBugFixedVirusTotal:
        case HitKind::BtnBugFixedDefenderScan:
        case HitKind::BtnBugFixedOpenLegal:
        case HitKind::SearchClear:
        case HitKind::BtnDeleteSelected:
        case HitKind::BtnCreatePoint:
        case HitKind::BtnRepairVss:
        case HitKind::BtnRefreshList:
        case HitKind::SelectAllCheckbox:
        case HitKind::RowCheckbox:
        case HitKind::RowRestoreBtn:
        case HitKind::RowBody:
        case HitKind::ScrollbarThumb:
        case HitKind::ScrollbarTrack:
        case HitKind::ModalCancel:
        case HitKind::ModalConfirm:
            return true;
        default:
            return false;
    }
}

UiCursor SettingsView::GetDesiredCursor() const noexcept {
    if (hover_.kind == HitKind::SearchBox || hover_.kind == HitKind::ModalInput || hover_.kind == HitKind::LicenseKeyInput) {
        return UiCursor::IBeam;
    }
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

bool SettingsView::HasFocusedSearch() const noexcept {
    return (searchFocused_ || licenseKeyFocused_) && activeModal_ == ActiveModal::None;
}

bool SettingsView::BlurFocusedSearch() noexcept {
    if (!searchFocused_ && !licenseKeyFocused_) {
        return false;
    }
    searchFocused_ = false;
    licenseKeyFocused_ = false;
    return true;
}

bool SettingsView::UpdateAnimation(float dtSeconds) {
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    bool anyActive = false;

    const bool scrollMoved = scroll_.Update(dt);
    const bool logScrollMoved = logScroll_.Update(dt);
    if (scrollMoved || logScrollMoved) {
        anyActive = true;
        if (hasLastBounds_ && !draggingScrollbar_ && !draggingLogScrollbar_ &&
            activeModal_ == ActiveModal::None &&
            draw::PointInRect(lastMouseX_, lastMouseY_, lastBounds_)) {
            const LayoutMetrics m = ComputeLayout(lastBounds_);
            hover_ = HitTest(lastMouseX_, lastMouseY_, m);
        }
    }
    if (scroll_.IsAnimating() || logScroll_.IsAnimating()) {
        anyActive = true;
    }

    if (activeModal_ == ActiveModal::CreateRestore) {
        caretBlinkElapsed_ += dt;
        if (caretBlinkElapsed_ >= kCaretBlinkPeriodSec) {
            caretBlinkElapsed_ -= kCaretBlinkPeriodSec;
            caretVisible_ = !caretVisible_;
            anyActive = true;
        }
    }

    return anyActive;
}

bool SettingsView::NeedsAnimation() const noexcept {
    if (scroll_.IsAnimating() || logScroll_.IsAnimating()) {
        return true;
    }
    if (activeModal_ == ActiveModal::CreateRestore) {
        return true;
    }
    return false;
}

void SettingsView::PasteClipboardIntoSearch() {
    ScopedClipboard clip;
    if (!clip) {
        return;
    }
    HGLOBAL hData = static_cast<HGLOBAL>(::GetClipboardData(CF_UNICODETEXT));
    if (ScopedGlobalLock lock(hData); lock) {
        const auto* raw = static_cast<const wchar_t*>(lock.Get());
        for (const wchar_t* p = raw; *p != L'\0' && searchQuery_.size() < kMaxSearchLen; ++p) {
            if (*p >= 0x20 && *p != 0x7F) {
                searchQuery_.push_back(*p);
            }
        }
        scroll_.ResetToTop();
        RebuildFilter();
    }
}

void SettingsView::PasteClipboardIntoCreateModal() {
    ScopedClipboard clip;
    if (!clip) {
        return;
    }
    HGLOBAL hData = static_cast<HGLOBAL>(::GetClipboardData(CF_UNICODETEXT));
    if (ScopedGlobalLock lock(hData); lock) {
        const std::wstring rawStr(static_cast<const wchar_t*>(lock.Get()));
        const std::wstring cleanPaste = RestorePointManager::SanitizeNoDiacritics(rawStr, kMaxRestoreNameLen);
        if (!cleanPaste.empty()) {
            if (createSelectAll_) {
                createNameInput_ = cleanPaste;
                createSelectAll_ = false;
            } else {
                createNameInput_ = RestorePointManager::SanitizeNoDiacritics(
                    createNameInput_ + cleanPaste, kMaxRestoreNameLen);
            }
            caretBlinkElapsed_ = 0.0f;
            caretVisible_ = true;
        }
    }
}

void SettingsView::SubmitCreateRestoreModal() {
    const std::wstring rawTrimmed = TrimSpaces(createNameInput_);
    const std::wstring sanitized = RestorePointManager::SanitizeNoDiacritics(
        rawTrimmed, kMaxRestoreNameLen);
    if (rawTrimmed.empty() || sanitized.empty() || sanitized != rawTrimmed || creatingPoint_) {
        return;
    }
    activeModal_ = ActiveModal::None;
    createSelectAll_ = false;
    if (onCreateRestorePoint_) {
        onCreateRestorePoint_(sanitized);
    }
}

void SettingsView::ExecuteRestoreSequenceConfirm() {
    if (!pendingRestoreEntry_.vssValid) {
        activeModal_ = ActiveModal::VssOrphanInfo;
        return;
    }
    const uint32_t seq = pendingRestoreEntry_.sequenceNumber;
    const std::wstring desc = pendingRestoreEntry_.description;
    activeModal_ = ActiveModal::None;
    if (onRestoreToSequence_) {
        onRestoreToSequence_(seq, desc);
    } else if (onLaunchRestoreUi_) {
        onLaunchRestoreUi_();
    }
}

void SettingsView::ExecuteRestoreDefaultsConfirm() {
    activeModal_ = ActiveModal::None;
    if (onRestoreAllDefaults_) {
        onRestoreAllDefaults_();
    }
}

} // namespace volt
