#include "views/TurboView.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <utility>

namespace volt {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

constexpr float kMarginX = 20.0f;
constexpr float kPageHeaderH = 40.0f;
constexpr float kBodyTopGap = 10.0f;
constexpr float kViewportBottomMargin = 104.0f; // >= 104px clearance above Floating Bottom Dock
constexpr float kSessionBarH = 40.0f;
constexpr float kSessionBarGap = 8.0f;
constexpr float kColGap = 14.0f;
constexpr float kLeftColMinW = 368.0f;
constexpr float kLeftColMaxW = 396.0f;
constexpr float kCardRadius = 15.0f;
constexpr float kCardPad = 16.0f;

// Obsidian-Chrome Reactor Core geometry constants (ZERO lightning icons!)
constexpr float kHaloRadius = 136.0f;
constexpr float kAxisRingRadius = 128.0f;
constexpr float kChronoMajorInnerR = 114.5f;
constexpr float kChronoMinorInnerR = 118.0f;
constexpr float kChronoOuterR = 122.0f;
constexpr float kOuterOrbitRadius = 110.0f;
constexpr float kOuterOrbitSweepDeg = 38.0f;
constexpr std::array<float, 3> kOuterOrbitStartsDeg = {0.0f, 120.0f, 240.0f};
constexpr float kRamArcRadius = 101.0f;
constexpr float kRamGrooveRimRadius = 97.25f;
constexpr float kRamArcStroke = 7.5f;
constexpr float kRamArcStartDeg = 126.0f;
constexpr float kRamArcSweepDeg = 288.0f;
constexpr int   kRamArcSamples = 64;
constexpr float kInnerOrbitRadius = 88.0f;
constexpr float kInnerOrbitSweepDeg = 50.0f;
constexpr std::array<float, 3> kInnerOrbitStartsDeg = {20.0f, 140.0f, 260.0f};
constexpr float kBezelRadius = 77.0f;
constexpr float kPlasmaRingRadius = 70.5f;
constexpr float kCoreRadius = 67.0f;
constexpr float kCoreHudSolidRadius = 56.0f;
constexpr float kCoreHudDashRadius = 48.0f;
constexpr float kCoreHitRadius = 71.0f;

// Right Column metrics (8 / 12 / 16 / 24px spacing discipline)
constexpr float kGroupHeaderH = 38.0f;
constexpr float kGroupGapY = 8.0f;
constexpr float kModRowCollapsedH = 56.0f;
constexpr float kModRowGap = 8.0f;
constexpr float kModCardRadius = 11.0f;
constexpr float kToggleW = 36.0f;
constexpr float kToggleH = 20.0f;
constexpr float kScrollbarLaneW = 10.0f;
constexpr float kScrollbarW = 5.0f;
constexpr float kBottomFadeH = 28.0f;
constexpr float kBottomScrollPad = 116.0f;

enum class ModRisk : int {
    Safe = 0,
    Warn = 1,
    High = 2,
};

struct ModuleMeta {
    const char* moduleId;
    const wchar_t* title;
    const wchar_t* subtitle;
    const wchar_t* detail;
    ModRisk risk;
};

// All 20 reversible modules indexed 0..19 matching TurboOptions::GetModuleEnabled(idx)
// Plain natural Vietnamese ONLY — ZERO exposed raw paths, Registry keys, GUIDs, or abbreviations!
constexpr std::array<ModuleMeta, 21> kModuleMeta = {{
    {"od_mod_01",
     L"Xả bộ nhớ RAM",
     L"Giải phóng bộ nhớ đệm đang chờ để trò chơi có thêm RAM trống.",
     L"Làm trống vùng nhớ đệm tạm và bộ nhớ chưa dùng ngay khi kích hoạt, giúp trò chơi tải cảnh mượt hơn.",
     ModRisk::Safe},
    {"od_mod_02",
     L"Tạm dừng dịch vụ nền thừa",
     L"Tạm ngừng dịch vụ bảo trì nền không cần thiết, bảo vệ mạng và âm thanh.",
     L"Tạm dừng an toàn các dịch vụ đồng bộ và cập nhật nền trong lúc chơi, giữ nguyên âm thanh, Wi-Fi và bảo mật.",
     ModRisk::Safe},
    {"od_mod_03",
     L"Tối ưu điện năng CPU",
     L"Giữ xung nhịp bộ xử lý ổn định và phản hồi nhanh hơn.",
     L"Chuyển sang chế độ điện năng ưu tiên hiệu suất và mở các nhân đang ngủ trong suốt phiên chơi.",
     ModRisk::Safe},
    {"od_mod_04",
     L"Ổn định nhịp khung hình",
     L"Tăng độ mịn của nhịp khung hình và phản hồi chuột bàn phím.",
     L"Nâng độ chính xác nhịp đồng bộ hệ thống và ưu tiên thời gian xử lý cho cửa sổ trò chơi đang hiển thị.",
     ModRisk::Safe},
    {"od_mod_05",
     L"Cách ly tác vụ & đọc đĩa nền",
     L"Hạ mức ưu tiên đọc ghi ổ đĩa của các ứng dụng chạy ngầm.",
     L"Giảm quyền dùng bộ xử lý và ổ đĩa của tác vụ nền để tránh gây khựng hình khi máy đồng bộ dữ liệu.",
     ModRisk::Safe},
    {"od_mod_06",
     L"Giảm độ trễ mạng tức thì",
     L"Làm mới bộ nhớ mạng và giữ đường truyền ổn định, bảo vệ Wi-Fi.",
     L"Làm mới bộ đệm tên miền và hạn chế giới hạn băng thông nền khi chơi trực tuyến, giữ nguyên trình điều khiển Wi-Fi.",
     ModRisk::Safe},
    {"od_mod_07",
     L"Giảm tải đồ họa giao diện",
     L"Tạm tắt hiệu ứng trong suốt cửa sổ để nhường đồ họa cho trò chơi.",
     L"Tạm tắt hiệu ứng mờ trong suốt trên giao diện Windows giúp giảm tải nhẹ cho đồ họa tích hợp.",
     ModRisk::Safe},
    {"od_mod_08",
     L"Xả bộ đệm tệp & ổ đĩa",
     L"Dọn tệp tạm an toàn và làm mới bộ đệm đọc ghi hệ thống.",
     L"Xóa các tệp tạm không còn sử dụng và xả bộ đệm tệp hệ thống giúp ổ đĩa phản hồi gọn gàng hơn.",
     ModRisk::Safe},
    {"od_mod_09",
     L"Tự động bật khi mở trò chơi",
     L"Tự kích hoạt khi mở trò chơi hoặc giả lập quen thuộc.",
     L"Nhận diện khi trò chơi hoặc trình giả lập được khởi chạy để tự động kích hoạt mà không cần bấm tay.",
     ModRisk::Safe},
    {"od_mod_10",
     L"Chế độ Siêu nhẹ",
     L"Tắt Explorer có thể làm nháy thanh tác vụ, mất biểu tượng khay và tăng lại tiến trình khi khôi phục.",
     L"Tắt Explorer có thể làm nháy thanh tác vụ, mất biểu tượng khay và tăng lại tiến trình khi khôi phục. Chỉ nên bật thủ công và bấm Dừng Overdrive để hiện lại ngay.",
     ModRisk::High},
    {"od_mod_11",
     L"Dọn tiến trình rác nền",
     L"Đóng gọn tiện ích chạy ẩn không có cửa sổ làm việc.",
     L"Đóng các tác vụ cập nhật và tiện ích chạy ngầm không cần thiết, giữ nguyên bộ gõ, loa và ứng dụng đang mở.",
     ModRisk::Warn},
    {"od_mod_12",
     L"Ưu tiên trò chơi đang mở",
     L"Tự động tăng mức ưu tiên cho trò chơi khi bạn đang thao tác.",
     L"Tự nâng quyền xử lý cho cửa sổ trò chơi hoặc giả lập đang mở và trả về bình thường khi chuyển cửa sổ.",
     ModRisk::Safe},
    {"od_mod_13",
     L"Cô lập nhân CPU cho trò chơi",
     L"Dành riêng nhóm nhân xử lý mạnh cho trò chơi đang hiển thị.",
     L"Đẩy các ứng dụng nền không thiết yếu sang nhóm nhân phụ để giảm tranh chấp CPU (cần từ 6 luồng trở lên).",
     ModRisk::Warn},
    {"od_mod_14",
     L"Đóng băng ứng dụng nền",
     L"Tạm treo các ứng dụng bạn tự chọn để giải phóng CPU tức thì.",
     L"Tạm ngừng hoạt động của những ứng dụng bạn đánh dấu bên dưới trong phiên chơi và mở lại nguyên trạng khi dừng.",
     ModRisk::Warn},
    {"od_mod_15",
     L"Im lặng thông báo khi chơi",
     L"Tạm chặn thông báo bật lên gây mất tập trung trong lúc chơi.",
     L"Tạm tắt thông báo nổi của hệ thống trong phiên tăng tốc và khôi phục đúng cài đặt cũ ngay khi kết thúc.",
     ModRisk::Safe},
    {"od_mod_16",
     L"Tự xả RAM theo ngưỡng",
     L"Tự động giải phóng RAM khi máy báo sắp hết bộ nhớ trống.",
     L"Chỉ hoạt động khi Windows phát tín hiệu thiếu bộ nhớ, hoàn toàn nghỉ ngơi lúc rảnh và tự dừng khi tắt.",
     ModRisk::Safe},
    {"od_mod_17",
     L"Bảo vệ nhiệt tự động",
     L"Theo dõi nhiệt độ trong phiên chơi và hạ xung nhẹ nếu máy nóng.",
     L"Giám sát nhiệt độ và độ ổn định xung nhịp CPU; tự hạ nhẹ mức điện năng khi quá nóng để tránh tụt khung hình.",
     ModRisk::Safe},
    {"od_mod_18",
     L"Ưu tiên gói tin cho trò chơi",
     L"Đánh dấu ưu tiên luồng dữ liệu trò chơi trên đường truyền mạng.",
     L"Áp dụng quy tắc ưu tiên gói tin cho trò chơi mà không đổi thiết lập card mạng, tự động gỡ sạch khi tắt.",
     ModRisk::Safe},
    {"od_mod_19",
     L"Đo khung hình thật",
     L"Ghi nhận tốc độ khung hình thực tế của trò chơi đang hiển thị.",
     L"Đo khung hình trung bình và mức thấp nhất trực tiếp từ trò chơi đang mở; chỉ hiển thị số liệu thật khi đo được.",
     ModRisk::Safe},
    {"od_mod_20",
     L"Bảo vệ pin khi rút sạc",
     L"Tự hạ mức điện năng khi laptop chuyển sang chạy bằng pin.",
     L"Khi phát hiện rút nguồn sạc, tự động giảm mức tiêu thụ điện để bảo vệ pin và giữ máy mát mẻ ổn định.",
     ModRisk::Safe},
    {"od_mod_21",
     L"Tạm giảm tải bảo mật trong phiên",
     L"Mặc định TẮT (Opt-in). Tạm tắt kiểm tra web SmartScreen (HKCU) & dừng nhẹ wscsvc; tự hoàn tác 100% khi tắt.",
     L"Chỉ dùng khi hiểu rõ rủi ro bảo mật và mạng công cộng. Tự sao lưu & hoàn tác 100% khi tắt Overdrive hoặc mất điện. Không can thiệp Windows Defender, lịch quét hay SecurityHealthService.",
     ModRisk::High},
}};

struct ModuleGroupDef {
    const wchar_t* title;
    const int* indices;
    size_t count;
};

// 4 Collapsible Accordion Groups (ONLY Group 0 expanded by default!)
constexpr int kGroupMemCpuIndices[]  = {0, 15, 7, 2, 3, 12};
constexpr int kGroupSysSvcIndices[]  = {1, 4, 10, 11, 13, 9};
constexpr int kGroupNetGpuIndices[]  = {5, 17, 6, 14};
constexpr int kGroupGuardIndices[]   = {16, 19, 8, 18, 20};

constexpr std::array<ModuleGroupDef, 4> kModuleGroups = {{
    {L"Bộ nhớ & CPU",         kGroupMemCpuIndices, std::size(kGroupMemCpuIndices)},
    {L"Hệ thống & Dịch vụ",   kGroupSysSvcIndices, std::size(kGroupSysSvcIndices)},
    {L"Mạng & Đồ họa",        kGroupNetGpuIndices, std::size(kGroupNetGpuIndices)},
    {L"Bảo vệ & Giám sát",    kGroupGuardIndices,  std::size(kGroupGuardIndices)},
}};

constexpr std::array<const wchar_t*, 5> kProfileLabels = {
    L"Game",
    L"Giả lập",
    L"Livestream",
    L"Làm việc",
    L"Tùy chỉnh",
};

constexpr std::array<const wchar_t*, 3> kIntensityLabels = {
    L"Nhẹ",
    L"Vừa",
    L"Sâu",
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

float EaseOutCubic(float t) noexcept {
    const float u = 1.0f - (std::clamp)(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

D2D1_POINT_2F CirclePt(float cx, float cy, float radius, float deg) noexcept {
    const float rad = deg * kDegToRad;
    return D2D1::Point2F(cx + radius * std::cos(rad), cy + radius * std::sin(rad));
}

D2D1_COLOR_F LerpColor3(const D2D1_COLOR_F& c0,
                        const D2D1_COLOR_F& c1,
                        const D2D1_COLOR_F& c2,
                        float t) noexcept {
    const float clamped = (std::clamp)(t, 0.0f, 1.0f);
    if (clamped <= 0.5f) {
        return Theme::LerpColor(c0, c1, clamped * 2.0f);
    }
    return Theme::LerpColor(c1, c2, (clamped - 0.5f) * 2.0f);
}

std::wstring FormatGbOneDecimal(uint64_t mb) {
    const uint64_t tenths = (mb * 10u + 512u) / 1024u;
    return std::to_wstring(tenths / 10u) + L"." + std::to_wstring(tenths % 10u);
}

std::wstring FormatTwoDecimals(double val) {
    if (!std::isfinite(val) || val < 0.0) {
        val = 0.0;
    }
    const long long hundredths = std::llround(val * 100.0);
    const long long whole = hundredths / 100;
    const long long frac = hundredths % 100;
    return std::to_wstring(whole) + L"." +
           ((frac < 10) ? L"0" : L"") + std::to_wstring(frac);
}

std::wstring FormatElapsedHms(uint64_t totalSec) {
    const uint64_t hrs = totalSec / 3600u;
    const uint64_t mins = (totalSec % 3600u) / 60u;
    const uint64_t secs = totalSec % 60u;
    wchar_t buf[32]{};
    ::swprintf_s(buf, L"%02llu:%02llu:%02llu",
                 static_cast<unsigned long long>(hrs),
                 static_cast<unsigned long long>(mins),
                 static_cast<unsigned long long>(secs));
    return buf;
}

bool EqualsIgnoreCaseW(const std::wstring& a, const std::wstring& b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(static_cast<wint_t>(a[i])) != std::towlower(static_cast<wint_t>(b[i]))) {
            return false;
        }
    }
    return true;
}

IDWriteTextFormat* CreateFmt(IDWriteFactory* dw,
                             float sizePx,
                             DWRITE_FONT_WEIGHT weight) noexcept {
    if (!dw) {
        return nullptr;
    }
    IDWriteTextFormat* fmt = nullptr;
    HRESULT hr = dw->CreateTextFormat(
        Theme::FONT_FAMILY, nullptr, weight,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        sizePx, L"vi-VN", &fmt);
    if (FAILED(hr) || !fmt) {
        hr = dw->CreateTextFormat(
            Theme::FONT_FAMILY_FALLBACK, nullptr, weight,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            sizePx, L"vi-VN", &fmt);
    }
    if (SUCCEEDED(hr) && fmt) {
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        ComScoped<IDWriteInlineObject> ellipsis;
        if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(fmt, &ellipsis.ptr)) && ellipsis.ptr) {
            DWRITE_TRIMMING trim{};
            trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
            (void)fmt->SetTrimming(&trim, ellipsis.ptr);
        }
    }
    return fmt;
}

IDWriteTextLayout* CreateSingleLineEllipsisLayout(IDWriteFactory* dw,
                                                  std::wstring_view text,
                                                  IDWriteTextFormat* fmt,
                                                  float maxW,
                                                  float maxH,
                                                  float* outMeasuredW = nullptr) noexcept {
    if (!dw || !fmt || text.empty() || maxW <= 4.0f) {
        if (outMeasuredW) *outMeasuredW = 0.0f;
        return nullptr;
    }
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(dw->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), fmt, maxW, maxH, &layout)) || !layout) {
        if (outMeasuredW) *outMeasuredW = 0.0f;
        return nullptr;
    }
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    ComScoped<IDWriteInlineObject> ellipsis;
    if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(layout, &ellipsis.ptr)) && ellipsis.ptr) {
        DWRITE_TRIMMING trim{};
        trim.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
        (void)layout->SetTrimming(&trim, ellipsis.ptr);
    }
    if (outMeasuredW) {
        DWRITE_TEXT_METRICS tm{};
        if (SUCCEEDED(layout->GetMetrics(&tm))) {
            *outMeasuredW = std::ceil(tm.widthIncludingTrailingWhitespace);
        } else {
            *outMeasuredW = maxW;
        }
    }
    return layout;
}

ID2D1LinearGradientBrush* CreateLinearBrush(ID2D1RenderTarget* rt,
                                            const D2D1_COLOR_F& c0,
                                            const D2D1_COLOR_F& c1) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {{0.0f, c0}, {1.0f, c1}};
    ComScoped<ID2D1GradientStopCollection> stopCol;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &stopCol.ptr)) || !stopCol.ptr) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, 1.0f));
    (void)rt->CreateLinearGradientBrush(props, stopCol.ptr, &br);
    return br;
}

ID2D1LinearGradientBrush* CreateLinearBrush3(ID2D1RenderTarget* rt,
                                             const D2D1_COLOR_F& c0,
                                             const D2D1_COLOR_F& c1,
                                             const D2D1_COLOR_F& c2) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[3] = {{0.0f, c0}, {0.5f, c1}, {1.0f, c2}};
    ComScoped<ID2D1GradientStopCollection> stopCol;
    if (FAILED(rt->CreateGradientStopCollection(stops, 3, &stopCol.ptr)) || !stopCol.ptr) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(1.0f, 1.0f));
    (void)rt->CreateLinearGradientBrush(props, stopCol.ptr, &br);
    return br;
}

ID2D1RadialGradientBrush* CreateRadialBrush2(ID2D1RenderTarget* rt,
                                             const D2D1_COLOR_F& centerCol,
                                             const D2D1_COLOR_F& edgeCol) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {{0.0f, centerCol}, {1.0f, edgeCol}};
    ComScoped<ID2D1GradientStopCollection> stopCol;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &stopCol.ptr)) || !stopCol.ptr) {
        return nullptr;
    }
    ID2D1RadialGradientBrush* br = nullptr;
    const D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES props = D2D1::RadialGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, 0.0f), kHaloRadius, kHaloRadius);
    (void)rt->CreateRadialGradientBrush(props, stopCol.ptr, &br);
    return br;
}

ID2D1RadialGradientBrush* CreateRadialBrush3(ID2D1RenderTarget* rt,
                                             const D2D1_COLOR_F& c0,
                                             const D2D1_COLOR_F& c1,
                                             const D2D1_COLOR_F& c2,
                                             float radius) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[3] = {{0.0f, c0}, {0.55f, c1}, {1.0f, c2}};
    ComScoped<ID2D1GradientStopCollection> stopCol;
    if (FAILED(rt->CreateGradientStopCollection(stops, 3, &stopCol.ptr)) || !stopCol.ptr) {
        return nullptr;
    }
    ID2D1RadialGradientBrush* br = nullptr;
    const D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES props = D2D1::RadialGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(-16.0f, -20.0f), radius, radius);
    (void)rt->CreateRadialGradientBrush(props, stopCol.ptr, &br);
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

void AddLine(ID2D1GeometrySink* sink, float x0, float y0, float x1, float y1) noexcept {
    sink->BeginFigure(D2D1::Point2F(x0, y0), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(x1, y1));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
}

void AddRect(ID2D1GeometrySink* sink, float l, float t, float r, float b) noexcept {
    sink->BeginFigure(D2D1::Point2F(l, t), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(r, t));
    sink->AddLine(D2D1::Point2F(r, b));
    sink->AddLine(D2D1::Point2F(l, b));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
}

ID2D1PathGeometry* BuildSightTicksGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) return nullptr;
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return nullptr;
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) { geo->Release(); return nullptr; }
    constexpr float kInR = 124.5f;
    constexpr float kOutR = 131.5f;
    constexpr float kPairOff = 2.2f;
    for (float off : {-kPairOff, kPairOff}) {
        AddLine(sink.ptr, off, -kOutR, off, -kInR);
        AddLine(sink.ptr, off, kInR, off, kOutR);
        AddLine(sink.ptr, kInR, off, kOutR, off);
        AddLine(sink.ptr, -kOutR, off, -kInR, off);
    }
    if (FAILED(sink.ptr->Close())) { geo->Release(); return nullptr; }
    return geo;
}

ID2D1PathGeometry* BuildChronoTicksGeometry(ID2D1Factory* factory, bool majorOnly) noexcept {
    if (!factory) return nullptr;
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return nullptr;
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) { geo->Release(); return nullptr; }
    const float rIn = majorOnly ? kChronoMajorInnerR : kChronoMinorInnerR;
    for (int i = 0; i < 60; ++i) {
        if (((i % 5) == 0) != majorOnly) continue;
        const float deg = static_cast<float>(i) * 6.0f;
        const D2D1_POINT_2F p0 = CirclePt(0.0f, 0.0f, rIn, deg);
        const D2D1_POINT_2F p1 = CirclePt(0.0f, 0.0f, kChronoOuterR, deg);
        AddLine(sink.ptr, p0.x, p0.y, p1.x, p1.y);
    }
    if (FAILED(sink.ptr->Close())) { geo->Release(); return nullptr; }
    return geo;
}

ID2D1PathGeometry* BuildArcGeometry(ID2D1Factory* factory,
                                    float radius,
                                    float startDeg,
                                    float sweepDeg) noexcept {
    if (!factory || sweepDeg < 0.5f) return nullptr;
    const float clampedSweep = (std::min)(sweepDeg, 359.5f);
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return nullptr;
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) { geo->Release(); return nullptr; }
    const D2D1_POINT_2F pStart = CirclePt(0.0f, 0.0f, radius, startDeg);
    const D2D1_POINT_2F pEnd = CirclePt(0.0f, 0.0f, radius, startDeg + clampedSweep);
    sink.ptr->BeginFigure(pStart, D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddArc(D2D1::ArcSegment(
        pEnd, D2D1::SizeF(radius, radius), 0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,
        (clampedSweep > 180.0f) ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
    if (FAILED(sink.ptr->Close())) { geo->Release(); return nullptr; }
    return geo;
}

ID2D1PathGeometry* BuildMultiArcOrbitGeometry(ID2D1Factory* factory,
                                              float radius,
                                              const float* startsDeg,
                                              size_t count,
                                              float sweepDeg) noexcept {
    if (!factory || !startsDeg || count == 0u) return nullptr;
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return nullptr;
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) { geo->Release(); return nullptr; }
    for (size_t i = 0; i < count; ++i) {
        const float sDeg = startsDeg[i];
        const D2D1_POINT_2F pStart = CirclePt(0.0f, 0.0f, radius, sDeg);
        const D2D1_POINT_2F pEnd = CirclePt(0.0f, 0.0f, radius, sDeg + sweepDeg);
        sink.ptr->BeginFigure(pStart, D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddArc(D2D1::ArcSegment(
            pEnd, D2D1::SizeF(radius, radius), 0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE,
            (sweepDeg > 180.0f) ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
        sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
    }
    if (FAILED(sink.ptr->Close())) { geo->Release(); return nullptr; }
    return geo;
}

ID2D1PathGeometry* BuildTurbineHexFrameGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) return nullptr;
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return nullptr;
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) { geo->Release(); return nullptr; }
    constexpr float kHexR = 12.2f;
    sink.ptr->BeginFigure(CirclePt(0.0f, 0.0f, kHexR, -90.0f), D2D1_FIGURE_BEGIN_HOLLOW);
    for (int k = 1; k < 6; ++k) {
        sink.ptr->AddLine(CirclePt(0.0f, 0.0f, kHexR, -90.0f + static_cast<float>(k) * 60.0f));
    }
    sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (FAILED(sink.ptr->Close())) { geo->Release(); return nullptr; }
    return geo;
}

ID2D1PathGeometry* BuildTurbineBladesGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) return nullptr;
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return nullptr;
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) { geo->Release(); return nullptr; }
    for (int b = 0; b < 3; ++b) {
        const float a0 = -90.0f + static_cast<float>(b) * 120.0f;
        sink.ptr->BeginFigure(CirclePt(0.0f, 0.0f, 3.2f, a0), D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddBezier(D2D1::BezierSegment(
            CirclePt(0.0f, 0.0f, 6.0f, a0 + 6.0f),
            CirclePt(0.0f, 0.0f, 7.8f, a0 + 22.0f),
            CirclePt(0.0f, 0.0f, 8.8f, a0 + 36.0f)));
        sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
    }
    if (FAILED(sink.ptr->Close())) { geo->Release(); return nullptr; }
    return geo;
}

ID2D1PathGeometry* BuildPowerOffArcGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) return nullptr;
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return nullptr;
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) { geo->Release(); return nullptr; }
    constexpr float r = 9.0f;
    const D2D1_POINT_2F pStart = CirclePt(0.0f, 1.0f, r, -42.0f);
    const D2D1_POINT_2F pEnd = CirclePt(0.0f, 1.0f, r, 222.0f);
    sink.ptr->BeginFigure(pStart, D2D1_FIGURE_BEGIN_HOLLOW);
    sink.ptr->AddArc(D2D1::ArcSegment(
        pEnd, D2D1::SizeF(r, r), 0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
    sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
    AddLine(sink.ptr, 0.0f, -10.5f, 0.0f, -1.0f);
    if (FAILED(sink.ptr->Close())) { geo->Release(); return nullptr; }
    return geo;
}

// 20 crisp cached vector icons (15x15 centered at (0,0), ZERO lightning icons!)
ID2D1PathGeometry* BuildModuleIconGeometry(ID2D1Factory* factory, int modIdx) noexcept {
    if (!factory) return nullptr;
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return nullptr;
    ComScoped<ID2D1GeometrySink> sink;
    if (FAILED(geo->Open(&sink.ptr)) || !sink.ptr) { geo->Release(); return nullptr; }

    switch (modIdx) {
    case 0:
    case 15:
        AddRect(sink.ptr, -6.2f, -3.4f, 6.2f, 2.8f);
        AddRect(sink.ptr, -4.0f, -1.5f, -1.5f, 0.9f);
        AddRect(sink.ptr, 1.5f, -1.5f, 4.0f, 0.9f);
        AddLine(sink.ptr, -3.5f, 2.8f, -3.5f, 5.5f);
        AddLine(sink.ptr, 0.0f, 2.8f, 0.0f, 5.5f);
        AddLine(sink.ptr, 3.5f, 2.8f, 3.5f, 5.5f);
        break;
    case 7:
        sink.ptr->BeginFigure(D2D1::Point2F(-6.0f, -1.8f), D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddLine(D2D1::Point2F(0.0f, -5.6f));
        sink.ptr->AddLine(D2D1::Point2F(6.0f, -1.8f));
        sink.ptr->AddLine(D2D1::Point2F(0.0f, 2.0f));
        sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink.ptr->BeginFigure(D2D1::Point2F(-6.0f, 2.2f), D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddLine(D2D1::Point2F(0.0f, 5.8f));
        sink.ptr->AddLine(D2D1::Point2F(6.0f, 2.2f));
        sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
        break;
    case 2:
    case 12:
        AddRect(sink.ptr, -4.2f, -4.2f, 4.2f, 4.2f);
        AddRect(sink.ptr, -1.6f, -1.6f, 1.6f, 1.6f);
        AddLine(sink.ptr, -2.0f, -6.5f, -2.0f, -4.2f);
        AddLine(sink.ptr, 2.0f, -6.5f, 2.0f, -4.2f);
        AddLine(sink.ptr, -2.0f, 4.2f, -2.0f, 6.5f);
        AddLine(sink.ptr, 2.0f, 4.2f, 2.0f, 6.5f);
        AddLine(sink.ptr, -6.5f, 0.0f, -4.2f, 0.0f);
        AddLine(sink.ptr, 4.2f, 0.0f, 6.5f, 0.0f);
        break;
    case 3:
        sink.ptr->BeginFigure(D2D1::Point2F(0.0f, -5.6f), D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddArc(D2D1::ArcSegment(D2D1::Point2F(0.0f, 5.6f), D2D1::SizeF(5.6f, 5.6f), 0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
        sink.ptr->AddArc(D2D1::ArcSegment(D2D1::Point2F(0.0f, -5.6f), D2D1::SizeF(5.6f, 5.6f), 0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
        sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);
        AddLine(sink.ptr, 0.0f, -3.0f, 0.0f, 0.3f);
        AddLine(sink.ptr, 0.0f, 0.3f, 2.6f, 1.6f);
        break;
    case 16:
        AddLine(sink.ptr, -1.3f, -5.8f, -1.3f, 1.8f);
        AddLine(sink.ptr, 1.3f, -5.8f, 1.3f, 1.8f);
        sink.ptr->BeginFigure(D2D1::Point2F(-2.6f, 3.6f), D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddArc(D2D1::ArcSegment(D2D1::Point2F(2.6f, 3.6f), D2D1::SizeF(2.6f, 2.6f), 0.0f,
            D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
        sink.ptr->AddArc(D2D1::ArcSegment(D2D1::Point2F(-2.6f, 3.6f), D2D1::SizeF(2.6f, 2.6f), 0.0f,
            D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
        sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);
        AddLine(sink.ptr, 3.0f, -3.2f, 5.0f, -3.2f);
        AddLine(sink.ptr, 3.0f, -0.6f, 5.0f, -0.6f);
        break;
    case 19:
        AddRect(sink.ptr, -6.2f, -3.6f, 4.4f, 3.6f);
        AddRect(sink.ptr, 4.4f, -1.6f, 6.4f, 1.6f);
        AddLine(sink.ptr, -3.6f, -1.4f, -3.6f, 1.4f);
        AddLine(sink.ptr, -0.8f, -1.4f, -0.8f, 1.4f);
        AddLine(sink.ptr, 2.0f, -1.4f, 2.0f, 1.4f);
        break;
    case 20:
        sink.ptr->BeginFigure(D2D1::Point2F(0.0f, -6.0f), D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddLine(D2D1::Point2F(5.0f, -3.6f));
        sink.ptr->AddLine(D2D1::Point2F(4.6f, 1.6f));
        sink.ptr->AddLine(D2D1::Point2F(0.0f, 6.0f));
        sink.ptr->AddLine(D2D1::Point2F(-4.6f, 1.6f));
        sink.ptr->AddLine(D2D1::Point2F(-5.0f, -3.6f));
        sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);
        break;
    case 1:
        AddRect(sink.ptr, -4.4f, -5.2f, -1.2f, 5.2f);
        AddRect(sink.ptr, 1.2f, -5.2f, 4.4f, 5.2f);
        break;
    case 4:
    case 10:
        AddLine(sink.ptr, -5.8f, -3.8f, 5.8f, -3.8f);
        AddLine(sink.ptr, -5.8f, 0.0f, 5.8f, 0.0f);
        AddLine(sink.ptr, -5.8f, 3.8f, 5.8f, 3.8f);
        AddLine(sink.ptr, -2.0f, -5.4f, -2.0f, -2.2f);
        AddLine(sink.ptr, 2.2f, -1.6f, 2.2f, 1.6f);
        AddLine(sink.ptr, -0.4f, 2.2f, -0.4f, 5.4f);
        break;
    case 11:
    case 8:
        AddRect(sink.ptr, -5.4f, -5.4f, 5.4f, 5.4f);
        AddLine(sink.ptr, -3.0f, 0.0f, 3.0f, 0.0f);
        AddLine(sink.ptr, 0.0f, -3.0f, 0.0f, 3.0f);
        break;
    case 13:
        AddLine(sink.ptr, 0.0f, -6.2f, 0.0f, 6.2f);
        AddLine(sink.ptr, -5.4f, -3.1f, 5.4f, 3.1f);
        AddLine(sink.ptr, -5.4f, 3.1f, 5.4f, -3.1f);
        break;
    case 9:
        AddRect(sink.ptr, -5.8f, -4.6f, 5.8f, 4.6f);
        AddLine(sink.ptr, -5.8f, -1.8f, 5.8f, -1.8f);
        break;
    case 5:
    case 17:
        sink.ptr->BeginFigure(D2D1::Point2F(-6.0f, -1.2f), D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddArc(D2D1::ArcSegment(D2D1::Point2F(6.0f, -1.2f), D2D1::SizeF(7.4f, 7.4f), 0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
        sink.ptr->BeginFigure(D2D1::Point2F(-3.4f, 1.6f), D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddArc(D2D1::ArcSegment(D2D1::Point2F(3.4f, 1.6f), D2D1::SizeF(4.4f, 4.4f), 0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
        AddRect(sink.ptr, -1.0f, 3.8f, 1.0f, 5.8f);
        break;
    case 6:
        AddRect(sink.ptr, -6.0f, -4.4f, 6.0f, 2.8f);
        AddLine(sink.ptr, -2.6f, 5.4f, 2.6f, 5.4f);
        AddLine(sink.ptr, 0.0f, 2.8f, 0.0f, 5.4f);
        break;
    case 14:
        sink.ptr->BeginFigure(D2D1::Point2F(-3.8f, 2.6f), D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddLine(D2D1::Point2F(-3.8f, -1.2f));
        sink.ptr->AddArc(D2D1::ArcSegment(D2D1::Point2F(3.8f, -1.2f), D2D1::SizeF(3.8f, 3.8f), 0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        sink.ptr->AddLine(D2D1::Point2F(3.8f, 2.6f));
        sink.ptr->AddLine(D2D1::Point2F(5.2f, 3.4f));
        sink.ptr->AddLine(D2D1::Point2F(-5.2f, 3.4f));
        sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);
        AddLine(sink.ptr, -5.6f, -5.2f, 5.6f, 5.2f);
        break;
    case 18:
    default:
        sink.ptr->BeginFigure(D2D1::Point2F(-6.2f, 1.0f), D2D1_FIGURE_BEGIN_HOLLOW);
        sink.ptr->AddLine(D2D1::Point2F(-3.0f, 1.0f));
        sink.ptr->AddLine(D2D1::Point2F(-1.4f, -4.6f));
        sink.ptr->AddLine(D2D1::Point2F(1.0f, 4.2f));
        sink.ptr->AddLine(D2D1::Point2F(3.0f, -1.6f));
        sink.ptr->AddLine(D2D1::Point2F(6.2f, -1.6f));
        sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);
        break;
    }

    if (FAILED(sink.ptr->Close())) { geo->Release(); return nullptr; }
    return geo;
}

void DrawLockMini(const UiResources& ui, float cx, float cy, const D2D1_COLOR_F& col) noexcept {
    draw::FillRoundRect(ui, D2D1::RectF(cx - 4.5f, cy - 0.5f, cx + 4.5f, cy + 5.5f), 1.5f, col);
    draw::DrawRoundRect(ui, D2D1::RectF(cx - 3.0f, cy - 5.0f, cx + 3.0f, cy + 0.5f), 2.5f, col, 1.4f);
}

void DrawUniformBrandToggle(const UiResources& ui,
                            const D2D1_RECT_F& rect,
                            float animPos,
                            bool hovered,
                            bool locked,
                            ID2D1LinearGradientBrush* brOn,
                            ID2D1LinearGradientBrush* brOnHover) noexcept {
    const float h = rect.bottom - rect.top;
    const float r = h * 0.5f;
    const float t = (std::clamp)(animPos, 0.0f, 1.0f);

    if (locked) {
        draw::FillRoundRect(ui, rect, r, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, rect, r, Theme::BORDER_DEFAULT, 1.0f);
        draw::FillCircle(ui, rect.left + r, (rect.top + rect.bottom) * 0.5f, r - 3.0f, Theme::TEXT_MUTED);
        return;
    }

    if (t >= 0.5f) {
        FillRoundRectVertCached(ui, hovered ? brOnHover : brOn, rect, r, Theme::ACCENT_PRIMARY);
    } else {
        draw::FillRoundRect(ui, rect, r, hovered ? Theme::BG_SURFACE_HOVER : Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, rect, r, hovered ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT, 1.0f);
    }

    const float thumbR = (std::max)(3.0f, r - 3.0f);
    const float minX = rect.left + r;
    const float maxX = rect.right - r;
    const float cx = minX + (maxX - minX) * t;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    draw::FillCircle(ui, cx, cy, thumbR, Theme::TEXT_ON_ACCENT);
    if (t < 0.5f) {
        draw::DrawCircle(ui, cx, cy, thumbR, Theme::BORDER_DEFAULT, 1.0f);
    }
}

} // namespace

TurboView::TurboView() {
    // Default: ONLY Group 0 ("Bộ nhớ & CPU") is expanded! Groups 1, 2, 3 start collapsed!
    for (int g = 0; g < kGroupCount; ++g) {
        auto& ga = groupAnims_[static_cast<size_t>(g)];
        ga.expanded = (g == 0);
        ga.pos = ga.expanded ? 1.0f : 0.0f;
        ga.startPos = ga.pos;
        ga.targetPos = ga.pos;
        ga.elapsed = kGroupAnimSec;
        ga.animating = false;
    }
    SyncOptionToggleTargets(false);
}

TurboView::~TurboView() {
    ReleaseCachedResources();
}

void TurboView::SetOptions(const TurboOptions& opts) {
    options_ = opts;
    if (!cpuIsoSupported_) {
        options_.cpuCoreIsolation = false;
    }
    SyncOptionToggleTargets(!lastReducedMotion_);
}

TurboOptions TurboView::GetOptions() const noexcept {
    return options_;
}

void TurboView::SetTurboStatus(const TurboStatus& status) {
    const bool wasActive = status_.active;
    status_ = status;
    if (status_.active && !wasActive) {
        sessionReportDismissed_ = false;
        showLiveSessionReport_ = false;
    } else if (!status_.active && wasActive) {
        showLiveSessionReport_ = false;
    }
    if (status_.ramTotalMB > 0) {
        StartRamSweepAnimation(static_cast<float>(status_.ramUsedPercent), ramSweepInitialized_);
    }
}

void TurboView::SetLiveMetrics(const TurboLiveMetrics& metrics) {
    metrics_ = metrics;
    if (metrics_.ramTotalMB > 0) {
        StartRamSweepAnimation(static_cast<float>(metrics_.ramUsedPercent), ramSweepInitialized_);
    }
}

void TurboView::SetLastRamFreedMB(uint64_t freedMB) {
    lastRamFreedMB_ = freedMB;
}

void TurboView::SetBusy(bool busy) {
    busy_ = busy;
}

void TurboView::SetPurgingRam(bool purging) {
    purgingRam_ = purging;
}

void TurboView::TriggerDoorOpenAnimation() noexcept {
    ramSweepInitialized_ = false;
    if (metrics_.ramTotalMB > 0) {
        StartRamSweepAnimation(static_cast<float>(metrics_.ramUsedPercent), !lastReducedMotion_);
    }
}

void TurboView::SetFreezableApps(std::vector<FreezableAppEntry> apps) {
    freezableApps_ = std::move(apps);
}

void TurboView::SetLastSessionReport(const TurboSessionReport& report) {
    lastSessionReport_ = report;
    if (report.valid) {
        sessionReportDismissed_ = false;
    }
}

void TurboView::SetNewModuleIds(std::unordered_set<std::string> ids) {
    newModuleIds_ = std::move(ids);
}

void TurboView::SetHardwareContext(uint32_t logicalCores,
                                   bool cpuIsoSupported,
                                   const std::wstring& cpuIsoLockReason,
                                   bool isLaptop,
                                   bool wifiLocked) {
    logicalCores_ = logicalCores;
    cpuIsoSupported_ = cpuIsoSupported;
    if (!cpuIsoLockReason.empty()) {
        cpuIsoLockReason_ = cpuIsoLockReason;
    } else if (!cpuIsoSupported_) {
        cpuIsoLockReason_ = L"Cần CPU từ 6 luồng trở lên (máy hiện có " + std::to_wstring(logicalCores_) + L" luồng)";
    }
    isLaptop_ = isLaptop;
    wifiLocked_ = wifiLocked;
    if (!cpuIsoSupported_) {
        options_.cpuCoreIsolation = false;
        SyncOptionToggleTargets(false);
    }
    modLayoutsDirty_ = true;
}

void TurboView::SetHardwareSummary(const std::wstring& modelAndSpecs,
                                   const std::wstring& recommendedProfileVi) {
    hwModelAndSpecs_ = modelAndSpecs;
    hwRecommendedProfileVi_ = recommendedProfileVi;
}

void TurboView::SetExpandedModuleForTest(int modIdx) noexcept {
    if (modIdx < 0 || modIdx >= kModuleCount) {
        expandedModIdx_ = -1;
        collapsingModIdx_ = -1;
        expandAnimT_ = 0.0f;
        collapseAnimT_ = 0.0f;
        accordionAnimating_ = false;
        scrollToExpandedPending_ = false;
        return;
    }
    const int grp = FindGroupForModule(modIdx);
    if (grp >= 0 && grp < kGroupCount) {
        auto& ga = groupAnims_[static_cast<size_t>(grp)];
        ga.expanded = true;
        ga.pos = 1.0f;
        ga.startPos = 1.0f;
        ga.targetPos = 1.0f;
        ga.elapsed = kGroupAnimSec;
        ga.animating = false;
    }
    expandedModIdx_ = modIdx;
    collapsingModIdx_ = -1;
    expandAnimT_ = 1.0f;
    collapseAnimT_ = 0.0f;
    accordionAnimating_ = false;
    scrollToExpandedPending_ = true;
}

void TurboView::SetOnActivateTurbo(std::function<void(const TurboOptions&)> cb) {
    onActivateTurbo_ = std::move(cb);
}

void TurboView::SetOnDeactivateTurbo(std::function<void()> cb) {
    onDeactivateTurbo_ = std::move(cb);
}

void TurboView::SetOnPurgeRamNow(std::function<void()> cb) {
    onPurgeRamNow_ = std::move(cb);
}

void TurboView::SetOnRefreshMetrics(std::function<void()> cb) {
    onRefreshMetrics_ = std::move(cb);
}

void TurboView::SetOnOptionsChanged(std::function<void(const TurboOptions&)> cb) {
    onOptionsChanged_ = std::move(cb);
}

void TurboView::SetOnResetDefaultOptions(std::function<void()> cb) {
    onResetDefaultOptions_ = std::move(cb);
}

void TurboView::SetOnDisableAllOptions(std::function<void()> cb) {
    onDisableAllOptions_ = std::move(cb);
}

void TurboView::SetOnScanFreezableApps(std::function<void()> cb) {
    onScanFreezableApps_ = std::move(cb);
}

void TurboView::SetOnSaveSessionReport(std::function<void()> cb) {
    onSaveSessionReport_ = std::move(cb);
}

void TurboView::SetOnMarkModuleSeen(std::function<void(const std::string&)> cb) {
    onMarkModuleSeen_ = std::move(cb);
}

bool TurboView::IsModuleLocked(int modIdx) const noexcept {
    return (modIdx == 12) && !cpuIsoSupported_;
}

bool TurboView::IsModuleNew(int modIdx) const noexcept {
    if (modIdx < 12 || modIdx >= kModuleCount || newModuleIds_.empty()) {
        return false;
    }
    return newModuleIds_.find(kModuleMeta[static_cast<size_t>(modIdx)].moduleId) != newModuleIds_.end();
}

void TurboView::MarkModuleSeenIfNew(int modIdx) {
    if (modIdx < 12 || modIdx >= kModuleCount || newModuleIds_.empty()) {
        return;
    }
    const std::string id(kModuleMeta[static_cast<size_t>(modIdx)].moduleId);
    if (newModuleIds_.erase(id) > 0u && onMarkModuleSeen_) {
        onMarkModuleSeen_(id);
    }
}

bool TurboView::IsFreezeAppSelected(const std::wstring& exeName) const noexcept {
    for (const auto& s : options_.freezeTargetExes) {
        if (EqualsIgnoreCaseW(s, exeName)) {
            return true;
        }
    }
    return false;
}

void TurboView::ToggleFreezeApp(const std::wstring& exeName) {
    for (auto it = options_.freezeTargetExes.begin(); it != options_.freezeTargetExes.end(); ++it) {
        if (EqualsIgnoreCaseW(*it, exeName)) {
            options_.freezeTargetExes.erase(it);
            options_.profile = TurboProfile::Custom;
            if (onOptionsChanged_) {
                onOptionsChanged_(options_);
            }
            return;
        }
    }
    options_.freezeTargetExes.push_back(exeName);
    options_.profile = TurboProfile::Custom;
    if (onOptionsChanged_) {
        onOptionsChanged_(options_);
    }
}

int TurboView::EffectiveProcessDelta() const noexcept {
    if (status_.active && status_.processesReduced > 0) {
        return status_.processesReduced;
    }
    if (metrics_.processDelta > 0) {
        return metrics_.processDelta;
    }
    return 0;
}

int TurboView::FindGroupForModule(int modIdx) const noexcept {
    for (int g = 0; g < kGroupCount; ++g) {
        const auto& grp = kModuleGroups[static_cast<size_t>(g)];
        for (size_t k = 0; k < grp.count; ++k) {
            if (grp.indices[k] == modIdx) {
                return g;
            }
        }
    }
    return 0;
}

std::wstring TurboView::BuildHardwareSuggestionLine() const {
    if (!hwModelAndSpecs_.empty()) {
        if (!hwRecommendedProfileVi_.empty()) {
            return hwModelAndSpecs_ + L": gợi ý " + hwRecommendedProfileVi_;
        }
        return hwModelAndSpecs_;
    }
    if (isLaptop_) {
        return L"Laptop (" + std::to_wstring((std::max)(1u, logicalCores_)) +
               L" luồng): gợi ý Làm việc (Cân bằng pin)";
    }
    return L"Máy tính để bàn (" + std::to_wstring((std::max)(1u, logicalCores_)) +
           L" luồng): gợi ý Game";
}

std::vector<TurboView::MetricTileData> TurboView::BuildVisibleMetricTiles() const {
    std::vector<MetricTileData> tiles;
    tiles.reserve(4u);

    if (metrics_.ramTotalMB > 0u) {
        MetricTileData t{};
        t.label = L"RAM trống";
        t.value = FormatGbOneDecimal(metrics_.ramAvailMB) + L" GB";
        t.dotColor = Theme::OD31_LED_RAM;
        if (status_.active && metrics_.hasBaseline && metrics_.baselineRamAvailMB > 0u) {
            const int64_t diffMb = static_cast<int64_t>(metrics_.ramAvailMB) -
                                   static_cast<int64_t>(metrics_.baselineRamAvailMB);
            if (diffMb >= 64) {
                t.deltaText = L"▲ +" + std::to_wstring(diffMb) + L" MB";
                t.deltaTone = 1;
            } else if (diffMb <= -64) {
                t.deltaText = L"▼ " + std::to_wstring(diffMb) + L" MB";
                t.deltaTone = -1;
            } else {
                t.deltaText = L"Ổn định";
                t.deltaTone = 0;
            }
        }
        tiles.push_back(std::move(t));
    }

    if (metrics_.pingMs >= 0) {
        MetricTileData t{};
        t.label = L"Độ trễ";
        t.value = std::to_wstring(metrics_.pingMs) + L" ms";
        t.dotColor = Theme::OD31_LED_PING;
        if (status_.active && metrics_.hasBaseline && metrics_.baselinePingMs >= 0) {
            const int diff = metrics_.pingMs - metrics_.baselinePingMs;
            if (diff <= -2) {
                t.deltaText = L"▼ " + std::to_wstring(diff) + L" ms";
                t.deltaTone = 1;
            } else if (diff >= 5) {
                t.deltaText = L"▲ +" + std::to_wstring(diff) + L" ms";
                t.deltaTone = -1;
            } else {
                t.deltaText = L"Ổn định";
                t.deltaTone = 0;
            }
        }
        tiles.push_back(std::move(t));
    }

    if (metrics_.cpuFreqGHz > 0.05) {
        MetricTileData t{};
        t.label = L"Xung CPU";
        t.value = FormatTwoDecimals(metrics_.cpuFreqGHz) + L" GHz";
        t.dotColor = Theme::OD31_LED_CPU;
        if (status_.active && metrics_.hasBaseline && metrics_.baselineCpuGHz > 0.05) {
            const double diff = metrics_.cpuFreqGHz - metrics_.baselineCpuGHz;
            if (diff >= 0.08) {
                t.deltaText = L"▲ +" + FormatTwoDecimals(diff);
                t.deltaTone = 1;
            } else if (diff <= -0.15) {
                t.deltaText = L"▼ -" + FormatTwoDecimals(-diff);
                t.deltaTone = -1;
            } else {
                t.deltaText = L"Ổn định";
                t.deltaTone = 0;
            }
        }
        tiles.push_back(std::move(t));
    }

    const uint32_t procCnt = (status_.active && status_.processCount > 0u)
        ? status_.processCount
        : metrics_.totalProcesses;
    if (procCnt > 0u) {
        MetricTileData t{};
        t.label = L"Tiến trình";
        t.value = std::to_wstring(procCnt);
        t.dotColor = Theme::OD31_LED_PROC;
        if (status_.active && metrics_.hasBaseline && metrics_.baselineProcesses > 0u) {
            const int diff = static_cast<int>(procCnt) - static_cast<int>(metrics_.baselineProcesses);
            if (diff <= -1) {
                t.deltaText = L"▼ " + std::to_wstring(diff);
                t.deltaTone = 1;
            } else if (diff >= 5) {
                t.deltaText = L"▲ +" + std::to_wstring(diff);
                t.deltaTone = -1;
            } else {
                t.deltaText = L"Ổn định";
                t.deltaTone = 0;
            }
        }
        tiles.push_back(std::move(t));
    }

    return tiles;
}

std::wstring TurboView::BuildModuleMetricChip(int modIdx) const {
    const uint64_t freed = (metrics_.sessionRamFreedMB > 0u)
        ? metrics_.sessionRamFreedMB
        : ((status_.ramFreedMB > 0u) ? status_.ramFreedMB : lastRamFreedMB_);
    const int procDelta = EffectiveProcessDelta();

    switch (modIdx) {
    case 0:
        if (status_.active && metrics_.hasBaseline) {
            const int64_t netDeltaMB = static_cast<int64_t>(metrics_.ramAvailMB) -
                                       static_cast<int64_t>(metrics_.baselineRamAvailMB);
            const double netGb = static_cast<double>(netDeltaMB) / 1024.0;
            if (std::fabs(netGb) < 0.05) return L"±0.0 GB";
            wchar_t b[24]{};
            ::swprintf_s(b, L"%+.1f GB", netGb);
            return b;
        }
        if (freed >= 1024u) return L"~" + FormatGbOneDecimal(freed) + L" GB";
        if (freed > 0u) return L"~" + std::to_wstring(freed) + L" MB";
        return status_.active ? L"Đã xả" : L"Nhẹ";
    case 1:
        if (status_.active) {
            const int svc = (metrics_.activeServicesPaused > 0) ? metrics_.activeServicesPaused : status_.servicesPaused;
            return std::to_wstring(svc) + L" dịch vụ";
        }
        return (metrics_.runningTargetServices > 0)
            ? (std::to_wstring(metrics_.runningTargetServices) + L" tác vụ")
            : L"An toàn";
    case 2:
        return (metrics_.cpuFreqGHz > 0.05) ? (FormatTwoDecimals(metrics_.cpuFreqGHz) + L" GHz") : L"Hiệu suất";
    case 3: {
        const double trMs = (metrics_.actualTimerResMs > 0.05) ? metrics_.actualTimerResMs : status_.actualTimerResMs;
        if (trMs > 0.05) {
            return FormatTwoDecimals(trMs) + L" ms";
        }
        return L"Nhịp mượt";
    }
    case 4:
        return L"Hạ nền";
    case 5:
        return (metrics_.pingMs >= 0) ? (std::to_wstring(metrics_.pingMs) + L" ms") : L"Ổn định";
    case 6:
        return L"Nhẹ đồ họa";
    case 7:
        return (status_.active && status_.tempCleanedMB > 0u)
            ? (L"+" + std::to_wstring(status_.tempCleanedMB) + L" MB")
            : L"Tệp tạm";
    case 8:
        return options_.autoTurboGames ? L"Theo dõi" : L"Tắt";
    case 9:
        return status_.ultraLightActive ? L"Đang bật" : L"Thủ công";
    case 10:
        if (status_.active && procDelta > 0) return L"-" + std::to_wstring(procDelta) + L" tiến trình";
        return options_.deepBloatProcessCut ? L"An toàn" : L"Tắt";
    case 11:
        return (status_.active && options_.dynamicGamePriority) ? L"Đang ưu tiên" : L"Tự động";
    case 12:
        if (IsModuleLocked(12)) return L"Đã khóa";
        return (logicalCores_ >= 6u) ? (std::to_wstring(logicalCores_) + L" luồng") : L"Tách nhân";
    case 13: {
        const int frz = (metrics_.frozenAppsCount > 0) ? metrics_.frozenAppsCount : status_.frozenAppsCount;
        if (status_.active && frz > 0) return std::to_wstring(frz) + L" đang treo";
        if (!options_.freezeTargetExes.empty()) return L"Chọn " + std::to_wstring(options_.freezeTargetExes.size());
        return L"Tự chọn";
    }
    case 14:
        return L"Yên tĩnh";
    case 15:
        return status_.active ? L"Đang chờ" : L"Tự động";
    case 16:
        if (metrics_.thermalThrottling) return L"Hạ xung";
        return metrics_.thermalGuardRunning ? L"Đang bảo vệ" : L"Sẵn sàng";
    case 17:
        return L"Ưu tiên mạng";
    case 18:
        if (metrics_.hasFps && metrics_.avgFps > 0.5) {
            return std::to_wstring(static_cast<int>(std::lround(metrics_.avgFps))) + L" FPS";
        }
        return L"Đo thật";
    case 19:
        if (metrics_.batterySaverStepped) return L"Bảo vệ pin";
        return isLaptop_ ? L"Laptop" : L"Sẵn sàng";
    case 20:
        return secReliefConfirmArmed_ ? L"Bấm lại để xác nhận" : L"Opt-in • Rủi ro";
    default:
        return L"";
    }
}

float TurboView::ComputeModuleDrawerHeight(int modIdx) const noexcept {
    float h = 98.0f;
    if (modIdx == 13) {
        const size_t shownApps = (std::min)(freezableApps_.size(), kMaxInlineFreezeApps);
        const size_t rows = (shownApps == 0u) ? 1u : ((shownApps + 1u) / 2u);
        h += 32.0f + static_cast<float>(rows) * 26.0f + 8.0f;
    }
    return h;
}

float TurboView::GetModuleExpandProgress(int modIdx) const noexcept {
    if (modIdx == expandedModIdx_) {
        return EaseOutCubic(expandAnimT_);
    }
    if (modIdx == collapsingModIdx_) {
        return 1.0f - EaseOutCubic(collapseAnimT_);
    }
    return 0.0f;
}

void TurboView::ToggleGroupExpanded(int groupIdx) noexcept {
    if (groupIdx < 0 || groupIdx >= kGroupCount) {
        return;
    }
    auto& ga = groupAnims_[static_cast<size_t>(groupIdx)];
    ga.expanded = !ga.expanded;
    const float target = ga.expanded ? 1.0f : 0.0f;
    if (lastReducedMotion_ || SmoothScrollController::IsReducedMotionEnabled()) {
        ga.pos = target;
        ga.startPos = target;
        ga.targetPos = target;
        ga.elapsed = kGroupAnimSec;
        ga.animating = false;
    } else {
        ga.startPos = ga.pos;
        ga.targetPos = target;
        ga.elapsed = 0.0f;
        ga.animating = true;
    }
}

void TurboView::ToggleExpandModule(int modIdx) noexcept {
    if (modIdx < 0 || modIdx >= kModuleCount) {
        return;
    }
    if (modIdx != 20) {
        secReliefConfirmArmed_ = false;
    }
    const bool instant = lastReducedMotion_ || SmoothScrollController::IsReducedMotionEnabled();
    if (expandedModIdx_ == modIdx) {
        if (instant) {
            expandedModIdx_ = -1;
            collapsingModIdx_ = -1;
            expandAnimT_ = 0.0f;
            collapseAnimT_ = 0.0f;
            accordionAnimating_ = false;
        } else {
            collapsingModIdx_ = modIdx;
            expandedModIdx_ = -1;
            collapseAnimT_ = 0.0f;
            accordionAnimating_ = true;
        }
    } else {
        if (instant) {
            collapsingModIdx_ = -1;
            expandedModIdx_ = modIdx;
            expandAnimT_ = 1.0f;
            collapseAnimT_ = 0.0f;
            accordionAnimating_ = false;
        } else {
            collapsingModIdx_ = expandedModIdx_;
            expandedModIdx_ = modIdx;
            expandAnimT_ = 0.0f;
            collapseAnimT_ = 0.0f;
            accordionAnimating_ = true;
        }
    }
}

void TurboView::StartRamSweepAnimation(float targetPct, bool animate) noexcept {
    const float clamped = (std::clamp)(targetPct, 0.0f, 100.0f);
    if (!animate || lastReducedMotion_ || SmoothScrollController::IsReducedMotionEnabled()) {
        displayedRamPct_ = clamped;
        ramSweepStartPct_ = clamped;
        ramSweepTargetPct_ = clamped;
        ramSweepElapsed_ = kRamSweepSec;
        ramSweepAnimating_ = false;
        ramSweepInitialized_ = true;
        return;
    }
    if (!ramSweepInitialized_) {
        displayedRamPct_ = 0.0f;
        ramSweepStartPct_ = 0.0f;
        ramSweepTargetPct_ = clamped;
        ramSweepElapsed_ = 0.0f;
        ramSweepAnimating_ = (clamped > 0.5f);
        ramSweepInitialized_ = true;
        return;
    }
    if (std::fabs(ramSweepTargetPct_ - clamped) > 0.25f) {
        ramSweepStartPct_ = displayedRamPct_;
        ramSweepTargetPct_ = clamped;
        ramSweepElapsed_ = 0.0f;
        ramSweepAnimating_ = true;
    }
}

void TurboView::SyncOptionToggleTargets(bool animate) noexcept {
    const bool doAnim = animate && !lastReducedMotion_ && !SmoothScrollController::IsReducedMotionEnabled();
    for (int i = 0; i < kModuleCount; ++i) {
        const float target = (!IsModuleLocked(i) && options_.GetModuleEnabled(i)) ? 1.0f : 0.0f;
        ToggleAnimState& st = toggleAnims_[static_cast<size_t>(i)];
        if (!doAnim) {
            st.pos = target;
            st.startPos = target;
            st.targetPos = target;
            st.elapsed = kToggleAnimSec;
            st.animating = false;
        } else if (std::fabs(st.targetPos - target) > 0.01f) {
            st.startPos = st.pos;
            st.targetPos = target;
            st.elapsed = 0.0f;
            st.animating = true;
        }
    }
}

float TurboView::TargetCoreScale() const noexcept {
    if (busy_) return 0.98f;
    if (pressed_.kind == HitKind::GaugeCenterOrb) return 0.955f;
    if (hover_.kind == HitKind::GaugeCenterOrb) return 1.025f;
    return 1.0f;
}

float TurboView::TargetActiveBlend() const noexcept {
    return status_.active ? 1.0f : 0.0f;
}

float TurboView::TargetPlasmaGlow() const noexcept {
    return (status_.active || busy_ || hover_.kind == HitKind::GaugeCenterOrb) ? 1.0f : 0.0f;
}

float TurboView::TargetStopHoverBlend() const noexcept {
    return (status_.active && !busy_ && hover_.kind == HitKind::GaugeCenterOrb) ? 1.0f : 0.0f;
}

float TurboView::TargetReadyHoverBlend() const noexcept {
    return (!status_.active && !busy_ && hover_.kind == HitKind::GaugeCenterOrb) ? 1.0f : 0.0f;
}

bool TurboView::HasContinuousRotation() const noexcept {
    // Only spin while actively transitioning (busy_). Once active, settle cleanly to static
    // active ring so 2C/4T laptops & Intel UHD stay 100% stutter-free (0% GPU spin)!
    return busy_ ||
           std::fabs(curOuterVelDeg_) > kVelSnapEps ||
           std::fabs(curInnerVelDeg_) > kVelSnapEps;
}

bool TurboView::HasTransientAnimation() const noexcept {
    if (ramSweepAnimating_ || accordionAnimating_ || rightScroll_.IsAnimating()) {
        return true;
    }
    for (const auto& ga : groupAnims_) {
        if (ga.animating) {
            return true;
        }
    }
    if (std::fabs(coreScale_ - TargetCoreScale()) > kScaleSnapEps ||
        std::fabs(activeBlend_ - TargetActiveBlend()) > kBlendSnapEps ||
        std::fabs(plasmaGlow_ - TargetPlasmaGlow()) > kBlendSnapEps ||
        std::fabs(stopHoverBlend_ - TargetStopHoverBlend()) > kBlendSnapEps ||
        std::fabs(readyHoverBlend_ - TargetReadyHoverBlend()) > kBlendSnapEps) {
        return true;
    }
    for (const auto& st : toggleAnims_) {
        if (st.animating) {
            return true;
        }
    }
    return false;
}

void TurboView::EnsureCachedResources(const UiResources& ui) const noexcept {
    if (!ui.rt || !ui.factory) {
        return;
    }

    if (ui.factory != cachedFactory_) {
        SafeRelease(roundStrokeStyle_);
        SafeRelease(hudDashStrokeStyle_);
        SafeRelease(sightTicksGeo_);
        SafeRelease(chronoMajorTicksGeo_);
        SafeRelease(chronoMinorTicksGeo_);
        SafeRelease(ramTrackArcGeo_);
        SafeRelease(ramGrooveRimGeo_);
        SafeRelease(outerOrbit3ArcGeo_);
        SafeRelease(innerOrbit3ArcGeo_);
        SafeRelease(turbineHexFrameGeo_);
        SafeRelease(turbineBladesGeo_);
        SafeRelease(powerOffArcGeo_);
        SafeRelease(busySpinnerArcGeo_);
        for (auto*& g : moduleIconGeos_) {
            SafeRelease(g);
        }
        cachedFactory_ = ui.factory;

        const D2D1_STROKE_STYLE_PROPERTIES roundProps = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
        (void)ui.factory->CreateStrokeStyle(roundProps, nullptr, 0, &roundStrokeStyle_);

        constexpr float kDashes[2] = {3.0f, 3.0f};
        const D2D1_STROKE_STYLE_PROPERTIES dashProps = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER,
            10.0f, D2D1_DASH_STYLE_CUSTOM, 0.0f);
        (void)ui.factory->CreateStrokeStyle(dashProps, kDashes, 2, &hudDashStrokeStyle_);

        sightTicksGeo_       = BuildSightTicksGeometry(ui.factory);
        chronoMajorTicksGeo_ = BuildChronoTicksGeometry(ui.factory, true);
        chronoMinorTicksGeo_ = BuildChronoTicksGeometry(ui.factory, false);
        ramTrackArcGeo_      = BuildArcGeometry(ui.factory, kRamArcRadius, kRamArcStartDeg, kRamArcSweepDeg);
        ramGrooveRimGeo_     = BuildArcGeometry(ui.factory, kRamGrooveRimRadius, kRamArcStartDeg, kRamArcSweepDeg);
        outerOrbit3ArcGeo_   = BuildMultiArcOrbitGeometry(ui.factory, kOuterOrbitRadius, kOuterOrbitStartsDeg.data(), kOuterOrbitStartsDeg.size(), kOuterOrbitSweepDeg);
        innerOrbit3ArcGeo_   = BuildMultiArcOrbitGeometry(ui.factory, kInnerOrbitRadius, kInnerOrbitStartsDeg.data(), kInnerOrbitStartsDeg.size(), kInnerOrbitSweepDeg);
        turbineHexFrameGeo_  = BuildTurbineHexFrameGeometry(ui.factory);
        turbineBladesGeo_    = BuildTurbineBladesGeometry(ui.factory);
        powerOffArcGeo_      = BuildPowerOffArcGeometry(ui.factory);
        busySpinnerArcGeo_   = BuildArcGeometry(ui.factory, 7.0f, -90.0f, 250.0f);
        for (int i = 0; i < kModuleCount; ++i) {
            moduleIconGeos_[static_cast<size_t>(i)] = BuildModuleIconGeometry(ui.factory, i);
        }
    }

    if (ui.dw && ui.dw != cachedDw_) {
        ReleaseModuleTextLayouts();
        SafeRelease(fontHeader20Bold_);
        SafeRelease(fontHeading145Bold_);
        SafeRelease(fontBtn12Semi_);
        SafeRelease(fontCta135Bold_);
        SafeRelease(fontBadge105Bold_);
        SafeRelease(fontOrbSub95Semi_);
        SafeRelease(fontOrbMain155Bold_);
        SafeRelease(fontOrbMain135Bold_);
        SafeRelease(fontTelemLabel105Semi_);
        SafeRelease(fontTelemVal15Bold_);
        SafeRelease(fontModTitle125Semi_);
        SafeRelease(fontModSub115_);
        cachedDw_ = ui.dw;

        fontHeader20Bold_      = CreateFmt(ui.dw, 20.0f, DWRITE_FONT_WEIGHT_BOLD);
        fontHeading145Bold_    = CreateFmt(ui.dw, 14.5f, DWRITE_FONT_WEIGHT_BOLD);
        fontBtn12Semi_         = CreateFmt(ui.dw, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fontCta135Bold_        = CreateFmt(ui.dw, 13.5f, DWRITE_FONT_WEIGHT_BOLD);
        fontBadge105Bold_      = CreateFmt(ui.dw, 10.5f, DWRITE_FONT_WEIGHT_BOLD);
        fontOrbSub95Semi_      = CreateFmt(ui.dw, 9.5f,  DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fontOrbMain155Bold_    = CreateFmt(ui.dw, 15.5f, DWRITE_FONT_WEIGHT_BOLD);
        fontOrbMain135Bold_    = CreateFmt(ui.dw, 13.5f, DWRITE_FONT_WEIGHT_BOLD);
        fontTelemLabel105Semi_ = CreateFmt(ui.dw, 10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fontTelemVal15Bold_    = CreateFmt(ui.dw, 15.0f, DWRITE_FONT_WEIGHT_BOLD);
        fontModTitle125Semi_   = CreateFmt(ui.dw, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fontModSub115_         = CreateFmt(ui.dw, 11.5f, DWRITE_FONT_WEIGHT_REGULAR);
        modLayoutsDirty_ = true;
    }

    if (ui.rt != cachedRt_) {
        SafeRelease(brCardBg_);
        SafeRelease(brPrimaryBtn_);
        SafeRelease(brPrimaryBtnHover_);
        SafeRelease(brStopBtn_);
        SafeRelease(brPurgeBtn_);
        SafeRelease(brPurgeBtnHover_);
        SafeRelease(brHudHaloOff_);
        SafeRelease(brHudHaloOn_);
        SafeRelease(brBezel_);
        SafeRelease(brPlasmaOff_);
        SafeRelease(brPlasmaHover_);
        SafeRelease(brPlasmaOn_);
        SafeRelease(brCoreOff_);
        SafeRelease(brCoreHover_);
        SafeRelease(brCoreOn_);
        SafeRelease(brCoreStop_);
        SafeRelease(brToggleOn_);
        SafeRelease(brToggleOnHover_);
        SafeRelease(brBottomFade_);
        cachedRt_ = ui.rt;

        brCardBg_          = CreateLinearBrush(ui.rt, Theme::TURBO_PRO_CARD_TOP, Theme::TURBO_PRO_CARD_BOT);
        brPrimaryBtn_      = CreateLinearBrush(ui.rt, Theme::BTN_PRIMARY_TOP, Theme::BTN_PRIMARY_BOTTOM);
        brPrimaryBtnHover_ = CreateLinearBrush(ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
        brStopBtn_         = CreateLinearBrush(ui.rt, Theme::OD29_CORE_STOP_TOP, Theme::OD29_CORE_STOP_BOT);
        brPurgeBtn_        = CreateLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_TOP, Theme::TURBO_PURGE_ICE_BOT);
        brPurgeBtnHover_   = CreateLinearBrush(ui.rt, Theme::TURBO_PURGE_ICE_HOVER_TOP, Theme::TURBO_PURGE_ICE_HOVER_BOT);
        brHudHaloOff_      = CreateRadialBrush2(ui.rt, Theme::OD31_HALO_OFF_CENTER, Theme::OD31_HALO_OFF_EDGE);
        brHudHaloOn_       = CreateRadialBrush2(ui.rt, Theme::OD31_HALO_ON_CENTER, Theme::OD31_HALO_ON_EDGE);
        brBezel_           = CreateLinearBrush3(ui.rt, Theme::OD31_BEZEL_S0, Theme::OD31_BEZEL_S1, Theme::OD31_BEZEL_S2);
        brPlasmaOff_       = CreateLinearBrush(ui.rt, Theme::OD31_PLASMA_OFF_S0, Theme::OD31_PLASMA_OFF_S1);
        brPlasmaHover_     = CreateLinearBrush(ui.rt, Theme::OD31_PLASMA_HOV_S0, Theme::OD31_PLASMA_HOV_S1);
        brPlasmaOn_        = CreateLinearBrush(ui.rt, Theme::OD31_PLASMA_ON_S0, Theme::OD31_PLASMA_ON_S1);
        brCoreOff_         = CreateRadialBrush3(ui.rt, Theme::OD31_CORE_OFF_C0, Theme::OD31_CORE_OFF_C1, Theme::OD31_CORE_OFF_C2, kCoreRadius);
        brCoreHover_       = CreateRadialBrush3(ui.rt, Theme::OD31_CORE_HOV_C0, Theme::OD31_CORE_HOV_C1, Theme::OD31_CORE_HOV_C2, kCoreRadius);
        brCoreOn_          = CreateRadialBrush3(ui.rt, Theme::OD31_CORE_ON_C0, Theme::OD31_CORE_ON_C1, Theme::OD31_CORE_ON_C2, kCoreRadius);
        brCoreStop_        = CreateRadialBrush3(ui.rt, Theme::OD31_CORE_STOP_C0, Theme::OD31_CORE_STOP_C1, Theme::OD31_CORE_STOP_C2, kCoreRadius);
        brToggleOn_        = CreateLinearBrush(ui.rt, Theme::TOGGLE_ON_TOP, Theme::TOGGLE_ON_DEEP_BOT);
        brToggleOnHover_   = CreateLinearBrush(ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
        brBottomFade_      = CreateLinearBrush(ui.rt, Theme::W54_FADE_TOP, Theme::W54_FADE_BOT);
    }
}

void TurboView::RebuildModuleTextLayoutsIfNeeded(IDWriteFactory* dw, float availWidth) const noexcept {
    if (!dw || !fontModTitle125Semi_ || !fontModSub115_) {
        return;
    }
    const float clampedW = (std::max)(120.0f, std::floor(availWidth));
    if (!modLayoutsDirty_ && std::fabs(clampedW - cachedModLayoutW_) < 1.5f) {
        return;
    }
    ReleaseModuleTextLayouts();
    cachedModLayoutW_ = clampedW;
    modLayoutsDirty_ = false;

    for (int i = 0; i < kModuleCount; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const auto& meta = kModuleMeta[idx];
        const bool locked = IsModuleLocked(i);
        const std::wstring_view subTxt = locked ? std::wstring_view(cpuIsoLockReason_) : std::wstring_view(meta.subtitle);

        cachedTitleLayouts_[idx] = CreateSingleLineEllipsisLayout(
            dw, meta.title, fontModTitle125Semi_, clampedW, 20.0f, &cachedTitleWidths_[idx]);
        cachedSubLayouts_[idx] = CreateSingleLineEllipsisLayout(
            dw, subTxt, fontModSub115_, clampedW, 20.0f, nullptr);
    }
}

void TurboView::ReleaseModuleTextLayouts() const noexcept {
    for (auto*& l : cachedTitleLayouts_) SafeRelease(l);
    for (auto*& l : cachedSubLayouts_) SafeRelease(l);
    cachedTitleWidths_.fill(0.0f);
    cachedModLayoutW_ = 0.0f;
    modLayoutsDirty_ = true;
}

void TurboView::ReleaseCachedResources() noexcept {
    ReleaseModuleTextLayouts();
    cachedRt_ = nullptr;
    cachedFactory_ = nullptr;
    cachedDw_ = nullptr;

    SafeRelease(roundStrokeStyle_);
    SafeRelease(hudDashStrokeStyle_);
    SafeRelease(sightTicksGeo_);
    SafeRelease(chronoMajorTicksGeo_);
    SafeRelease(chronoMinorTicksGeo_);
    SafeRelease(ramTrackArcGeo_);
    SafeRelease(ramGrooveRimGeo_);
    SafeRelease(outerOrbit3ArcGeo_);
    SafeRelease(innerOrbit3ArcGeo_);
    SafeRelease(turbineHexFrameGeo_);
    SafeRelease(turbineBladesGeo_);
    SafeRelease(powerOffArcGeo_);
    SafeRelease(busySpinnerArcGeo_);
    for (auto*& g : moduleIconGeos_) SafeRelease(g);

    SafeRelease(fontHeader20Bold_);
    SafeRelease(fontHeading145Bold_);
    SafeRelease(fontBtn12Semi_);
    SafeRelease(fontCta135Bold_);
    SafeRelease(fontBadge105Bold_);
    SafeRelease(fontOrbSub95Semi_);
    SafeRelease(fontOrbMain155Bold_);
    SafeRelease(fontOrbMain135Bold_);
    SafeRelease(fontTelemLabel105Semi_);
    SafeRelease(fontTelemVal15Bold_);
    SafeRelease(fontModTitle125Semi_);
    SafeRelease(fontModSub115_);

    SafeRelease(brCardBg_);
    SafeRelease(brPrimaryBtn_);
    SafeRelease(brPrimaryBtnHover_);
    SafeRelease(brStopBtn_);
    SafeRelease(brPurgeBtn_);
    SafeRelease(brPurgeBtnHover_);
    SafeRelease(brHudHaloOff_);
    SafeRelease(brHudHaloOn_);
    SafeRelease(brBezel_);
    SafeRelease(brPlasmaOff_);
    SafeRelease(brPlasmaHover_);
    SafeRelease(brPlasmaOn_);
    SafeRelease(brCoreOff_);
    SafeRelease(brCoreHover_);
    SafeRelease(brCoreOn_);
    SafeRelease(brCoreStop_);
    SafeRelease(brToggleOn_);
    SafeRelease(brToggleOnHover_);
    SafeRelease(brBottomFade_);
}

TurboView::LayoutMetrics TurboView::ComputeLayout(const D2D1_RECT_F& bounds, float dpiScale) const {
    LayoutMetrics m{};
    const float extraPadX = (bounds.left < kMarginX) ? (kMarginX - bounds.left) : 0.0f;
    const float x0 = bounds.left + extraPadX;
    const float x1 = (std::max)(x0 + 720.0f, bounds.right - extraPadX);
    const float innerW = x1 - x0;
    const float y0 = bounds.top;

    // 1. Page Top Bar (title left, subtle utility buttons Dọn RAM & Làm mới right)
    m.headerRect = D2D1::RectF(x0, y0, x1, y0 + kPageHeaderH);
    const float btnH = 30.0f;
    const float btnTop = y0 + (kPageHeaderH - btnH) * 0.5f;
    const float wRef = 82.0f;
    const float wPurge = 96.0f;
    m.refreshBtn = D2D1::RectF(x1 - wRef, btnTop, x1, btnTop + btnH);
    m.purgeRamBtn = D2D1::RectF(m.refreshBtn.left - 8.0f - wPurge, btnTop, m.refreshBtn.left - 8.0f, btnTop + btnH);

    // 2. Bottom Active-Only Session Strip (strictly above Floating Bottom Dock!)
    const float usableBottom = (std::max)(y0 + 380.0f, bounds.bottom - kViewportBottomMargin);
    m.hasSessionBar = status_.active;
    float colsBottom = usableBottom;
    if (m.hasSessionBar) {
        m.sessionBarRect = D2D1::RectF(x0, usableBottom - kSessionBarH, x1, usableBottom);
        const float sbCy = (m.sessionBarRect.top + m.sessionBarRect.bottom) * 0.5f;
        m.sessionBarStopBtn = D2D1::RectF(x1 - 12.0f - 68.0f, sbCy - 13.0f, x1 - 12.0f, sbCy + 13.0f);
        m.sessionBarReportBtn = D2D1::RectF(
            m.sessionBarStopBtn.left - 8.0f - 126.0f, sbCy - 13.0f,
            m.sessionBarStopBtn.left - 8.0f, sbCy + 13.0f);
        colsBottom = m.sessionBarRect.top - kSessionBarGap;
    }

    const float colsTop = m.headerRect.bottom + kBodyTopGap;
    const float leftW = (std::clamp)(std::round(innerW * 0.322f), kLeftColMinW, kLeftColMaxW);

    // 3. Vùng A: Left Column — Obsidian-Chrome Reactor Core + 1 CTA + 1 Status Line + 2x2 Metrics
    m.leftCard = D2D1::RectF(x0, colsTop, x0 + leftW, colsBottom);
    m.leftDividerY = m.leftCard.top + 38.0f;
    {
        const float lx0 = m.leftCard.left + kCardPad;
        const float lx1 = m.leftCard.right - kCardPad;

        const float gridH = 98.0f;
        m.metricGridRect = D2D1::RectF(lx0, m.leftCard.bottom - 14.0f - gridH, lx1, m.leftCard.bottom - 14.0f);

        const float stH = 22.0f;
        const float stBot = m.metricGridRect.top - 8.0f;
        m.statusLineRect = D2D1::RectF(lx0, stBot - stH, lx1, stBot);

        const float actH = 40.0f;
        const float actBot = m.statusLineRect.top - 8.0f;
        m.primaryActionBtn = D2D1::RectF(lx0, actBot - actH, lx1, actBot);

        const float gaugeTop = m.leftDividerY + 6.0f;
        const float gaugeBot = m.primaryActionBtn.top - 8.0f;
        const float availGaugeH = (std::max)(120.0f, gaugeBot - gaugeTop);
        const float availGaugeW = (std::max)(160.0f, (lx1 - lx0) - 8.0f);
        const float scaleH = availGaugeH / (kHaloRadius * 2.0f);
        const float scaleW = availGaugeW / (kHaloRadius * 2.0f);
        m.gaugeScale = (std::clamp)((std::min)(scaleH, scaleW), 0.62f, 0.94f);
        m.gaugeCenter = D2D1::Point2F((m.leftCard.left + m.leftCard.right) * 0.5f, (gaugeTop + gaugeBot) * 0.5f);
    }

    // 4. Vùng B & C: Right Column — Quick Profiles + Hardware Suggestion + 4 Collapsible Accordion Groups
    m.rightCard = D2D1::RectF(m.leftCard.right + kColGap, colsTop, x1, colsBottom);
    const float rx0 = m.rightCard.left + kCardPad;
    const float rx1 = m.rightCard.right - kCardPad;

    m.rightHeaderRect = D2D1::RectF(m.rightCard.left, m.rightCard.top, m.rightCard.right, m.rightCard.top + 108.0f);
    m.resetDefaultsBtn = D2D1::RectF(rx1 - 74.0f, m.rightCard.top + 10.0f, rx1, m.rightCard.top + 34.0f);
    m.disableAllBtn = D2D1::RectF(m.resetDefaultsBtn.left - 8.0f - 82.0f, m.rightCard.top + 10.0f,
                                  m.resetDefaultsBtn.left - 8.0f, m.rightCard.top + 34.0f);

    // 5 Quick Profile Chips (Game | Giả lập | Livestream | Làm việc | Tùy chỉnh)
    m.profileTrackRect = D2D1::RectF(rx0, m.rightCard.top + 42.0f, rx1, m.rightCard.top + 72.0f);
    {
        const float segPad = 3.0f;
        const float segGap = 3.0f;
        const float availW = (std::max)(200.0f, (m.profileTrackRect.right - m.profileTrackRect.left) - segPad * 2.0f - segGap * 4.0f);
        constexpr std::array<float, kProfileCount> kWeights = {0.17f, 0.19f, 0.22f, 0.21f, 0.21f};
        float sx = m.profileTrackRect.left + segPad;
        const float sy0 = m.profileTrackRect.top + segPad;
        const float sy1 = m.profileTrackRect.bottom - segPad;
        for (int i = 0; i < kProfileCount; ++i) {
            const float sw = (i == kProfileCount - 1)
                ? (m.profileTrackRect.right - segPad - sx)
                : std::round(availW * kWeights[static_cast<size_t>(i)]);
            m.profileSegRects[static_cast<size_t>(i)] = D2D1::RectF(sx, sy0, sx + sw, sy1);
            sx += sw + segGap;
        }
    }

    // Dynamic Hardware Suggestion Line directly below profile chips
    m.hwSuggestionRect = D2D1::RectF(rx0, m.profileTrackRect.bottom + 6.0f, rx1, m.rightHeaderRect.bottom - 6.0f);
    m.rightDividerY = m.rightHeaderRect.bottom;

    m.rightScrollViewport = D2D1::RectF(
        m.rightCard.left + 1.0f,
        m.rightDividerY + 1.0f,
        m.rightCard.right - kScrollbarLaneW - 2.0f,
        m.rightCard.bottom - 2.0f
    );

    const float vpH = (std::max)(80.0f, m.rightScrollViewport.bottom - m.rightScrollViewport.top);
    // Zero-jitter device-pixel integer scroll coordinate!
    const float scrollY = rightScroll_.SnappedY(dpiScale);
    const float cL = m.rightScrollViewport.left + 16.0f;
    const float cR = m.rightScrollViewport.right - 8.0f;

    float cy = m.rightScrollViewport.top + 12.0f - scrollY;
    const float startY = cy;

    // Optional Session Report Card (post-stop OR live when user clicks "Xem báo cáo phiên")
    m.hasSessionReportCard = (status_.active && showLiveSessionReport_) ||
                             (!status_.active && lastSessionReport_.valid && !sessionReportDismissed_);
    if (m.hasSessionReportCard) {
        const bool showFps = status_.active ? metrics_.hasFps : lastSessionReport_.hasFps;
        const float repH = showFps ? 92.0f : 76.0f;
        m.sessionReportCardRect = D2D1::RectF(cL, cy, cR, cy + repH);
        m.sessionReportCloseBtn = D2D1::RectF(cR - 28.0f, cy + 6.0f, cR - 6.0f, cy + 28.0f);
        m.sessionReportSaveBtn = D2D1::RectF(cR - 110.0f, cy + repH - 34.0f, cR - 10.0f, cy + repH - 8.0f);
        cy += repH + 12.0f;
    }

    // 4 Collapsible Accordion Groups
    for (int g = 0; g < kGroupCount; ++g) {
        const auto& grp = kModuleGroups[static_cast<size_t>(g)];
        const float gProg = (std::clamp)(groupAnims_[static_cast<size_t>(g)].pos, 0.0f, 1.0f);
        m.groupHeaderRects[static_cast<size_t>(g)] = D2D1::RectF(cL, cy, cR, cy + kGroupHeaderH);
        cy += kGroupHeaderH;

        if (gProg > 0.005f) {
            const float bodyTop = cy + 6.0f;
            float bodyY = bodyTop;

            for (size_t k = 0; k < grp.count; ++k) {
                const int modIdx = grp.indices[k];
                auto& ml = m.moduleCards[static_cast<size_t>(modIdx)];
                ml.modIndex = modIdx;
                ml.visibleInGroup = true;
                ml.expandProgress = GetModuleExpandProgress(modIdx);
                const float fullDrawerH = ComputeModuleDrawerHeight(modIdx);
                const float drawerH = fullDrawerH * ml.expandProgress;
                const float cardH = kModRowCollapsedH + drawerH;

                ml.cardRect = D2D1::RectF(cL, bodyY, cR, bodyY + cardH);
                ml.headerRowRect = D2D1::RectF(cL, bodyY, cR, bodyY + kModRowCollapsedH);

                const float hCy = bodyY + kModRowCollapsedH * 0.5f;
                ml.toggleRect = D2D1::RectF(cR - 12.0f - kToggleW, hCy - kToggleH * 0.5f,
                                            cR - 12.0f, hCy + kToggleH * 0.5f);

                if (ml.expandProgress > 0.01f) {
                    ml.drawerRect = D2D1::RectF(cL + 1.0f, bodyY + kModRowCollapsedH, cR - 1.0f, bodyY + cardH);

                    const float intY = bodyY + kModRowCollapsedH + 62.0f;
                    const float intH = 26.0f;
                    const float intL = cL + 74.0f;
                    const float intW = 168.0f;
                    const float segW = (intW - 8.0f) / 3.0f;
                    for (int s = 0; s < kIntensityCount; ++s) {
                        const float sl = intL + 2.0f + static_cast<float>(s) * (segW + 2.0f);
                        ml.intensityRects[static_cast<size_t>(s)] = D2D1::RectF(sl, intY + 2.0f, sl + segW, intY + intH - 2.0f);
                    }

                    if (modIdx == 13) {
                        const float appHdrY = intY + intH + 8.0f;
                        ml.scanFreezeBtnRect = D2D1::RectF(cR - 12.0f - 118.0f, appHdrY, cR - 12.0f, appHdrY + 24.0f);

                        const size_t shownApps = (std::min)(freezableApps_.size(), kMaxInlineFreezeApps);
                        ml.freezeAppRects.reserve(shownApps);
                        const float appGridTop = appHdrY + 28.0f;
                        const float colW = ((cR - cL) - 32.0f) * 0.5f;
                        for (size_t a = 0; a < shownApps; ++a) {
                            const float ax = cL + 12.0f + static_cast<float>(a % 2u) * (colW + 8.0f);
                            const float ay = appGridTop + static_cast<float>(a / 2u) * 26.0f;
                            ml.freezeAppRects.push_back(D2D1::RectF(ax, ay, ax + colW, ay + 22.0f));
                        }
                    }
                }
                bodyY += cardH + kModRowGap;
            }

            const float fullBodyH = (bodyY - bodyTop);
            const float curBodyH = fullBodyH * gProg;
            m.groupBodyClipRects[static_cast<size_t>(g)] = D2D1::RectF(cL - 2.0f, bodyTop - 2.0f, cR + 2.0f, bodyTop + curBodyH);
            cy = bodyTop + curBodyH + 4.0f;
        } else {
            cy += kGroupGapY;
        }
    }

    m.rightContentH = (std::max)(40.0f, (cy - startY) + kBottomScrollPad);
    m.rightMaxScroll = (std::max)(0.0f, m.rightContentH - vpH);

    const float stR = m.rightCard.right - 3.0f;
    const float stL = stR - kScrollbarW;
    m.scrollTrackRect = D2D1::RectF(stL, m.rightScrollViewport.top + 6.0f, stR, m.rightScrollViewport.bottom - 6.0f);
    if (m.rightMaxScroll > 0.5f) {
        const float trH = (std::max)(16.0f, m.scrollTrackRect.bottom - m.scrollTrackRect.top);
        const float visR = (std::clamp)(vpH / m.rightContentH, 0.12f, 1.0f);
        const float thH = (std::max)(28.0f, trH * visR);
        const float sRatio = (std::clamp)(scrollY / m.rightMaxScroll, 0.0f, 1.0f);
        const float thTop = m.scrollTrackRect.top + (trH - thH) * sRatio;
        m.scrollThumbRect = D2D1::RectF(stL, thTop, stR, thTop + thH);
    }

    return m;
}

TurboView::HitResult TurboView::HitTest(float x, float y, const LayoutMetrics& m) const {
    if (m.hasSessionBar) {
        if (!busy_ && draw::PointInRect(x, y, m.sessionBarStopBtn)) {
            return {HitKind::SessionBarStop, 0, -1};
        }
        if (draw::PointInRect(x, y, m.sessionBarReportBtn)) {
            return {HitKind::SessionBarReport, 0, -1};
        }
    }

    if (draw::PointInRect(x, y, m.headerRect)) {
        if (!busy_ && !purgingRam_ && draw::PointInRect(x, y, m.purgeRamBtn)) {
            return {HitKind::BtnPurgeRam, 0, -1};
        }
        if (!busy_ && draw::PointInRect(x, y, m.refreshBtn)) {
            return {HitKind::BtnRefreshMetrics, 0, -1};
        }
        return {};
    }

    if (draw::PointInRect(x, y, m.leftCard)) {
        if (!busy_ && draw::PointInRect(x, y, m.primaryActionBtn)) {
            return {HitKind::BtnPrimaryAction, 0, -1};
        }
        const float dx = x - m.gaugeCenter.x;
        const float dy = y - m.gaugeCenter.y;
        const float hitR = kCoreHitRadius * m.gaugeScale;
        if (!busy_ && (dx * dx + dy * dy) <= hitR * hitR) {
            return {HitKind::GaugeCenterOrb, 0, -1};
        }
        return {};
    }

    if (draw::PointInRect(x, y, m.rightCard)) {
        if (!busy_ && draw::PointInRect(x, y, m.disableAllBtn)) {
            return {HitKind::BtnDisableAll, 0, -1};
        }
        if (!busy_ && draw::PointInRect(x, y, m.resetDefaultsBtn)) {
            return {HitKind::BtnResetDefaults, 0, -1};
        }
        if (!busy_) {
            for (int i = 0; i < kProfileCount; ++i) {
                if (draw::PointInRect(x, y, m.profileSegRects[static_cast<size_t>(i)])) {
                    return {HitKind::ProfileSegment, i, -1};
                }
            }
        }
        if (m.rightMaxScroll > 0.5f) {
            const D2D1_RECT_F thumbHit = D2D1::RectF(
                m.scrollThumbRect.left - 4.0f, m.scrollThumbRect.top,
                m.scrollThumbRect.right + 3.0f, m.scrollThumbRect.bottom);
            if (draw::PointInRect(x, y, thumbHit)) {
                return {HitKind::ScrollbarThumb, 0, -1};
            }
            const D2D1_RECT_F trackHit = D2D1::RectF(
                m.scrollTrackRect.left - 4.0f, m.scrollTrackRect.top,
                m.scrollTrackRect.right + 3.0f, m.scrollTrackRect.bottom);
            if (draw::PointInRect(x, y, trackHit)) {
                return {HitKind::ScrollbarTrack, 0, -1};
            }
        }

        if (draw::PointInRect(x, y, m.rightScrollViewport)) {
            if (m.hasSessionReportCard && draw::PointInRect(x, y, m.sessionReportCardRect)) {
                if (draw::PointInRect(x, y, m.sessionReportCloseBtn)) {
                    return {HitKind::BtnDismissSessionReport, 0, -1};
                }
                if (draw::PointInRect(x, y, m.sessionReportSaveBtn)) {
                    return {HitKind::BtnSaveSessionReport, 0, -1};
                }
                return {};
            }

            for (int g = 0; g < kGroupCount; ++g) {
                if (draw::PointInRect(x, y, m.groupHeaderRects[static_cast<size_t>(g)])) {
                    return {HitKind::GroupHeader, g, -1};
                }
                if (groupAnims_[static_cast<size_t>(g)].pos < 0.7f) {
                    continue;
                }
                if (!draw::PointInRect(x, y, m.groupBodyClipRects[static_cast<size_t>(g)])) {
                    continue;
                }
                const auto& grp = kModuleGroups[static_cast<size_t>(g)];
                for (size_t k = 0; k < grp.count; ++k) {
                    const int i = grp.indices[k];
                    const auto& ml = m.moduleCards[static_cast<size_t>(i)];
                    if (!ml.visibleInGroup || !draw::PointInRect(x, y, ml.cardRect)) {
                        continue;
                    }
                    const D2D1_RECT_F togHit = D2D1::RectF(
                        ml.toggleRect.left - 6.0f, ml.toggleRect.top - 6.0f,
                        ml.toggleRect.right + 6.0f, ml.toggleRect.bottom + 6.0f);
                    if (!busy_ && !IsModuleLocked(i) && draw::PointInRect(x, y, togHit)) {
                        return {HitKind::ModuleToggle, i, -1};
                    }
                    if (ml.expandProgress > 0.7f && draw::PointInRect(x, y, ml.drawerRect)) {
                        if (!busy_ && !IsModuleLocked(i)) {
                            for (int s = 0; s < kIntensityCount; ++s) {
                                if (draw::PointInRect(x, y, ml.intensityRects[static_cast<size_t>(s)])) {
                                    return {HitKind::IntensitySegment, i, s};
                                }
                            }
                            if (i == 13) {
                                if (draw::PointInRect(x, y, ml.scanFreezeBtnRect)) {
                                    return {HitKind::BtnScanFreezeApps, i, -1};
                                }
                                for (size_t a = 0; a < ml.freezeAppRects.size(); ++a) {
                                    if (draw::PointInRect(x, y, ml.freezeAppRects[a])) {
                                        return {HitKind::FreezeAppCheckbox, i, static_cast<int>(a)};
                                    }
                                }
                            }
                        }
                        return {};
                    }
                    if (draw::PointInRect(x, y, ml.headerRowRect)) {
                        return {HitKind::ModuleCardBody, i, -1};
                    }
                }
            }
        }
    }

    return {};
}

void TurboView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastDpiScale_ = (ui.dpiScale > 0.25f) ? ui.dpiScale : 1.0f;
    lastReducedMotion_ = ui.reducedMotion || SmoothScrollController::IsReducedMotionEnabled();

    EnsureCachedResources(ui);

    LayoutMetrics m = ComputeLayout(bounds, lastDpiScale_);
    rightScroll_.SetMaxScroll(m.rightMaxScroll);
    if (scrollToExpandedPending_) {
        scrollToExpandedPending_ = false;
        if (expandedModIdx_ >= 0 && expandedModIdx_ < kModuleCount) {
            const float curScroll = rightScroll_.SnappedY(lastDpiScale_);
            const float cardContentY =
                (m.moduleCards[static_cast<size_t>(expandedModIdx_)].cardRect.top -
                 m.rightScrollViewport.top) + curScroll;
            const float targetY = (std::clamp)(cardContentY - 12.0f, 0.0f, m.rightMaxScroll);
            rightScroll_.JumpTo(targetY);
        }
    }
    m = ComputeLayout(bounds, lastDpiScale_);

    // Pre-build cached module title/subtitle layouts once per width change (ZERO per-frame alloc!)
    const float sampleRowW = (m.rightScrollViewport.right - m.rightScrollViewport.left) - 24.0f;
    const float approxTextW = (std::max)(120.0f, sampleRowW - 230.0f);
    RebuildModuleTextLayoutsIfNeeded(ui.dw, approxTextW);

    ui.rt->PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_ALIASED);

    RenderHeader(ui, m);
    RenderLeftCard(ui, m);
    RenderRightCard(ui, m);
    if (m.hasSessionBar) {
        RenderSessionBar(ui, m);
    }

    ui.rt->PopAxisAlignedClip();
}

void TurboView::RenderHeader(const UiResources& ui, const LayoutMetrics& m) const {
    const float x0 = m.headerRect.left;
    const float y0 = m.headerRect.top;
    const float y1 = m.headerRect.bottom;

    DrawTextSnapped(
        ui, L"Overdrive", fontHeader20Bold_,
        D2D1::RectF(x0, y0, x0 + 128.0f, y1),
        Theme::TITLE_GENZ
    );

    const std::wstring_view sub = status_.active
        ? L"Phiên tối ưu đang hoạt động — mọi thay đổi sẽ hoàn tác nguyên trạng khi dừng."
        : L"Tăng tốc theo phiên trong 1 bấm — chọn hồ sơ và để hệ thống xử lý gọn gàng.";
    DrawTextSnapped(
        ui, sub, fontModSub115_,
        D2D1::RectF(x0 + 120.0f, y0 + 2.0f, m.purgeRamBtn.left - 12.0f, y1),
        Theme::HEADER_SUBTITLE
    );

    // Compact utility buttons: Dọn RAM & Làm mới
    {
        const D2D1_RECT_F& r = m.purgeRamBtn;
        const bool hov = !busy_ && !purgingRam_ && hover_.kind == HitKind::BtnPurgeRam;
        const bool prs = !busy_ && !purgingRam_ && pressed_.kind == HitKind::BtnPurgeRam;
        if (busy_ || purgingRam_) {
            draw::FillRoundRect(ui, r, 9.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, r, 9.0f, Theme::BORDER_DEFAULT, 1.0f);
        } else if (prs) {
            draw::FillRoundRect(ui, r, 9.0f, Theme::TURBO_PURGE_ICE_PRESSED_BG);
            draw::DrawRoundRect(ui, r, 9.0f, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.1f);
        } else {
            FillRoundRectVertCached(ui, hov ? brPurgeBtnHover_ : brPurgeBtn_, r, 9.0f, Theme::TURBO_PURGE_ICE_TOP);
            draw::DrawRoundRect(ui, r, 9.0f, hov ? Theme::TURBO_PURGE_ICE_HOVER_BORDER : Theme::TURBO_PURGE_ICE_BORDER, 1.1f);
        }
        DrawTextSnapped(
            ui, purgingRam_ ? L"Đang dọn…" : L"Dọn RAM", fontBtn12Semi_, r,
            (busy_ || purgingRam_) ? Theme::TEXT_MUTED : Theme::TURBO_PURGE_ICE_TEXT,
            DWRITE_TEXT_ALIGNMENT_CENTER
        );
    }

    draw::DrawSecondaryButton(
        ui, m.refreshBtn, L"Làm mới",
        !busy_ && hover_.kind == HitKind::BtnRefreshMetrics,
        !busy_ && pressed_.kind == HitKind::BtnRefreshMetrics,
        9.0f
    );
}

void TurboView::RenderLeftCard(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& card = m.leftCard;
    const bool isOn = status_.active;

    draw::FillRoundRect(ui, D2D1::RectF(card.left - 1.0f, card.top + 3.0f, card.right + 1.0f, card.bottom + 6.0f),
                        kCardRadius + 2.0f, Theme::TURBO_ELEV_SHADOW_2);
    FillRoundRectVertCached(ui, brCardBg_, card, kCardRadius, Theme::TURBO_PRO_CARD_TOP);
    draw::DrawRoundRect(ui, card, kCardRadius, isOn ? Theme::TURBO_CARD_ACTIVE_BORDER : Theme::BORDER_DEFAULT, isOn ? 1.2f : 1.0f);

    // Clean uncluttered header (zero competing decorative badges!)
    DrawTextSnapped(
        ui, L"Lõi Overdrive", fontHeading145Bold_,
        D2D1::RectF(card.left + kCardPad, card.top, card.right - kCardPad, m.leftDividerY),
        Theme::TITLE_GENZ
    );
    draw::DrawLine(ui, card.left + 1.0f, m.leftDividerY, card.right - 1.0f, m.leftDividerY, Theme::TURBO_DIVIDER, 1.0f);

    // Signature Obsidian-Chrome Reactor Core Gauge
    RenderGauge(ui, m);

    // One bold primary CTA: KÍCH HOẠT / DỪNG (+ clean spinner + "Đang giải phóng bộ nhớ…" while busy)
    {
        const D2D1_RECT_F& r = m.primaryActionBtn;
        const bool hov = !busy_ && hover_.kind == HitKind::BtnPrimaryAction;
        if (busy_) {
            draw::FillRoundRect(ui, r, Theme::RADIUS_PRIMARY_BTN, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, r, Theme::RADIUS_PRIMARY_BTN, Theme::BORDER_ACTIVE, 1.1f);
            const float cy = (r.top + r.bottom) * 0.5f;
            const float spinCx = r.left + 28.0f;
            if (busySpinnerArcGeo_) {
                const D2D1_COLOR_F spinCol = draw::ApplyContentAlpha(ui, Theme::ACCENT_PRIMARY);
                if (spinCol.a > 0.001f) {
                    D2D1_MATRIX_3X2_F savedXf{};
                    ui.rt->GetTransform(&savedXf);
                    ui.rt->SetTransform(
                        D2D1::Matrix3x2F::Rotation(outerAngleDeg_ * 1.4f) *
                        D2D1::Matrix3x2F::Translation(spinCx, cy) * savedXf);
                    ui.brush->SetColor(spinCol);
                    ui.rt->DrawGeometry(busySpinnerArcGeo_, ui.brush, 2.0f, roundStrokeStyle_);
                    ui.rt->SetTransform(savedXf);
                }
            }
            DrawTextSnapped(
                ui, L"Đang giải phóng bộ nhớ…", fontBtn12Semi_,
                D2D1::RectF(spinCx + 14.0f, r.top, r.right - 12.0f, r.bottom),
                Theme::ACCENT_TEXT, DWRITE_TEXT_ALIGNMENT_LEADING
            );
        } else if (isOn) {
            FillRoundRectVertCached(ui, brStopBtn_, r, Theme::RADIUS_PRIMARY_BTN, Theme::OD29_CORE_STOP_TOP);
            if (hov) {
                draw::DrawRoundRect(ui, r, Theme::RADIUS_PRIMARY_BTN, Theme::OD31_CORE_POWER_STOP, 1.3f);
            }
            DrawTextSnapped(ui, L"DỪNG", fontCta135Bold_, r, Theme::TEXT_ON_ACCENT, DWRITE_TEXT_ALIGNMENT_CENTER);
        } else {
            FillRoundRectVertCached(ui, hov ? brPrimaryBtnHover_ : brPrimaryBtn_, r, Theme::RADIUS_PRIMARY_BTN, Theme::ACCENT_PRIMARY);
            DrawTextSnapped(ui, L"KÍCH HOẠT", fontCta135Bold_, r, Theme::TEXT_ON_ACCENT, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }

    // One clean real status line: "Đang tắt" / "Đang bật X phút" (or "< 1 phút")
    {
        const D2D1_RECT_F& sr = m.statusLineRect;
        std::wstring statusText;
        D2D1_COLOR_F dotCol = Theme::TEXT_MUTED;
        D2D1_COLOR_F txtCol = Theme::TEXT_SECONDARY;

        if (isOn) {
            const uint64_t mins = metrics_.activeElapsedSec / 60u;
            statusText = (mins == 0u)
                ? L"Đang bật < 1 phút"
                : (L"Đang bật " + std::to_wstring(mins) + L" phút");
            dotCol = Theme::W54_DELTA_GOOD;
            txtCol = Theme::W54_DELTA_GOOD;
            if (metrics_.thermalThrottling) {
                statusText += L" · Đang hạ xung bảo vệ nhiệt";
                dotCol = Theme::W54_THERMAL_WARN_TEXT;
                txtCol = Theme::W54_THERMAL_WARN_TEXT;
            }
        } else {
            statusText = L"Đang tắt";
        }

        const float cy = (sr.top + sr.bottom) * 0.5f;
        const float textW = (std::min)(
            sr.right - sr.left - 16.0f,
            draw::MeasureTextWidth(ui, statusText, fontBtn12Semi_ ? fontBtn12Semi_ : ui.fontSmall, sr.right - sr.left - 16.0f));
        const float groupW = 14.0f + textW;
        const float startX = (std::max)(sr.left, (sr.left + sr.right - groupW) * 0.5f);
        draw::FillCircle(ui, startX + 3.5f, cy, 3.5f, dotCol);
        DrawTextSnapped(
            ui, statusText, fontBtn12Semi_,
            D2D1::RectF(startX + 12.0f, sr.top, sr.right, sr.bottom),
            txtCol
        );
    }

    // Compact 2x2 real session metrics (ZERO fake numbers, ZERO "--")
    {
        const D2D1_RECT_F& gr = m.metricGridRect;
        draw::FillRoundRect(ui, gr, 11.0f, Theme::OD31_TELEM_BG);
        draw::DrawRoundRect(ui, gr, 11.0f, Theme::OD31_TELEM_BORDER, 1.0f);

        const std::vector<MetricTileData> tiles = BuildVisibleMetricTiles();
        if (tiles.empty()) {
            DrawTextSnapped(
                ui, L"Đang đọc thông số hệ thống…", fontModSub115_, gr,
                Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER
            );
        } else {
            const int cols = (tiles.size() == 1u) ? 1 : 2;
            const int rows = (tiles.size() <= 2u) ? 1 : 2;
            const float cellW = (gr.right - gr.left) / static_cast<float>(cols);
            const float cellH = (gr.bottom - gr.top) / static_cast<float>(rows);

            if (cols == 2) {
                const float midX = (gr.left + gr.right) * 0.5f;
                draw::DrawLine(ui, midX, gr.top + 8.0f, midX, gr.bottom - 8.0f, Theme::TURBO_STRIP_DIVIDER, 1.0f);
            }
            if (rows == 2) {
                const float midY = (gr.top + gr.bottom) * 0.5f;
                draw::DrawLine(ui, gr.left + 10.0f, midY, gr.right - 10.0f, midY, Theme::TURBO_STRIP_DIVIDER, 1.0f);
            }

            for (size_t i = 0; i < tiles.size(); ++i) {
                const auto& tile = tiles[i];
                const int rIdx = static_cast<int>(i) / cols;
                const int cIdx = static_cast<int>(i) % cols;
                const float cL = gr.left + static_cast<float>(cIdx) * cellW + 10.0f;
                const float cR = gr.left + static_cast<float>(cIdx + 1) * cellW - 8.0f;
                const float cT = gr.top + static_cast<float>(rIdx) * cellH + 4.0f;
                const float cB = gr.top + static_cast<float>(rIdx + 1) * cellH - 4.0f;
                const float cMid = (cT + cB) * 0.5f;

                draw::FillCircle(ui, cL + 3.0f, cT + 9.0f, 2.5f, tile.dotColor);
                DrawTextSnapped(
                    ui, tile.label, fontTelemLabel105Semi_,
                    D2D1::RectF(cL + 9.0f, cT, cR, cMid),
                    Theme::TURBO_TELEM_LABEL
                );

                if (!tile.deltaText.empty()) {
                    const float valW = (cR - cL) * 0.54f;
                    DrawTextSnapped(
                        ui, tile.value, fontTelemVal15Bold_,
                        D2D1::RectF(cL, cMid - 1.0f, cL + valW, cB),
                        Theme::TITLE_GENZ
                    );
                    const D2D1_COLOR_F dCol = (tile.deltaTone > 0)
                        ? Theme::W54_DELTA_GOOD
                        : ((tile.deltaTone < 0) ? Theme::W54_DELTA_WARN : Theme::W54_DELTA_NEUTRAL);
                    DrawTextSnapped(
                        ui, tile.deltaText, fontBadge105Bold_,
                        D2D1::RectF(cL + valW, cMid, cR, cB),
                        dCol, DWRITE_TEXT_ALIGNMENT_TRAILING
                    );
                } else {
                    DrawTextSnapped(
                        ui, tile.value, fontTelemVal15Bold_,
                        D2D1::RectF(cL, cMid - 1.0f, cR, cB),
                        Theme::TITLE_GENZ
                    );
                }
            }
        }
    }
}

void TurboView::RenderGauge(const UiResources& ui, const LayoutMetrics& m) const {
    const float cx = m.gaugeCenter.x;
    const float cy = m.gaugeCenter.y;
    const float alpha = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (alpha <= 0.002f) {
        return;
    }

    const bool isOn = status_.active;
    const float actB = (std::clamp)(activeBlend_, 0.0f, 1.0f);
    const float glowB = (std::clamp)(plasmaGlow_, 0.0f, 1.0f);
    const float stopB = (std::clamp)(stopHoverBlend_, 0.0f, 1.0f);
    const float readyHovB = (std::clamp)(readyHoverBlend_, 0.0f, 1.0f);

    D2D1_MATRIX_3X2_F savedTransform{};
    ui.rt->GetTransform(&savedTransform);
    const D2D1_MATRIX_3X2_F gaugeBaseXform = (std::fabs(m.gaugeScale - 1.0f) > 0.001f)
        ? (D2D1::Matrix3x2F::Scale(m.gaugeScale, m.gaugeScale, D2D1::Point2F(cx, cy)) * savedTransform)
        : savedTransform;
    ui.rt->SetTransform(gaugeBaseXform);

    if (brHudHaloOff_ && actB < 0.998f) {
        brHudHaloOff_->SetCenter(D2D1::Point2F(cx, cy));
        brHudHaloOff_->SetRadiusX(kHaloRadius);
        brHudHaloOff_->SetRadiusY(kHaloRadius);
        brHudHaloOff_->SetOpacity(alpha * (1.0f - actB));
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), kHaloRadius, kHaloRadius), brHudHaloOff_);
    }
    if (brHudHaloOn_ && actB > 0.002f) {
        brHudHaloOn_->SetCenter(D2D1::Point2F(cx, cy));
        brHudHaloOn_->SetRadiusX(kHaloRadius);
        brHudHaloOn_->SetRadiusY(kHaloRadius);
        brHudHaloOn_->SetOpacity(alpha * actB);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), kHaloRadius, kHaloRadius), brHudHaloOn_);
    }
    draw::DrawCircle(ui, cx, cy, kAxisRingRadius, Theme::OD31_AXIS_RING, 1.0f);

    const D2D1_MATRIX_3X2_F centeredXform = D2D1::Matrix3x2F::Translation(cx, cy) * gaugeBaseXform;
    if (sightTicksGeo_) {
        ui.rt->SetTransform(centeredXform);
        const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, Theme::OD31_SIGHT_TICK);
        if (col.a > 0.001f) {
            ui.brush->SetColor(col);
            ui.rt->DrawGeometry(sightTicksGeo_, ui.brush, 1.5f, roundStrokeStyle_);
        }
    }

    if (chronoMinorTicksGeo_ || chronoMajorTicksGeo_) {
        ui.rt->SetTransform(centeredXform);
        if (chronoMinorTicksGeo_) {
            const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, Theme::OD31_TICK_MINOR);
            if (col.a > 0.001f) {
                ui.brush->SetColor(col);
                ui.rt->DrawGeometry(chronoMinorTicksGeo_, ui.brush, 1.0f, roundStrokeStyle_);
            }
        }
        if (chronoMajorTicksGeo_) {
            const D2D1_COLOR_F col = draw::ApplyContentAlpha(
                ui, Theme::LerpColor(Theme::OD31_TICK_MAJOR_OFF, Theme::OD31_TICK_MAJOR_ON, actB));
            if (col.a > 0.001f) {
                ui.brush->SetColor(col);
                ui.rt->DrawGeometry(chronoMajorTicksGeo_, ui.brush, 1.6f, roundStrokeStyle_);
            }
        }
    }
    ui.rt->SetTransform(gaugeBaseXform);

    if (outerOrbit3ArcGeo_) {
        ui.rt->SetTransform(D2D1::Matrix3x2F::Rotation(outerAngleDeg_) * centeredXform);
        const D2D1_COLOR_F outCol = draw::ApplyContentAlpha(
            ui, Theme::LerpColor(Theme::OD31_ORBIT_OUT_OFF, Theme::OD31_ORBIT_OUT_ON, glowB));
        if (outCol.a > 0.001f) {
            ui.brush->SetColor(outCol);
            ui.rt->DrawGeometry(outerOrbit3ArcGeo_, ui.brush, 2.2f, roundStrokeStyle_);
        }
        ui.rt->SetTransform(gaugeBaseXform);
    }

    if (ramTrackArcGeo_ || ramGrooveRimGeo_) {
        ui.rt->SetTransform(centeredXform);
        if (ramTrackArcGeo_) {
            const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, Theme::OD31_RAM_GROOVE);
            if (col.a > 0.001f) {
                ui.brush->SetColor(col);
                ui.rt->DrawGeometry(ramTrackArcGeo_, ui.brush, kRamArcStroke, roundStrokeStyle_);
            }
        }
        if (ramGrooveRimGeo_) {
            const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, Theme::OD31_RAM_GROOVE_RIM);
            if (col.a > 0.001f) {
                ui.brush->SetColor(col);
                ui.rt->DrawGeometry(ramGrooveRimGeo_, ui.brush, 1.0f, roundStrokeStyle_);
            }
        }
        ui.rt->SetTransform(gaugeBaseXform);
    }

    {
        static const std::array<D2D1_POINT_2F, kRamArcSamples + 1> kRamDirs = []() noexcept {
            std::array<D2D1_POINT_2F, kRamArcSamples + 1> d{};
            for (int i = 0; i <= kRamArcSamples; ++i) {
                const float deg = kRamArcStartDeg +
                    (static_cast<float>(i) / static_cast<float>(kRamArcSamples)) * kRamArcSweepDeg;
                const float rad = deg * kDegToRad;
                d[static_cast<size_t>(i)] = D2D1::Point2F(std::cos(rad), std::sin(rad));
            }
            return d;
        }();

        const float frac = (std::clamp)(displayedRamPct_ / 100.0f, 0.0f, 1.0f);
        if (frac > 0.005f) {
            const float fSteps = frac * static_cast<float>(kRamArcSamples);
            const int fullSteps = (std::min)(kRamArcSamples, static_cast<int>(std::floor(fSteps)));
            const D2D1_COLOR_F s0 = Theme::LerpColor(Theme::OD31_RAM_OFF_S0, Theme::OD31_RAM_ON_S0, actB);
            const D2D1_COLOR_F s1 = Theme::LerpColor(Theme::OD31_RAM_OFF_S1, Theme::OD31_RAM_ON_S1, actB);
            const D2D1_COLOR_F s2 = Theme::LerpColor(Theme::OD31_RAM_OFF_S2, Theme::OD31_RAM_ON_S2, actB);

            for (int i = 0; i < fullSteps; ++i) {
                const float t = (static_cast<float>(i) + 0.5f) / static_cast<float>(kRamArcSamples);
                const D2D1_COLOR_F segCol = draw::ApplyContentAlpha(ui, LerpColor3(s0, s1, s2, t));
                if (segCol.a > 0.001f) {
                    const D2D1_POINT_2F& d0 = kRamDirs[static_cast<size_t>(i)];
                    const D2D1_POINT_2F& d1 = kRamDirs[static_cast<size_t>(i + 1)];
                    ui.brush->SetColor(segCol);
                    ui.rt->DrawLine(
                        D2D1::Point2F(cx + d0.x * kRamArcRadius, cy + d0.y * kRamArcRadius),
                        D2D1::Point2F(cx + d1.x * kRamArcRadius, cy + d1.y * kRamArcRadius),
                        ui.brush, kRamArcStroke, roundStrokeStyle_);
                }
            }

            const float tipDeg = kRamArcStartDeg + frac * kRamArcSweepDeg;
            const D2D1_POINT_2F tipPt = CirclePt(cx, cy, kRamArcRadius, tipDeg);
            draw::FillCircle(ui, tipPt.x, tipPt.y, 7.2f,
                             Theme::LerpColor(Theme::OD31_RAM_TIP_HALO_OFF, Theme::OD31_RAM_TIP_HALO_ON, actB));
            draw::FillCircle(ui, tipPt.x, tipPt.y, 3.0f, Theme::OD31_CORE_MAIN_WHITE);
            draw::DrawCircle(ui, tipPt.x, tipPt.y, 3.0f, Theme::OD31_RAM_TIP_RING, 1.4f);
        }

        if (metrics_.ramTotalMB > 0u) {
            const std::wstring ramPillTxt = std::to_wstring((std::clamp)(metrics_.ramUsedPercent, 0, 100)) + L"% RAM";
            const D2D1_RECT_F pillR = D2D1::RectF(cx - 34.0f, cy + 89.0f, cx + 34.0f, cy + 109.0f);
            draw::FillRoundRect(ui, pillR, 6.0f, Theme::OD31_RAM_PILL_BG);
            draw::DrawRoundRect(ui, pillR, 6.0f,
                                (metrics_.ramUsedPercent >= 85) ? Theme::OD31_RAM_PILL_WARN_BD
                                                                : Theme::WithAlpha(Theme::OD31_BEZEL_BORDER, 0.35f),
                                1.1f);
            DrawTextSnapped(ui, ramPillTxt, fontBadge105Bold_, pillR, Theme::OD31_RAM_PILL_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }

    if (innerOrbit3ArcGeo_) {
        static const std::array<D2D1_POINT_2F, 3> kDots = {
            CirclePt(0.0f, 0.0f, kInnerOrbitRadius, kInnerOrbitStartsDeg[0]),
            CirclePt(0.0f, 0.0f, kInnerOrbitRadius, kInnerOrbitStartsDeg[1]),
            CirclePt(0.0f, 0.0f, kInnerOrbitRadius, kInnerOrbitStartsDeg[2]),
        };
        ui.rt->SetTransform(D2D1::Matrix3x2F::Rotation(innerAngleDeg_) * centeredXform);
        const D2D1_COLOR_F arcCol = draw::ApplyContentAlpha(ui, Theme::OD31_ORBIT_IN_ARC);
        if (arcCol.a > 0.001f) {
            ui.brush->SetColor(arcCol);
            ui.rt->DrawGeometry(innerOrbit3ArcGeo_, ui.brush, 1.5f, roundStrokeStyle_);
        }
        const D2D1_COLOR_F dotCol = draw::ApplyContentAlpha(ui, Theme::OD31_ORBIT_IN_DOT);
        if (dotCol.a > 0.001f) {
            ui.brush->SetColor(dotCol);
            for (const auto& pt : kDots) {
                ui.rt->FillEllipse(D2D1::Ellipse(pt, 2.0f, 2.0f), ui.brush);
            }
        }
        ui.rt->SetTransform(gaugeBaseXform);
    }

    if (brBezel_) {
        const float diag = kBezelRadius * 0.70710678f;
        brBezel_->SetStartPoint(D2D1::Point2F(cx - diag, cy - diag));
        brBezel_->SetEndPoint(D2D1::Point2F(cx + diag, cy + diag));
        brBezel_->SetOpacity(alpha);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), kBezelRadius, kBezelRadius), brBezel_);
    } else {
        draw::FillCircle(ui, cx, cy, kBezelRadius, Theme::OD31_BEZEL_S0);
    }
    draw::DrawCircle(ui, cx, cy, kBezelRadius, Theme::OD31_BEZEL_BORDER, 1.0f);

    {
        const float diagP = kPlasmaRingRadius * 0.70710678f;
        const float offW = (1.0f - actB) * (1.0f - stopB);
        if (offW > 0.002f && brPlasmaOff_) {
            brPlasmaOff_->SetStartPoint(D2D1::Point2F(cx - diagP, cy - diagP));
            brPlasmaOff_->SetEndPoint(D2D1::Point2F(cx + diagP, cy + diagP));
            brPlasmaOff_->SetOpacity(alpha * offW);
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), kPlasmaRingRadius, kPlasmaRingRadius), brPlasmaOff_, 2.2f);
            if (readyHovB > 0.002f && brPlasmaHover_) {
                brPlasmaHover_->SetStartPoint(D2D1::Point2F(cx - diagP, cy - diagP));
                brPlasmaHover_->SetEndPoint(D2D1::Point2F(cx + diagP, cy + diagP));
                brPlasmaHover_->SetOpacity(alpha * offW * readyHovB);
                ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), kPlasmaRingRadius, kPlasmaRingRadius), brPlasmaHover_, 2.2f);
            }
        }
        const float onW = actB * (1.0f - stopB);
        if (onW > 0.002f && brPlasmaOn_) {
            brPlasmaOn_->SetStartPoint(D2D1::Point2F(cx - diagP, cy - diagP));
            brPlasmaOn_->SetEndPoint(D2D1::Point2F(cx + diagP, cy + diagP));
            brPlasmaOn_->SetOpacity(alpha * onW);
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), kPlasmaRingRadius, kPlasmaRingRadius), brPlasmaOn_, 2.2f);
        }
        if (stopB > 0.002f) {
            draw::DrawCircle(ui, cx, cy, kPlasmaRingRadius, Theme::WithAlpha(Theme::OD31_PLASMA_STOP, stopB), 2.2f);
        }
    }

    const float smoothScale = (std::clamp)(coreScale_, 0.90f, 1.06f);
    const D2D1_MATRIX_3X2_F coreLocalXform =
        D2D1::Matrix3x2F::Scale(smoothScale, smoothScale) * centeredXform;
    ui.rt->SetTransform(coreLocalXform);

    auto fillCore = [&](ID2D1RadialGradientBrush* br, float op, const D2D1_COLOR_F& fallback) {
        if (op <= 0.002f) return;
        if (br) {
            br->SetCenter(D2D1::Point2F(0.0f, 0.0f));
            br->SetGradientOriginOffset(D2D1::Point2F(-16.0f, -20.0f));
            br->SetRadiusX(kCoreRadius);
            br->SetRadiusY(kCoreRadius);
            br->SetOpacity(alpha * op);
            ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), kCoreRadius, kCoreRadius), br);
        } else {
            draw::FillCircle(ui, 0.0f, 0.0f, kCoreRadius, Theme::WithAlpha(fallback, op));
        }
    };

    fillCore(brCoreOff_, 1.0f, Theme::OD31_CORE_OFF_C1);
    if (readyHovB > 0.002f && actB < 0.998f) fillCore(brCoreHover_, readyHovB * (1.0f - actB), Theme::OD31_CORE_HOV_C1);
    if (actB > 0.002f) fillCore(brCoreOn_, actB, Theme::OD31_CORE_ON_C1);
    if (stopB > 0.002f) fillCore(brCoreStop_, stopB, Theme::OD31_CORE_STOP_C1);

    draw::DrawCircle(ui, 0.0f, 0.0f, kCoreHudSolidRadius, Theme::OD31_CORE_HUD_SOLID, 1.0f);
    {
        const D2D1_COLOR_F dashCol = draw::ApplyContentAlpha(ui, Theme::OD31_CORE_HUD_DASH);
        if (dashCol.a > 0.001f) {
            ui.brush->SetColor(dashCol);
            ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), kCoreHudDashRadius, kCoreHudDashRadius),
                               ui.brush, 1.0f, hudDashStrokeStyle_);
        }
    }

    {
        const D2D1_MATRIX_3X2_F iconXform = D2D1::Matrix3x2F::Translation(0.0f, -20.0f) * coreLocalXform;
        const float hexVis = 1.0f - stopB;
        if (hexVis > 0.005f) {
            ui.rt->SetTransform(iconXform);
            const D2D1_COLOR_F col = draw::ApplyContentAlpha(
                ui, Theme::WithAlpha(Theme::LerpColor(Theme::OD31_CORE_HEX_OFF, Theme::OD31_CORE_HEX_ON, actB), hexVis));
            if (col.a > 0.001f) {
                ui.brush->SetColor(col);
                if (turbineHexFrameGeo_) ui.rt->DrawGeometry(turbineHexFrameGeo_, ui.brush, 2.0f, roundStrokeStyle_);
                ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 3.0f, 3.0f), ui.brush, 1.8f);
                if (turbineBladesGeo_) {
                    ui.rt->SetTransform(D2D1::Matrix3x2F::Rotation(outerAngleDeg_) * iconXform);
                    ui.rt->DrawGeometry(turbineBladesGeo_, ui.brush, 1.9f, roundStrokeStyle_);
                }
            }
        }
        if (stopB > 0.005f && powerOffArcGeo_) {
            ui.rt->SetTransform(iconXform);
            const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, Theme::WithAlpha(Theme::OD31_CORE_POWER_STOP, stopB));
            if (col.a > 0.001f) {
                ui.brush->SetColor(col);
                ui.rt->DrawGeometry(powerOffArcGeo_, ui.brush, 2.0f, roundStrokeStyle_);
            }
        }
    }

    ui.rt->SetTransform(coreLocalXform);
    std::wstring_view line1 = L"KÍCH HOẠT";
    std::wstring_view line2 = L"OVERDRIVE";
    IDWriteTextFormat* line2Fmt = fontOrbMain155Bold_;
    if (busy_) {
        line1 = L"ĐANG";
        line2 = L"XỬ LÝ…";
        line2Fmt = fontOrbMain135Bold_;
    } else if (isOn) {
        if (stopB >= 0.5f) {
            line1 = L"BẤM ĐỂ";
            line2 = L"DỪNG";
            line2Fmt = fontOrbMain155Bold_;
        } else {
            line1 = L"OVERDRIVE";
            line2 = L"ĐANG BẬT";
        }
    }
    const D2D1_COLOR_F line1Col = Theme::LerpColor(
        Theme::LerpColor(Theme::OD31_CORE_SUB_OFF, Theme::OD31_CORE_SUB_ON, actB),
        Theme::OD31_CORE_POWER_STOP, stopB);
    DrawTextSnapped(ui, line1, fontOrbSub95Semi_, D2D1::RectF(-56.0f, 4.0f, 56.0f, 18.0f), line1Col, DWRITE_TEXT_ALIGNMENT_CENTER);
    DrawTextSnapped(ui, line2, line2Fmt, D2D1::RectF(-58.0f, 17.0f, 58.0f, 40.0f), Theme::OD31_CORE_MAIN_WHITE, DWRITE_TEXT_ALIGNMENT_CENTER);

    ui.rt->SetTransform(savedTransform);
}

void TurboView::RenderRightCard(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& card = m.rightCard;
    draw::FillRoundRect(ui, D2D1::RectF(card.left - 1.0f, card.top + 3.0f, card.right + 1.0f, card.bottom + 6.0f),
                        kCardRadius + 2.0f, Theme::TURBO_ELEV_SHADOW_2);
    FillRoundRectVertCached(ui, brCardBg_, card, kCardRadius, Theme::TURBO_PRO_CARD_TOP);
    draw::DrawRoundRect(ui, card, kCardRadius, Theme::BORDER_DEFAULT, 1.0f);

    // Vùng B Row 1: Title + clean count + Utility buttons ("Tắt tất cả" & "Mặc định")
    int enabledCount = 0;
    for (int i = 0; i < kModuleCount; ++i) {
        if (!IsModuleLocked(i) && options_.GetModuleEnabled(i)) {
            ++enabledCount;
        }
    }
    const std::wstring headerTitle = L"Hồ sơ & Mô-đun (" + std::to_wstring(enabledCount) + L"/20)";
    DrawTextSnapped(
        ui, headerTitle, fontHeading145Bold_,
        D2D1::RectF(card.left + kCardPad, card.top + 8.0f, m.disableAllBtn.left - 10.0f, card.top + 34.0f),
        Theme::TITLE_GENZ
    );

    draw::DrawSecondaryButton(
        ui, m.disableAllBtn, L"Tắt tất cả",
        !busy_ && hover_.kind == HitKind::BtnDisableAll,
        !busy_ && pressed_.kind == HitKind::BtnDisableAll,
        8.0f
    );
    draw::DrawSecondaryButton(
        ui, m.resetDefaultsBtn, L"Mặc định",
        !busy_ && hover_.kind == HitKind::BtnResetDefaults,
        !busy_ && pressed_.kind == HitKind::BtnResetDefaults,
        8.0f
    );

    // Vùng B Row 2: 5 Quick Profile Chips
    draw::FillRoundRect(ui, m.profileTrackRect, 9.0f, Theme::W54_SEG_TRACK_BG);
    draw::DrawRoundRect(ui, m.profileTrackRect, 9.0f, Theme::W54_SEG_TRACK_BORDER, 1.0f);
    const int activeProfileIdx = static_cast<int>(options_.profile);
    for (int i = 0; i < kProfileCount; ++i) {
        const D2D1_RECT_F& sr = m.profileSegRects[static_cast<size_t>(i)];
        const bool isAct = (i == activeProfileIdx);
        const bool isHov = (!busy_ && hover_.kind == HitKind::ProfileSegment && hover_.index == i);
        if (isAct) {
            draw::FillRoundRect(ui, sr, 7.0f, Theme::W54_SEG_ACTIVE_BG);
            draw::DrawRoundRect(ui, sr, 7.0f, Theme::W54_SEG_ACTIVE_BORDER, 1.0f);
        } else if (isHov) {
            draw::FillRoundRect(ui, sr, 7.0f, Theme::W54_MENU_HOVER);
        }
        DrawTextSnapped(
            ui, kProfileLabels[static_cast<size_t>(i)],
            isAct ? fontBtn12Semi_ : fontModSub115_,
            sr,
            isAct ? Theme::W54_SEG_ACTIVE_TEXT : (isHov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY),
            DWRITE_TEXT_ALIGNMENT_CENTER
        );
    }

    // Vùng B Row 3: Dynamic real hardware suggestion line
    {
        const D2D1_RECT_F& hr = m.hwSuggestionRect;
        draw::FillRoundRect(ui, hr, 7.0f, Theme::W53_SPEC_GROUP_BG);
        const float hcy = (hr.top + hr.bottom) * 0.5f;
        draw::FillCircle(ui, hr.left + 10.0f, hcy, 2.8f, Theme::ACCENT_PRIMARY);
        DrawTextSnapped(
            ui, BuildHardwareSuggestionLine(), fontModSub115_,
            D2D1::RectF(hr.left + 18.0f, hr.top, hr.right - 8.0f, hr.bottom),
            Theme::TEXT_SECONDARY
        );
    }

    draw::DrawLine(ui, card.left + 1.0f, m.rightDividerY, card.right - 1.0f, m.rightDividerY, Theme::TURBO_DIVIDER, 1.0f);

    // Vùng C: Scrollable 4 Collapsible Accordion Groups (Zero-Jitter ScopedScrollTextMode!)
    ui.rt->PushAxisAlignedClip(m.rightScrollViewport, D2D1_ANTIALIAS_MODE_ALIASED);
    {
        draw::ScopedScrollTextMode scrollTextMode(ui, rightScroll_.IsAnimating());
        const UiResources scrollUi = scrollTextMode.MakeUi(ui);

        if (m.hasSessionReportCard) {
            RenderSessionReportCard(scrollUi, m);
        }

        const float cullTop = m.rightScrollViewport.top - 16.0f;
        const float cullBot = m.rightScrollViewport.bottom + 16.0f;

        for (int g = 0; g < kGroupCount; ++g) {
            const auto& grp = kModuleGroups[static_cast<size_t>(g)];
            const auto& ga = groupAnims_[static_cast<size_t>(g)];
            const D2D1_RECT_F& gh = m.groupHeaderRects[static_cast<size_t>(g)];

            if (gh.bottom >= cullTop && gh.top <= cullBot) {
                int grpActive = 0;
                for (size_t k = 0; k < grp.count; ++k) {
                    const int idx = grp.indices[k];
                    if (!IsModuleLocked(idx) && options_.GetModuleEnabled(idx)) {
                        ++grpActive;
                    }
                }
                const bool ghHov = (hover_.kind == HitKind::GroupHeader && hover_.index == g);
                draw::FillRoundRect(
                    scrollUi, gh, 9.0f,
                    ghHov ? Theme::W54_MENU_HOVER : (ga.expanded ? Theme::W53_SPEC_GROUP_BG : Theme::BG_SURFACE_SUBTLE)
                );
                draw::DrawRoundRect(
                    scrollUi, gh, 9.0f,
                    ghHov ? Theme::BORDER_ACTIVE : Theme::W54_GROUP_DIVIDER,
                    1.0f
                );

                // Left subtle active indicator bar when expanded
                if (ga.expanded) {
                    draw::FillRoundRect(
                        scrollUi,
                        D2D1::RectF(gh.left + 3.0f, gh.top + 9.0f, gh.left + 6.0f, gh.bottom - 9.0f),
                        1.5f,
                        Theme::ACCENT_PRIMARY
                    );
                }

                const std::wstring grpLabel = std::wstring(grp.title) + L" (" +
                                              std::to_wstring(grpActive) + L"/" +
                                              std::to_wstring(grp.count) + L")";
                DrawTextSnapped(
                    scrollUi, grpLabel, fontModTitle125Semi_,
                    D2D1::RectF(gh.left + 14.0f, gh.top, gh.right - 34.0f, gh.bottom),
                    ga.expanded ? Theme::TITLE_GENZ : Theme::W54_GROUP_LABEL
                );

                // Crisp chevron arrow on right
                const float cx = gh.right - 18.0f;
                const float cy = (gh.top + gh.bottom) * 0.5f;
                const D2D1_COLOR_F chevCol = ga.expanded ? Theme::ACCENT_PRIMARY : Theme::TEXT_MUTED;
                if (ga.pos > 0.5f) {
                    draw::DrawLine(scrollUi, cx - 4.0f, cy + 2.0f, cx, cy - 2.2f, chevCol, 1.6f);
                    draw::DrawLine(scrollUi, cx, cy - 2.2f, cx + 4.0f, cy + 2.0f, chevCol, 1.6f);
                } else {
                    draw::DrawLine(scrollUi, cx - 4.0f, cy - 2.0f, cx, cy + 2.2f, chevCol, 1.6f);
                    draw::DrawLine(scrollUi, cx, cy + 2.2f, cx + 4.0f, cy - 2.0f, chevCol, 1.6f);
                }
            }

            if (ga.pos > 0.005f) {
                const D2D1_RECT_F& clipR = m.groupBodyClipRects[static_cast<size_t>(g)];
                if (clipR.bottom >= cullTop && clipR.top <= cullBot) {
                    scrollUi.rt->PushAxisAlignedClip(clipR, D2D1_ANTIALIAS_MODE_ALIASED);
                    for (size_t k = 0; k < grp.count; ++k) {
                        const int modIdx = grp.indices[k];
                        const auto& ml = m.moduleCards[static_cast<size_t>(modIdx)];
                        // Strict viewport culling
                        if (ml.cardRect.bottom < cullTop || ml.cardRect.top > cullBot) {
                            continue;
                        }
                        RenderModuleCard(scrollUi, ml);
                    }
                    scrollUi.rt->PopAxisAlignedClip();
                }
            }
        }
    }

    // 28px Vertical Bottom Fade Strip (pure ID2D1LinearGradientBrush — ZERO PushLayer!)
    if (brBottomFade_ && m.rightMaxScroll > 0.5f) {
        const float rem = m.rightMaxScroll - rightScroll_.SnappedY(lastDpiScale_);
        if (rem > 1.0f) {
            const float strength = (std::clamp)(rem / kBottomFadeH, 0.0f, 1.0f) *
                                   (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
            if (strength > 0.005f) {
                const D2D1_RECT_F fadeR = D2D1::RectF(
                    m.rightScrollViewport.left,
                    (std::max)(m.rightScrollViewport.top, m.rightScrollViewport.bottom - kBottomFadeH),
                    m.rightScrollViewport.right,
                    m.rightScrollViewport.bottom);
                brBottomFade_->SetStartPoint(D2D1::Point2F(fadeR.left, fadeR.top));
                brBottomFade_->SetEndPoint(D2D1::Point2F(fadeR.left, fadeR.bottom));
                brBottomFade_->SetOpacity(strength);
                ui.rt->FillRectangle(fadeR, brBottomFade_);
            }
        }
    }

    ui.rt->PopAxisAlignedClip();

    if (m.rightMaxScroll > 0.5f) {
        const bool activeBar = draggingScrollbar_ || hover_.kind == HitKind::ScrollbarThumb;
        draw::FillRoundRect(ui, m.scrollThumbRect, kScrollbarW * 0.5f,
                            activeBar ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
    }
}

void TurboView::RenderSessionReportCard(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.sessionReportCardRect;
    if (r.bottom < m.rightScrollViewport.top - 16.0f || r.top > m.rightScrollViewport.bottom + 16.0f) {
        return;
    }

    draw::FillRoundRect(ui, r, 11.0f, Theme::W54_REPORT_CARD_BG);
    draw::DrawRoundRect(ui, r, 11.0f, Theme::W54_REPORT_CARD_BORDER, 1.1f);

    const bool liveMode = status_.active;
    const uint64_t elapsed = liveMode ? metrics_.activeElapsedSec : lastSessionReport_.elapsedSec;
    const std::wstring head = (liveMode ? L"Báo cáo phiên đang chạy  ·  " : L"Báo cáo phiên vừa dừng  ·  ") +
                              FormatElapsedHms(elapsed);
    DrawTextSnapped(
        ui, head, fontModTitle125Semi_,
        D2D1::RectF(r.left + 12.0f, r.top + 7.0f, m.sessionReportCloseBtn.left - 8.0f, r.top + 27.0f),
        Theme::TITLE_GENZ
    );

    const bool closeHov = (hover_.kind == HitKind::BtnDismissSessionReport);
    if (closeHov) {
        draw::FillRoundRect(ui, m.sessionReportCloseBtn, 6.0f, Theme::W54_MENU_HOVER);
    }
    DrawTextSnapped(ui, L"×", fontHeading145Bold_, m.sessionReportCloseBtn,
                    closeHov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER);

    const uint64_t ramB = liveMode ? metrics_.baselineRamAvailMB : lastSessionReport_.ramAvailBeforeMB;
    const uint64_t ramA = liveMode ? metrics_.ramAvailMB : lastSessionReport_.ramAvailAfterMB;
    const uint32_t procB = liveMode ? metrics_.baselineProcesses : lastSessionReport_.procBefore;
    const uint32_t procA = liveMode ? ((status_.processCount > 0u) ? status_.processCount : metrics_.totalProcesses)
                                    : lastSessionReport_.procAfter;
    const int pingB = liveMode ? metrics_.baselinePingMs : lastSessionReport_.pingBeforeMs;
    const int pingA = liveMode ? metrics_.pingMs : lastSessionReport_.pingAfterMs;

    std::wstring line1;
    const int64_t netRamMB = static_cast<int64_t>(ramA) - static_cast<int64_t>(ramB);
    if (ramB > 0u || ramA > 0u) {
        const double netGb = static_cast<double>(netRamMB) / 1024.0;
        wchar_t deltaBuf[24]{};
        if (std::fabs(netGb) < 0.05) {
            ::swprintf_s(deltaBuf, L" (±0.0 GB)");
        } else {
            ::swprintf_s(deltaBuf, L" (%+.1f GB)", netGb);
        }
        line1 = L"RAM trống: " + FormatGbOneDecimal(ramB) + L" → " + FormatGbOneDecimal(ramA) + L" GB" + deltaBuf;
    }
    if (procB > 0u && procA > 0u) {
        if (!line1.empty()) line1 += L"   ·   ";
        line1 += L"Tiến trình: " + std::to_wstring(procB) + L" → " + std::to_wstring(procA);
    }
    if (pingB >= 0 && pingA >= 0) {
        if (!line1.empty()) line1 += L"   ·   ";
        line1 += L"Độ trễ: " + std::to_wstring(pingB) + L" → " + std::to_wstring(pingA) + L" ms";
    }
    const uint64_t freed = liveMode
        ? ((metrics_.sessionRamFreedMB > 0u) ? metrics_.sessionRamFreedMB : status_.ramFreedMB)
        : lastSessionReport_.ramFreedMB;
    if (line1.empty()) {
        line1 = L"Tạm xả bộ nhớ đệm: " + std::to_wstring(freed) + L" MB";
    }
    DrawTextSnapped(
        ui, line1, fontModSub115_,
        D2D1::RectF(r.left + 12.0f, r.top + 30.0f, m.sessionReportSaveBtn.left - 10.0f, r.top + 50.0f),
        Theme::TEXT_PRIMARY
    );

    const bool hasFps = liveMode ? metrics_.hasFps : lastSessionReport_.hasFps;
    const double avgFps = liveMode ? metrics_.avgFps : lastSessionReport_.avgFps;
    const double lowFps = liveMode ? metrics_.low1PctFps : lastSessionReport_.low1PctFps;
    if (hasFps && avgFps > 0.5) {
        const std::wstring fpsLine = L"Khung hình đo thật: " +
            std::to_wstring(static_cast<int>(std::lround(avgFps))) + L" FPS  ·  1% Low " +
            std::to_wstring(static_cast<int>(std::lround(lowFps))) + L" FPS";
        DrawTextSnapped(
            ui, fpsLine, fontBadge105Bold_,
            D2D1::RectF(r.left + 12.0f, r.top + 52.0f, m.sessionReportSaveBtn.left - 10.0f, r.bottom - 8.0f),
            Theme::W54_DELTA_GOOD
        );
    } else if (freed > 0u && netRamMB <= 100) {
        const std::wstring note = L"Tạm xả lúc bật: " + std::to_wstring(freed) +
            L" MB · Windows đã nạp lại bộ nhớ đệm (bình thường trên máy 8 GB)";
        DrawTextSnapped(
            ui, note, fontBadge105Bold_,
            D2D1::RectF(r.left + 12.0f, r.top + 52.0f, m.sessionReportSaveBtn.left - 10.0f, r.bottom - 8.0f),
            Theme::TEXT_SECONDARY
        );
    } else if (freed > 0u) {
        const std::wstring note = L"Tạm xả lúc bật: " + std::to_wstring(freed) + L" MB";
        DrawTextSnapped(
            ui, note, fontBadge105Bold_,
            D2D1::RectF(r.left + 12.0f, r.top + 52.0f, m.sessionReportSaveBtn.left - 10.0f, r.bottom - 8.0f),
            Theme::TEXT_SECONDARY
        );
    }

    draw::DrawSecondaryButton(
        ui, m.sessionReportSaveBtn, L"Lưu báo cáo",
        hover_.kind == HitKind::BtnSaveSessionReport,
        pressed_.kind == HitKind::BtnSaveSessionReport,
        8.0f
    );
}

void TurboView::RenderModuleCard(const UiResources& ui, const ModuleCardLayout& ml) const {
    const int idx = ml.modIndex;
    const size_t sIdx = static_cast<size_t>(idx);
    const auto& meta = kModuleMeta[sIdx];
    const bool locked = IsModuleLocked(idx);
    const bool isOn = !locked && options_.GetModuleEnabled(idx);
    const bool isExpanded = (ml.expandProgress > 0.01f);
    const bool cardHov = (hover_.kind == HitKind::ModuleCardBody && hover_.index == idx) ||
                         (hover_.kind == HitKind::ModuleToggle && hover_.index == idx);

    const D2D1_COLOR_F bg = locked
        ? Theme::HC52_DRAWER_ROW_LOCKED
        : (isExpanded ? Theme::BG_CARD : (cardHov ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD));
    const D2D1_COLOR_F bd = (isExpanded || cardHov) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT;

    draw::FillRoundRect(ui, ml.cardRect, kModCardRadius, bg);
    draw::DrawRoundRect(ui, ml.cardRect, kModCardRadius, bd, 1.0f);

    const float hCy = (ml.headerRowRect.top + ml.headerRowRect.bottom) * 0.5f;

    // Left 32x32 square vector icon box (ZERO lightning icons!)
    const D2D1_RECT_F icoR = D2D1::RectF(ml.headerRowRect.left + 10.0f, hCy - 16.0f,
                                         ml.headerRowRect.left + 42.0f, hCy + 16.0f);
    draw::FillRoundRect(ui, icoR, 8.0f, isOn ? Theme::ICON_BOX_BG : Theme::BG_SURFACE_SUBTLE);
    draw::DrawRoundRect(ui, icoR, 8.0f, isOn ? Theme::ICON_BOX_BORDER : Theme::BORDER_DEFAULT, 1.0f);

    const float icoCx = (icoR.left + icoR.right) * 0.5f;
    const float icoCy = (icoR.top + icoR.bottom) * 0.5f;
    if (locked) {
        DrawLockMini(ui, icoCx, icoCy, Theme::TEXT_MUTED);
    } else if (moduleIconGeos_[sIdx]) {
        const D2D1_COLOR_F icoCol = draw::ApplyContentAlpha(ui, isOn ? Theme::ACCENT_PRIMARY : Theme::TEXT_SECONDARY);
        if (icoCol.a > 0.001f) {
            D2D1_MATRIX_3X2_F savedXf{};
            ui.rt->GetTransform(&savedXf);
            ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(icoCx, icoCy) * savedXf);
            ui.brush->SetColor(icoCol);
            ui.rt->DrawGeometry(moduleIconGeos_[sIdx], ui.brush, 1.55f, roundStrokeStyle_);
            ui.rt->SetTransform(savedXf);
        }
    }

    // Right: Uniform brand-blue toggle switch + subtle chevron + concise metric chip
    DrawUniformBrandToggle(
        ui, ml.toggleRect,
        toggleAnims_[sIdx].pos,
        hover_.kind == HitKind::ModuleToggle && hover_.index == idx,
        locked,
        brToggleOn_, brToggleOnHover_
    );

    const float chevX = ml.toggleRect.left - 14.0f;
    const D2D1_COLOR_F chevCol = Theme::TEXT_MUTED;
    if (ml.expandProgress > 0.5f) {
        draw::DrawLine(ui, chevX - 3.5f, hCy + 1.5f, chevX, hCy - 2.0f, chevCol, 1.4f);
        draw::DrawLine(ui, chevX, hCy - 2.0f, chevX + 3.5f, hCy + 1.5f, chevCol, 1.4f);
    } else {
        draw::DrawLine(ui, chevX - 3.5f, hCy - 1.5f, chevX, hCy + 2.0f, chevCol, 1.4f);
        draw::DrawLine(ui, chevX, hCy + 2.0f, chevX + 3.5f, hCy - 1.5f, chevCol, 1.4f);
    }

    const std::wstring chipTxt = BuildModuleMetricChip(idx);
    float rightTextBound = chevX - 10.0f;
    if (!chipTxt.empty()) {
        const float chipW = (std::clamp)(static_cast<float>(chipTxt.size()) * 6.5f + 16.0f, 52.0f, 96.0f);
        const D2D1_RECT_F chipR = D2D1::RectF(rightTextBound - chipW, hCy - 10.0f, rightTextBound, hCy + 10.0f);
        draw::FillRoundRect(ui, chipR, 6.0f, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, chipR, 6.0f, Theme::BORDER_DEFAULT, 1.0f);
        DrawTextSnapped(ui, chipTxt, fontBadge105Bold_, chipR,
                        locked ? Theme::TEXT_MUTED : Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER);
        rightTextBound = chipR.left - 8.0f;
    }

    // Cached IDWriteTextLayout rendering for Title & 1-line Description (ZERO per-frame alloc!)
    const float textL = icoR.right + 10.0f;
    const bool isNew = IsModuleNew(idx);
    constexpr float kNewW = 34.0f;
    constexpr float kNewGap = 6.0f;
    const float titleMaxR = isNew ? (std::max)(textL + 40.0f, rightTextBound - kNewW - kNewGap) : rightTextBound;
    const D2D1_DRAW_TEXT_OPTIONS textOpts = ui.isScrolling
        ? D2D1_DRAW_TEXT_OPTIONS_CLIP
        : (D2D1_DRAW_TEXT_OPTIONS_NO_SNAP | D2D1_DRAW_TEXT_OPTIONS_CLIP);

    const D2D1_RECT_F titleR = draw::SnapRect(
        ui, D2D1::RectF(textL, ml.headerRowRect.top + 8.0f, titleMaxR, ml.headerRowRect.top + 27.0f));
    const D2D1_COLOR_F titleCol = draw::ApplyContentAlpha(ui, locked ? Theme::TEXT_MUTED : Theme::TITLE_GENZ);
    if (cachedTitleLayouts_[sIdx] && titleCol.a > 0.001f) {
        ui.rt->PushAxisAlignedClip(titleR, D2D1_ANTIALIAS_MODE_ALIASED);
        ui.brush->SetColor(titleCol);
        ui.rt->DrawTextLayout(D2D1::Point2F(titleR.left, titleR.top), cachedTitleLayouts_[sIdx], ui.brush, textOpts);
        ui.rt->PopAxisAlignedClip();
    } else {
        DrawTextSnapped(ui, meta.title, fontModTitle125Semi_, titleR, locked ? Theme::TEXT_MUTED : Theme::TITLE_GENZ);
    }

    if (isNew) {
        const float availW = (std::max)(1.0f, titleMaxR - textL);
        const float measW = (cachedTitleWidths_[sIdx] > 1.0f) ? (std::min)(availW, cachedTitleWidths_[sIdx]) : availW;
        const float chipL = (std::min)(rightTextBound - kNewW, textL + measW + kNewGap);
        const D2D1_RECT_F newR = D2D1::RectF(chipL, ml.headerRowRect.top + 9.0f, chipL + kNewW, ml.headerRowRect.top + 25.0f);
        draw::FillRoundRect(ui, newR, 5.5f, Theme::W54_NEW_BG);
        draw::DrawRoundRect(ui, newR, 5.5f, Theme::W54_NEW_BORDER, 1.0f);
        DrawTextSnapped(ui, L"Mới", fontBadge105Bold_, newR, Theme::W54_NEW_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    const D2D1_RECT_F subR = draw::SnapRect(
        ui, D2D1::RectF(textL, ml.headerRowRect.top + 28.0f, rightTextBound, ml.headerRowRect.bottom - 7.0f));
    const D2D1_COLOR_F subCol = draw::ApplyContentAlpha(ui, locked ? Theme::W54_DISABLED_REASON : Theme::TEXT_SECONDARY);
    if (cachedSubLayouts_[sIdx] && subCol.a > 0.001f) {
        ui.rt->PushAxisAlignedClip(subR, D2D1_ANTIALIAS_MODE_ALIASED);
        ui.brush->SetColor(subCol);
        ui.rt->DrawTextLayout(D2D1::Point2F(subR.left, subR.top), cachedSubLayouts_[sIdx], ui.brush, textOpts);
        ui.rt->PopAxisAlignedClip();
    } else {
        DrawTextSnapped(ui, locked ? std::wstring_view(cpuIsoLockReason_) : std::wstring_view(meta.subtitle),
                        fontModSub115_, subR, locked ? Theme::W54_DISABLED_REASON : Theme::TEXT_SECONDARY);
    }

    // In-place Expanded Module Detail Drawer (Details + Risk badge + 3-step intensity ONLY when clicked!)
    if (isExpanded && ml.drawerRect.bottom > ml.drawerRect.top + 2.0f) {
        ui.rt->PushAxisAlignedClip(ml.drawerRect, D2D1_ANTIALIAS_MODE_ALIASED);

        const float dL = ml.drawerRect.left + 12.0f;
        const float dR = ml.drawerRect.right - 12.0f;
        const float dTop = ml.drawerRect.top;
        draw::DrawLine(ui, dL, dTop, dR, dTop, Theme::W54_GROUP_DIVIDER, 1.0f);

        const std::wstring fullDetail = std::wstring(L"Thay đổi cụ thể: ") + meta.detail;
        DrawTextSnapped(
            ui, fullDetail, fontModSub115_,
            D2D1::RectF(dL, dTop + 6.0f, dR, dTop + 38.0f),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true
        );

        // Risk Badge (Red strictly reserved for Risk!) + Reversibility guarantee
        const float riskY = dTop + 40.0f;
        D2D1_COLOR_F rBg = Theme::W54_RISK_SAFE_BG;
        D2D1_COLOR_F rBd = Theme::W54_RISK_SAFE_BORDER;
        D2D1_COLOR_F rFg = Theme::W54_RISK_SAFE_TEXT;
        const wchar_t* rLbl = L"An toàn";
        if (meta.risk == ModRisk::Warn) {
            rBg = Theme::W54_RISK_WARN_BG;
            rBd = Theme::W54_RISK_WARN_BORDER;
            rFg = Theme::W54_RISK_WARN_TEXT;
            rLbl = L"Cảnh báo";
        } else if (meta.risk == ModRisk::High) {
            rBg = Theme::W54_RISK_HIGH_BG;
            rBd = Theme::W54_RISK_HIGH_BORDER;
            rFg = Theme::W54_RISK_HIGH_TEXT;
            rLbl = L"Rủi ro";
        }
        const D2D1_RECT_F riskPill = D2D1::RectF(dL, riskY, dL + 66.0f, riskY + 18.0f);
        draw::FillRoundRect(ui, riskPill, 6.0f, rBg);
        draw::DrawRoundRect(ui, riskPill, 6.0f, rBd, 1.0f);
        DrawTextSnapped(ui, rLbl, fontBadge105Bold_, riskPill, rFg, DWRITE_TEXT_ALIGNMENT_CENTER);

        DrawTextSnapped(
            ui, L"· Sẽ hoàn tác hoàn toàn khi tắt", fontModSub115_,
            D2D1::RectF(riskPill.right + 8.0f, riskY, dR, riskY + 18.0f),
            Theme::TEXT_SECONDARY
        );

        // 3-Step Intensity Segmented Selector: Nhẹ | Vừa | Sâu
        const float intY = dTop + 62.0f;
        const float intH = 26.0f;
        DrawTextSnapped(ui, L"Mức độ:", fontBtn12Semi_, D2D1::RectF(dL, intY, dL + 58.0f, intY + intH), Theme::TEXT_SECONDARY);

        const D2D1_RECT_F intTrack = D2D1::RectF(ml.cardRect.left + 74.0f, intY, ml.cardRect.left + 74.0f + 168.0f, intY + intH);
        draw::FillRoundRect(ui, intTrack, 7.0f, Theme::W54_SEG_TRACK_BG);
        draw::DrawRoundRect(ui, intTrack, 7.0f, Theme::W54_SEG_TRACK_BORDER, 1.0f);

        const int curInt = static_cast<int>(options_.intensities[sIdx]);
        for (int s = 0; s < kIntensityCount; ++s) {
            const D2D1_RECT_F& sr = ml.intensityRects[static_cast<size_t>(s)];
            const bool isAct = (s == curInt);
            const bool isHov = (!locked && !busy_ && hover_.kind == HitKind::IntensitySegment &&
                                hover_.index == idx && hover_.subIndex == s);
            if (isAct) {
                draw::FillRoundRect(ui, sr, 5.5f, Theme::W54_SEG_ACTIVE_BG);
                draw::DrawRoundRect(ui, sr, 5.5f, Theme::W54_SEG_ACTIVE_BORDER, 1.0f);
            } else if (isHov) {
                draw::FillRoundRect(ui, sr, 5.5f, Theme::W54_MENU_HOVER);
            }
            DrawTextSnapped(
                ui, kIntensityLabels[static_cast<size_t>(s)],
                isAct ? fontBadge105Bold_ : fontModSub115_,
                sr,
                locked ? Theme::TEXT_MUTED : (isAct ? Theme::W54_SEG_ACTIVE_TEXT : Theme::TEXT_SECONDARY),
                DWRITE_TEXT_ALIGNMENT_CENTER
            );
        }

        // Module 14 (index 13): Inline Opt-in Background App Checkboxes + Scan Button
        if (idx == 13) {
            const float appHdrY = intY + intH + 8.0f;
            DrawTextSnapped(
                ui, L"Chọn ứng dụng sẽ tạm đóng băng:", fontBtn12Semi_,
                D2D1::RectF(dL, appHdrY, ml.scanFreezeBtnRect.left - 8.0f, appHdrY + 24.0f),
                Theme::TEXT_PRIMARY
            );
            draw::DrawSecondaryButton(
                ui, ml.scanFreezeBtnRect, L"Quét ứng dụng",
                !busy_ && hover_.kind == HitKind::BtnScanFreezeApps,
                !busy_ && pressed_.kind == HitKind::BtnScanFreezeApps,
                7.0f
            );

            if (freezableApps_.empty()) {
                DrawTextSnapped(
                    ui, L"Bấm \"Quét ứng dụng\" để chọn ứng dụng nền cần tạm treo (mặc định không chọn sẵn).",
                    fontModSub115_,
                    D2D1::RectF(dL, appHdrY + 28.0f, dR, appHdrY + 50.0f),
                    Theme::TEXT_MUTED
                );
            } else {
                for (size_t a = 0; a < ml.freezeAppRects.size() && a < freezableApps_.size(); ++a) {
                    const D2D1_RECT_F& ar = ml.freezeAppRects[a];
                    const auto& app = freezableApps_[a];
                    const bool checked = IsFreezeAppSelected(app.exeName);
                    const bool hov = (!busy_ && hover_.kind == HitKind::FreezeAppCheckbox &&
                                      hover_.index == idx && hover_.subIndex == static_cast<int>(a));

                    const float acy = (ar.top + ar.bottom) * 0.5f;
                    const D2D1_RECT_F box = D2D1::RectF(ar.left, acy - 7.0f, ar.left + 14.0f, acy + 7.0f);
                    draw::FillRoundRect(ui, box, 3.5f, checked ? Theme::ACCENT_PRIMARY : (hov ? Theme::W54_MENU_HOVER : Theme::BG_CARD));
                    draw::DrawRoundRect(ui, box, 3.5f, checked ? Theme::ACCENT_PRIMARY : Theme::BORDER_DEFAULT, 1.1f);
                    if (checked) {
                        draw::DrawLine(ui, box.left + 3.0f, acy + 0.3f, box.left + 5.8f, acy + 3.0f, Theme::TEXT_ON_ACCENT, 1.6f);
                        draw::DrawLine(ui, box.left + 5.8f, acy + 3.0f, box.right - 2.8f, acy - 2.8f, Theme::TEXT_ON_ACCENT, 1.6f);
                    }

                    const std::wstring appLabel = (app.displayTitle.empty() ? app.exeName : app.displayTitle) +
                        (app.workingSetMB > 0u ? (L" (" + std::to_wstring(app.workingSetMB) + L" MB)") : L"");
                    DrawTextSnapped(
                        ui, appLabel, fontModSub115_,
                        D2D1::RectF(box.right + 7.0f, ar.top, ar.right, ar.bottom),
                        checked ? Theme::TITLE_GENZ : Theme::TEXT_SECONDARY
                    );
                }
            }
        }

        ui.rt->PopAxisAlignedClip();
    }
}

void TurboView::RenderSessionBar(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& r = m.sessionBarRect;
    draw::FillRoundRect(ui, r, 11.0f, Theme::W54_SESSION_BAR_BG);
    draw::DrawRoundRect(ui, r, 11.0f, Theme::W54_SESSION_BAR_BORDER, 1.1f);

    const float cy = (r.top + r.bottom) * 0.5f;
    draw::FillCircle(ui, r.left + 14.0f, cy, 3.8f, Theme::W54_DELTA_GOOD);

    const int svcs = (metrics_.activeServicesPaused > 0) ? metrics_.activeServicesPaused : status_.servicesPaused;

    std::wstring line = L"Đang chạy " + FormatElapsedHms(metrics_.activeElapsedSec);
    if (metrics_.hasBaseline && metrics_.baselineRamAvailMB > 0u) {
        const int64_t netMB = static_cast<int64_t>(metrics_.ramAvailMB) -
                              static_cast<int64_t>(metrics_.baselineRamAvailMB);
        const double netGb = static_cast<double>(netMB) / 1024.0;
        wchar_t dBuf[24]{};
        if (std::fabs(netGb) < 0.05) {
            ::swprintf_s(dBuf, L" (±0.0 GB)");
        } else {
            ::swprintf_s(dBuf, L" (%+.1f GB)", netGb);
        }
        line += L" · RAM trống " + FormatGbOneDecimal(metrics_.baselineRamAvailMB) +
                L" → " + FormatGbOneDecimal(metrics_.ramAvailMB) + L" GB" + dBuf;
    } else {
        line += L" · Tạm xả " + std::to_wstring((metrics_.sessionRamFreedMB > 0u) ? metrics_.sessionRamFreedMB : status_.ramFreedMB) + L" MB";
    }
    line += L" · " + std::to_wstring(svcs) + L" dịch vụ tạm dừng";
    if (metrics_.hasFps && metrics_.avgFps > 0.5) {
        line += L" · " + std::to_wstring(static_cast<int>(std::lround(metrics_.avgFps))) + L" FPS";
    }

    DrawTextSnapped(
        ui, line, fontBtn12Semi_,
        D2D1::RectF(r.left + 25.0f, r.top, m.sessionBarReportBtn.left - 10.0f, r.bottom),
        Theme::W54_SESSION_BAR_TEXT
    );

    draw::DrawSecondaryButton(
        ui, m.sessionBarReportBtn, L"Xem báo cáo phiên",
        hover_.kind == HitKind::SessionBarReport,
        pressed_.kind == HitKind::SessionBarReport,
        7.0f
    );

    const bool hov = !busy_ && hover_.kind == HitKind::SessionBarStop;
    draw::FillRoundRect(ui, m.sessionBarStopBtn, 7.0f, hov ? Theme::W54_RISK_HIGH_BG : Theme::BG_CARD);
    draw::DrawRoundRect(ui, m.sessionBarStopBtn, 7.0f, Theme::W54_RISK_HIGH_BORDER, 1.0f);
    DrawTextSnapped(ui, L"Dừng", fontBtn12Semi_, m.sessionBarStopBtn, Theme::W54_RISK_HIGH_TEXT, DWRITE_TEXT_ALIGNMENT_CENTER);
}

void TurboView::DrawTextSnapped(const UiResources& ui,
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

    const D2D1_RECT_F drawR = ui.isScrolling ? rect : draw::SnapRect(ui, rect);
    const D2D1_DRAW_TEXT_OPTIONS opts =
        D2D1_DRAW_TEXT_OPTIONS_NO_SNAP | D2D1_DRAW_TEXT_OPTIONS_CLIP;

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
        drawR,
        ui.brush,
        opts,
        DWRITE_MEASURING_MODE_NATURAL);

    useFmt->SetTextAlignment(prevH);
    useFmt->SetParagraphAlignment(prevV);
    useFmt->SetWordWrapping(prevWrap);
}

bool TurboView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;
    hasLastMouse_ = true;
    const LayoutMetrics m = ComputeLayout(bounds, lastDpiScale_);

    if (draggingScrollbar_ && m.rightMaxScroll > 0.5f) {
        const float trH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float thH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float travel = (std::max)(1.0f, trH - thH);
        const float topY = (std::clamp)(y - scrollDragOffsetY_, m.scrollTrackRect.top, m.scrollTrackRect.top + travel);
        rightScroll_.SetMaxScroll(m.rightMaxScroll);
        rightScroll_.SetDragTarget(((topY - m.scrollTrackRect.top) / travel) * m.rightMaxScroll);
        return true;
    }

    const HitResult prev = hover_;
    hover_ = draw::PointInRect(x, y, bounds) ? HitTest(x, y, m) : HitResult{};
    return hover_ != prev;
}

bool TurboView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;
    hasLastMouse_ = true;
    const LayoutMetrics m = ComputeLayout(bounds, lastDpiScale_);
    const HitResult h = HitTest(x, y, m);
    hover_ = h;
    pressed_ = h;

    if (h.kind == HitKind::ScrollbarThumb && m.rightMaxScroll > 0.5f) {
        draggingScrollbar_ = true;
        scrollDragOffsetY_ = y - m.scrollThumbRect.top;
        return true;
    }
    if (h.kind == HitKind::ScrollbarTrack && m.rightMaxScroll > 0.5f) {
        const float trH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float thH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float travel = (std::max)(1.0f, trH - thH);
        const float topY = (std::clamp)(y - thH * 0.5f, m.scrollTrackRect.top, m.scrollTrackRect.top + travel);
        rightScroll_.SetMaxScroll(m.rightMaxScroll);
        rightScroll_.SetDragTarget(((topY - m.scrollTrackRect.top) / travel) * m.rightMaxScroll);
        draggingScrollbar_ = true;
        scrollDragOffsetY_ = thH * 0.5f;
        return true;
    }

    return h.kind != HitKind::None;
}

bool TurboView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;
    hasLastMouse_ = true;
    if (draggingScrollbar_) {
        draggingScrollbar_ = false;
        pressed_ = {};
        return true;
    }

    const HitResult wasPressed = pressed_;
    pressed_ = {};
    if (wasPressed.kind == HitKind::None) {
        return false;
    }

    const LayoutMetrics m = ComputeLayout(bounds, lastDpiScale_);
    const HitResult nowHit = HitTest(x, y, m);
    hover_ = nowHit;
    if (nowHit != wasPressed) {
        return true;
    }

    switch (wasPressed.kind) {
    case HitKind::BtnPurgeRam:
        if (!busy_ && !purgingRam_ && onPurgeRamNow_) {
            onPurgeRamNow_();
        }
        break;
    case HitKind::BtnRefreshMetrics:
        if (!busy_ && onRefreshMetrics_) {
            onRefreshMetrics_();
        }
        break;
    case HitKind::BtnDisableAll:
        if (!busy_) {
            for (int i = 0; i < kModuleCount; ++i) {
                options_.SetModuleEnabled(i, false);
            }
            options_.profile = TurboProfile::Custom;
            SyncOptionToggleTargets(true);
            if (onDisableAllOptions_) {
                onDisableAllOptions_();
            }
            if (onOptionsChanged_) {
                onOptionsChanged_(options_);
            }
        }
        break;
    case HitKind::BtnResetDefaults:
        if (!busy_) {
            options_ = TurboOptions::PresetFor(TurboProfile::Game, cpuIsoSupported_);
            SyncOptionToggleTargets(true);
            if (onResetDefaultOptions_) {
                onResetDefaultOptions_();
            } else if (onOptionsChanged_) {
                onOptionsChanged_(options_);
            }
        }
        break;
    case HitKind::GaugeCenterOrb:
    case HitKind::BtnPrimaryAction:
        if (!busy_) {
            if (status_.active) {
                if (onDeactivateTurbo_) onDeactivateTurbo_();
            } else {
                if (onActivateTurbo_) onActivateTurbo_(options_);
            }
        }
        break;
    case HitKind::SessionBarReport:
        showLiveSessionReport_ = true;
        sessionReportDismissed_ = false;
        rightScroll_.ResetToTop();
        break;
    case HitKind::SessionBarStop:
        if (!busy_ && status_.active && onDeactivateTurbo_) {
            onDeactivateTurbo_();
        }
        break;
    case HitKind::ProfileSegment:
        if (!busy_ && wasPressed.index >= 0 && wasPressed.index < kProfileCount) {
            secReliefConfirmArmed_ = false;
            const auto prof = static_cast<TurboProfile>(wasPressed.index);
            if (prof == TurboProfile::Custom) {
                options_.profile = TurboProfile::Custom;
            } else {
                const auto savedFreezeTargets = options_.freezeTargetExes;
                options_ = TurboOptions::PresetFor(prof, cpuIsoSupported_);
                options_.freezeTargetExes = savedFreezeTargets;
            }
            SyncOptionToggleTargets(true);
            if (onOptionsChanged_) {
                onOptionsChanged_(options_);
            }
        }
        break;
    case HitKind::GroupHeader:
        ToggleGroupExpanded(wasPressed.index);
        break;
    case HitKind::ModuleToggle:
        if (!busy_ && wasPressed.index >= 0 && wasPressed.index < kModuleCount && !IsModuleLocked(wasPressed.index)) {
            MarkModuleSeenIfNew(wasPressed.index);
            const bool nextOn = !options_.GetModuleEnabled(wasPressed.index);
            if (wasPressed.index == 20 && nextOn && !secReliefConfirmArmed_) {
                secReliefConfirmArmed_ = true;
                expandedModIdx_ = 20;
                break;
            }
            secReliefConfirmArmed_ = false;
            options_.SetModuleEnabled(wasPressed.index, nextOn);
            options_.profile = TurboProfile::Custom;
            SyncOptionToggleTargets(true);
            if (onOptionsChanged_) {
                onOptionsChanged_(options_);
            }
        }
        break;
    case HitKind::ModuleCardBody:
        if (wasPressed.index >= 0 && wasPressed.index < kModuleCount) {
            MarkModuleSeenIfNew(wasPressed.index);
            ToggleExpandModule(wasPressed.index);
        }
        break;
    case HitKind::IntensitySegment:
        if (!busy_ && wasPressed.index >= 0 && wasPressed.index < kModuleCount &&
            wasPressed.subIndex >= 0 && wasPressed.subIndex < kIntensityCount &&
            !IsModuleLocked(wasPressed.index)) {
            options_.intensities[static_cast<size_t>(wasPressed.index)] =
                static_cast<TurboIntensity>(wasPressed.subIndex);
            options_.profile = TurboProfile::Custom;
            if (onOptionsChanged_) {
                onOptionsChanged_(options_);
            }
        }
        break;
    case HitKind::BtnScanFreezeApps:
        if (!busy_ && onScanFreezableApps_) {
            onScanFreezableApps_();
        }
        break;
    case HitKind::FreezeAppCheckbox:
        if (!busy_ && wasPressed.subIndex >= 0 &&
            static_cast<size_t>(wasPressed.subIndex) < freezableApps_.size()) {
            ToggleFreezeApp(freezableApps_[static_cast<size_t>(wasPressed.subIndex)].exeName);
        }
        break;
    case HitKind::BtnSaveSessionReport:
        if (onSaveSessionReport_) {
            onSaveSessionReport_();
        }
        break;
    case HitKind::BtnDismissSessionReport:
        sessionReportDismissed_ = true;
        showLiveSessionReport_ = false;
        break;
    default:
        break;
    }

    return true;
}

bool TurboView::OnMouseWheel(float delta, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    const LayoutMetrics m = ComputeLayout(bounds, lastDpiScale_);
    rightScroll_.SetMaxScroll(m.rightMaxScroll);
    if (m.rightMaxScroll <= 0.5f) {
        return false;
    }
    // Always scroll right column smoothly when cursor is anywhere over rightCard (including toggles,
    // group headers, module rows, or profile chips!) OR fallback unconditionally since left card doesn't scroll.
    const bool overRight = !hasLastMouse_ || draw::PointInRect(lastMouseX_, lastMouseY_, m.rightCard) ||
                           !draw::PointInRect(lastMouseX_, lastMouseY_, m.leftCard);
    if (overRight || m.rightMaxScroll > 0.5f) {
        rightScroll_.OnWheelDelta(delta);
        return true;
    }
    return false;
}

bool TurboView::OnKeyDown(WPARAM vk) {
    if (vk == VK_ESCAPE && expandedModIdx_ >= 0) {
        ToggleExpandModule(expandedModIdx_);
        return true;
    }
    return false;
}

void TurboView::OnDeactivate() {
    hover_ = {};
    pressed_ = {};
    secReliefConfirmArmed_ = false;
    draggingScrollbar_ = false;
    rightScroll_.JumpTo(rightScroll_.CurrentY());
}

void TurboView::OnDiscardDeviceResources() noexcept {
    ReleaseCachedResources();
}

bool TurboView::WantsHandCursor() const noexcept {
    switch (hover_.kind) {
    case HitKind::BtnPurgeRam:
    case HitKind::BtnRefreshMetrics:
    case HitKind::BtnDisableAll:
    case HitKind::BtnResetDefaults:
    case HitKind::GaugeCenterOrb:
    case HitKind::BtnPrimaryAction:
    case HitKind::ProfileSegment:
    case HitKind::GroupHeader:
    case HitKind::ModuleCardBody:
    case HitKind::ModuleToggle:
    case HitKind::IntensitySegment:
    case HitKind::FreezeAppCheckbox:
    case HitKind::BtnScanFreezeApps:
    case HitKind::BtnSaveSessionReport:
    case HitKind::BtnDismissSessionReport:
    case HitKind::SessionBarReport:
    case HitKind::SessionBarStop:
    case HitKind::ScrollbarThumb:
    case HitKind::ScrollbarTrack:
        return true;
    default:
        return draggingScrollbar_;
    }
}

UiCursor TurboView::GetDesiredCursor() const noexcept {
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

bool TurboView::UpdateAnimation(float dtSeconds) {
    const float dt = (std::clamp)(dtSeconds, 0.001f, 0.033f);
    bool any = false;

    if (rightScroll_.Update(dt)) {
        any = true;
    }

    const float targetOuterVel = busy_ ? kBusyOuterVelDeg : 0.0f;
    const float targetInnerVel = busy_ ? kBusyInnerVelDeg : 0.0f;
    const float blendK = 1.0f - std::exp(-kExpStateRate * dt);
    const float scaleK = 1.0f - std::exp(-kExpScaleRate * dt);

    curOuterVelDeg_ += (targetOuterVel - curOuterVelDeg_) * blendK;
    curInnerVelDeg_ += (targetInnerVel - curInnerVelDeg_) * blendK;
    if (std::fabs(curOuterVelDeg_ - targetOuterVel) <= kVelSnapEps) curOuterVelDeg_ = targetOuterVel;
    if (std::fabs(curInnerVelDeg_ - targetInnerVel) <= kVelSnapEps) curInnerVelDeg_ = targetInnerVel;

    if (std::fabs(curOuterVelDeg_) > kVelSnapEps || std::fabs(curInnerVelDeg_) > kVelSnapEps) {
        outerAngleDeg_ = std::fmod(outerAngleDeg_ + curOuterVelDeg_ * dt, 360.0f);
        innerAngleDeg_ = std::fmod(innerAngleDeg_ + curInnerVelDeg_ * dt, 360.0f);
        any = true;
    }

    auto stepFloat = [&](float& cur, float target, float k, float eps) {
        if (std::fabs(cur - target) > eps) {
            cur += (target - cur) * k;
            if (std::fabs(cur - target) <= eps) cur = target;
            any = true;
        }
    };
    stepFloat(coreScale_, TargetCoreScale(), scaleK, kScaleSnapEps);
    stepFloat(activeBlend_, TargetActiveBlend(), blendK, kBlendSnapEps);
    stepFloat(plasmaGlow_, TargetPlasmaGlow(), blendK, kBlendSnapEps);
    stepFloat(stopHoverBlend_, TargetStopHoverBlend(), blendK, kBlendSnapEps);
    stepFloat(readyHoverBlend_, TargetReadyHoverBlend(), blendK, kBlendSnapEps);

    if (ramSweepAnimating_) {
        ramSweepElapsed_ += dt;
        const float t = (std::clamp)(ramSweepElapsed_ / kRamSweepSec, 0.0f, 1.0f);
        displayedRamPct_ = ramSweepStartPct_ + (ramSweepTargetPct_ - ramSweepStartPct_) * EaseOutCubic(t);
        if (t >= 1.0f) {
            displayedRamPct_ = ramSweepTargetPct_;
            ramSweepAnimating_ = false;
        }
        any = true;
    }

    for (auto& st : toggleAnims_) {
        if (st.animating) {
            st.elapsed += dt;
            const float t = (std::clamp)(st.elapsed / kToggleAnimSec, 0.0f, 1.0f);
            st.pos = st.startPos + (st.targetPos - st.startPos) * EaseOutCubic(t);
            if (t >= 1.0f) {
                st.pos = st.targetPos;
                st.animating = false;
            }
            any = true;
        }
    }

    for (auto& ga : groupAnims_) {
        if (ga.animating) {
            ga.elapsed += dt;
            const float t = (std::clamp)(ga.elapsed / kGroupAnimSec, 0.0f, 1.0f);
            ga.pos = ga.startPos + (ga.targetPos - ga.startPos) * EaseOutCubic(t);
            if (t >= 1.0f) {
                ga.pos = ga.targetPos;
                ga.animating = false;
            }
            any = true;
        }
    }

    if (accordionAnimating_) {
        bool stillRunning = false;
        if (expandedModIdx_ >= 0 && expandAnimT_ < 1.0f) {
            expandAnimT_ = (std::min)(1.0f, expandAnimT_ + dt / kAccordionAnimSec);
            if (expandAnimT_ < 1.0f) stillRunning = true;
        }
        if (collapsingModIdx_ >= 0 && collapseAnimT_ < 1.0f) {
            collapseAnimT_ = (std::min)(1.0f, collapseAnimT_ + dt / kAccordionAnimSec);
            if (collapseAnimT_ >= 1.0f) {
                collapsingModIdx_ = -1;
            } else {
                stillRunning = true;
            }
        }
        accordionAnimating_ = stillRunning;
        any = true;
    }

    return any;
}

bool TurboView::NeedsAnimation() const noexcept {
    return HasContinuousRotation() || HasTransientAnimation();
}

} // namespace volt
