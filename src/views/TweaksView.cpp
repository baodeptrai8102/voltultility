#include "views/TweaksView.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/WinCompat.h"
#include "ui/IconRenderer.h"

namespace volt {
namespace {

constexpr float kMarginX = 22.0f;
constexpr float kSidebarWidthWide = 208.0f;
constexpr float kSidebarWidthCompact = 208.0f;
constexpr float kSidebarGap = 14.0f;
constexpr float kSidebarItemH = 29.0f;
constexpr float kSidebarItemGap = 2.0f;
constexpr float kSidebarRadius = 16.0f;

constexpr float kRightHeaderH = 34.0f;
constexpr float kToolbarH = 44.0f;
constexpr float kSubTabGap = 8.0f;
constexpr float kGridGap = 12.0f;
constexpr float kCardHeight = 102.0f;
constexpr float kCardPadX = 15.0f;
constexpr float kCardPadY = 8.0f;
constexpr float kIconBoxSize = 30.0f;
constexpr float kToggleWidth = 40.0f;
constexpr float kToggleHeight = 22.0f;
constexpr float kRiskPillHeight = 21.0f;
constexpr float kScrollbarLaneW = 12.0f;
constexpr float kScrollbarWidth = 5.0f;
constexpr float kScrollbarWidthHover = 7.0f;
constexpr float kViewportBottomMargin = 108.0f; // >= 108px clearance above 8-tab Floating Bottom Dock across ALL sub-tabs
constexpr float kGridBottomScrollPad = 44.0f;  // Generous scroll room above 24px fade mask & BottomDock
constexpr float kBottomFadeHeight = 24.0f;
constexpr float kDnsRowHeight = 56.0f;
constexpr float kDnsTableHeaderH = 36.0f;
constexpr size_t kMaxSearchLen = 64u;

constexpr std::array<std::wstring_view, 20> kSidebarLabels = {
    L"HYPERCORE",
    L"Tổng quan",
    L"Phần cứng",
    L"Mạng",
    L"Tối ưu DNS",
    L"Đo tốc độ mạng",
    L"Nâng cao",
    L"Dọn dẹp",
    L"Quét tệp trùng",
    L"Quản lý App",
    L"Khởi động",
    L"Quản lý nguồn",
    L"Hẹn giờ tắt máy",
    L"Sao lưu Driver",
    L"Đổi phím nhanh",
    L"Công cụ & BIOS",
    L"Tối ưu theo Game",
    L"Sức khỏe máy",
    L"Linh kiện",
    L"Tối ưu App & Web"
};

constexpr std::array<IconType, 20> kSidebarIcons = {
    IconType::Layers,
    IconType::Gauge,
    IconType::Cpu,
    IconType::Globe,
    IconType::Wifi,
    IconType::Gauge,
    IconType::Wrench,
    IconType::Sparkles,
    IconType::Layers,
    IconType::Apps,
    IconType::Sliders,
    IconType::Gauge,
    IconType::Clock,
    IconType::HardDrive,
    IconType::Sliders,
    IconType::Wrench,
    IconType::Apps,
    IconType::Shield,
    IconType::Cpu,
    IconType::Apps
};

struct SidebarAccordionGroupDef {
    const wchar_t* title;
    int items[5];
    int count;
};

constexpr std::array<SidebarAccordionGroupDef, 5> kSidebarAccordionGroups = {{
    {L"Tối ưu hiệu năng",   {0, 1, 2, 6, -1},   4},
    {L"Mạng & Độ trễ",      {3, 4, 5, -1, -1},  3},
    {L"Dọn dẹp & Ứng dụng", {7, 8, 9, 10, 19},  5},
    {L"Game & Tiện ích",    {16, 14, 15, 13, -1}, 4},
    {L"Nguồn & Chẩn đoán",  {11, 12, 17, 18, -1}, 4},
}};

int SidebarItemToAccordionGroup(int sidebarIdx) noexcept {
    for (int g = 0; g < static_cast<int>(kSidebarAccordionGroups.size()); ++g) {
        for (int k = 0; k < kSidebarAccordionGroups[g].count; ++k) {
            if (kSidebarAccordionGroups[g].items[k] == sidebarIdx) {
                return g;
            }
        }
    }
    return 0;
}

constexpr float kSidebarGroupHeaderH = 34.0f;
constexpr float kSidebarGroupGap = 4.0f;
constexpr float kSidebarChildItemH = 36.0f;
constexpr float kSidebarChildItemGap = 2.0f;

bool IsSecurityBypassTweakId(const std::string& id) noexcept {
    if (id.rfind("adv_sec_", 0) == 0) {
        return true;
    }
    return id == "adv_smartscreen_off" ||
           id == "adv_uac_minimal" ||
           id == "adv_credential_guard_off" ||
           id == "adv_dma_guard_off";
}

constexpr std::array<std::wstring_view, 4> kGroupLabels = {
    L"Tổng quan",
    L"Phần cứng",
    L"Mạng",
    L"Nâng cao"
};

constexpr std::array<std::wstring_view, 4> kGroupHeaderTitles = {
    L"Tổng quan tối ưu",
    L"Tối ưu phần cứng",
    L"Tối ưu hóa mạng",
    L"Tối ưu hóa nâng cao"
};

constexpr std::array<std::wstring_view, 4> kGroupHeaderSubtitles = {
    L"Làm gọn giao diện, quyền riêng tư, độ trễ và dịch vụ nền.",
    L"Khai thác hiệu năng CPU, GPU, RAM và ổ đĩa theo cấu hình máy.",
    L"Giảm độ trễ gói tin, ổn định đường truyền và tắt dịch vụ mạng thừa.",
    L"Các thiết lập chuyên sâu dành cho người dùng hiểu rõ hệ thống."
};

constexpr float kPi = 3.14159265358979323846f;

template <typename T>
void ReleaseCom(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

struct ArcSpec {
    float cx;
    float cy;
    float r;
    float startDeg;
    float sweepDeg;
};

ID2D1PathGeometry* BuildMultiArcGeo(ID2D1Factory* factory, const ArcSpec* arcs, size_t count) noexcept {
    if (!factory || !arcs || count == 0u) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    for (size_t i = 0; i < count; ++i) {
        const ArcSpec& a = arcs[i];
        const float startRad = a.startDeg * (kPi / 180.0f);
        const float endRad = (a.startDeg + a.sweepDeg) * (kPi / 180.0f);
        const D2D1_POINT_2F p0 = D2D1::Point2F(a.cx + a.r * std::cos(startRad), a.cy + a.r * std::sin(startRad));
        const D2D1_POINT_2F p1 = D2D1::Point2F(a.cx + a.r * std::cos(endRad), a.cy + a.r * std::sin(endRad));
        sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddArc(D2D1::ArcSegment(
            p1,
            D2D1::SizeF(a.r, a.r),
            0.0f,
            (a.sweepDeg >= 0.0f) ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
            (std::fabs(a.sweepDeg) >= 180.0f) ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL
        ));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
    }
    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildSingleArcGeo(ID2D1Factory* factory,
                                     float cx,
                                     float cy,
                                     float r,
                                     float startDeg,
                                     float sweepDeg) noexcept {
    const ArcSpec spec{cx, cy, r, startDeg, sweepDeg};
    return BuildMultiArcGeo(factory, &spec, 1u);
}

ID2D1PathGeometry* BuildCloudflareMainGeo(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    // Iconic Cloudflare main orange cloud body in 0..34 space
    sink->BeginFigure(D2D1::Point2F(9.2f, 23.0f), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(6.2f, 23.0f),
        D2D1::Point2F(6.0f, 17.6f),
        D2D1::Point2F(9.5f, 17.2f)
    ));
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(10.0f, 11.2f),
        D2D1::Point2F(18.6f, 10.6f),
        D2D1::Point2F(20.9f, 15.6f)
    ));
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(24.4f, 15.5f),
        D2D1::Point2F(25.0f, 23.0f),
        D2D1::Point2F(21.6f, 23.0f)
    ));
    sink->AddLine(D2D1::Point2F(9.2f, 23.0f));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildCloudflareLightGeo(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    // Golden-orange right highlight cloud lobe (authentic two-tone Cloudflare silhouette)
    sink->BeginFigure(D2D1::Point2F(21.2f, 23.0f), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(D2D1::Point2F(25.1f, 23.0f));
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(28.2f, 23.0f),
        D2D1::Point2F(28.3f, 17.6f),
        D2D1::Point2F(24.9f, 17.4f)
    ));
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(24.7f, 14.9f),
        D2D1::Point2F(21.8f, 14.5f),
        D2D1::Point2F(20.7f, 16.2f)
    ));
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(23.1f, 17.1f),
        D2D1::Point2F(23.3f, 21.6f),
        D2D1::Point2F(21.2f, 23.0f)
    ));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildCloudflareArcGeo(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    // Crisp golden-orange upper dome highlight strip
    sink->BeginFigure(D2D1::Point2F(11.8f, 15.2f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(12.9f, 13.0f),
        D2D1::Point2F(16.6f, 12.6f),
        D2D1::Point2F(18.6f, 14.3f)
    ));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildQuad9TailGeo(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    // Sweeping geometric '9' descending tail tangent to upper circle at (19.0, 13.4)
    sink->BeginFigure(D2D1::Point2F(19.0f, 13.4f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(19.1f, 19.8f),
        D2D1::Point2F(16.8f, 23.8f),
        D2D1::Point2F(12.5f, 25.4f)
    ));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildAdGuardShieldGeo(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    // Crisp heraldic shield centered in 0..34
    sink->BeginFigure(D2D1::Point2F(17.0f, 6.8f), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(20.6f, 6.8f),
        D2D1::Point2F(23.5f, 8.2f),
        D2D1::Point2F(25.4f, 9.6f)
    ));
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(25.4f, 17.4f),
        D2D1::Point2F(22.6f, 23.6f),
        D2D1::Point2F(17.0f, 27.2f)
    ));
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(11.4f, 23.6f),
        D2D1::Point2F(8.6f, 17.4f),
        D2D1::Point2F(8.6f, 9.6f)
    ));
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(10.5f, 8.2f),
        D2D1::Point2F(13.4f, 6.8f),
        D2D1::Point2F(17.0f, 6.8f)
    ));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildAdGuardCheckGeo(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    sink->BeginFigure(D2D1::Point2F(12.6f, 17.0f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(15.6f, 20.1f));
    sink->AddLine(D2D1::Point2F(21.7f, 13.6f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildControlDPointersGeo(ID2D1Factory* factory, bool vertical) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    if (vertical) {
        // North cyan arrow pointer
        sink->BeginFigure(D2D1::Point2F(17.0f, 8.6f), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1::Point2F(19.3f, 14.3f));
        sink->AddLine(D2D1::Point2F(17.0f, 15.1f));
        sink->AddLine(D2D1::Point2F(14.7f, 14.3f));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        // South cyan arrow pointer
        sink->BeginFigure(D2D1::Point2F(17.0f, 25.4f), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1::Point2F(19.3f, 19.7f));
        sink->AddLine(D2D1::Point2F(17.0f, 18.9f));
        sink->AddLine(D2D1::Point2F(14.7f, 19.7f));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    } else {
        // East white arrow pointer
        sink->BeginFigure(D2D1::Point2F(25.4f, 17.0f), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1::Point2F(19.7f, 14.7f));
        sink->AddLine(D2D1::Point2F(18.9f, 17.0f));
        sink->AddLine(D2D1::Point2F(19.7f, 19.3f));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        // West white arrow pointer
        sink->BeginFigure(D2D1::Point2F(8.6f, 17.0f), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(D2D1::Point2F(14.3f, 14.7f));
        sink->AddLine(D2D1::Point2F(15.1f, 17.0f));
        sink->AddLine(D2D1::Point2F(14.3f, 19.3f));
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    }
    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildVnptMeridianGeo(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    // Left meridian curve inside globe (r=7.6 at 17,17)
    sink->BeginFigure(D2D1::Point2F(17.0f, 9.4f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(12.8f, 13.0f),
        D2D1::Point2F(12.8f, 21.0f),
        D2D1::Point2F(17.0f, 24.6f)
    ));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    // Right meridian curve
    sink->BeginFigure(D2D1::Point2F(17.0f, 9.4f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(21.2f, 13.0f),
        D2D1::Point2F(21.2f, 21.0f),
        D2D1::Point2F(17.0f, 24.6f)
    ));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    // Upper latitude arc
    sink->BeginFigure(D2D1::Point2F(10.3f, 14.3f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(14.2f, 12.7f),
        D2D1::Point2F(19.8f, 12.7f),
        D2D1::Point2F(23.7f, 14.3f)
    ));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildVnptOrbitGeo(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    // Tilted sky-blue elliptical orbit ribbon sweeping dynamically across the globe
    sink->BeginFigure(D2D1::Point2F(8.1f, 16.6f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(6.2f, 19.6f),
        D2D1::Point2F(6.6f, 21.5f),
        D2D1::Point2F(9.6f, 21.6f)
    ));
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(15.2f, 21.7f),
        D2D1::Point2F(23.5f, 17.8f),
        D2D1::Point2F(27.2f, 12.6f)
    ));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildParallelogramGeo(ID2D1Factory* factory,
                                         float bottomLeftX,
                                         float width,
                                         float topY,
                                         float bottomY,
                                         float slantDx) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    sink->BeginFigure(D2D1::Point2F(bottomLeftX + slantDx, topY), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(D2D1::Point2F(bottomLeftX + slantDx + width, topY));
    sink->AddLine(D2D1::Point2F(bottomLeftX + width, bottomY));
    sink->AddLine(D2D1::Point2F(bottomLeftX, bottomY));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildCustomDnsGlobeGeo(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    // Stylized meridian & equator arcs inside custom DNS globe centered at (15.5, 17.8), r=7.2
    sink->BeginFigure(D2D1::Point2F(15.5f, 10.6f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(11.8f, 13.8f),
        D2D1::Point2F(11.8f, 21.8f),
        D2D1::Point2F(15.5f, 25.0f)
    ));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    sink->BeginFigure(D2D1::Point2F(15.5f, 10.6f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddBezier(D2D1::BezierSegment(
        D2D1::Point2F(19.2f, 13.8f),
        D2D1::Point2F(19.2f, 21.8f),
        D2D1::Point2F(15.5f, 25.0f)
    ));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    sink->BeginFigure(D2D1::Point2F(8.6f, 17.8f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(22.4f, 17.8f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildCustomDnsPlusGeo(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    // Crisp '+' node glyph at upper-right (24.5, 10.4)
    sink->BeginFigure(D2D1::Point2F(24.5f, 7.6f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(24.5f, 13.2f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    sink->BeginFigure(D2D1::Point2F(21.7f, 10.4f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(27.3f, 10.4f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildSidebarHyperCoreGeo(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    // Multi-layer geometric Hexagon + nested Diamond Core centered at (0, 0), ZERO lightning!
    constexpr float rHex = 6.7f;
    for (int k = 0; k < 6; ++k) {
        const float rad = (-90.0f + static_cast<float>(k) * 60.0f) * (kPi / 180.0f);
        const D2D1_POINT_2F pt = D2D1::Point2F(rHex * std::cos(rad), rHex * std::sin(rad));
        if (k == 0) {
            sink->BeginFigure(pt, D2D1_FIGURE_BEGIN_HOLLOW);
        } else {
            sink->AddLine(pt);
        }
    }
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);

    constexpr float rDia = 3.25f;
    sink->BeginFigure(D2D1::Point2F(0.0f, -rDia), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(rDia, 0.0f));
    sink->AddLine(D2D1::Point2F(0.0f, rDia));
    sink->AddLine(D2D1::Point2F(-rDia, 0.0f));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

ID2D1PathGeometry* BuildSidebarSpeedoGeo(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    // Crisp 240-deg supercar tachometer arc + 3 ticks + angled needle centered at (0, 0)
    constexpr float rArc = 6.4f;
    const float a0 = 150.0f * (kPi / 180.0f);
    const float a1 = 390.0f * (kPi / 180.0f);
    sink->BeginFigure(D2D1::Point2F(rArc * std::cos(a0), rArc * std::sin(a0)), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(
        D2D1::Point2F(rArc * std::cos(a1), rArc * std::sin(a1)),
        D2D1::SizeF(rArc, rArc),
        0.0f,
        D2D1_SWEEP_DIRECTION_CLOCKWISE,
        D2D1_ARC_SIZE_LARGE
    ));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    // 3 mini calibration ticks (left, top, right)
    static constexpr float kTickDegs[3] = {180.0f, 270.0f, 360.0f};
    for (float deg : kTickDegs) {
        const float rad = deg * (kPi / 180.0f);
        sink->BeginFigure(D2D1::Point2F(4.6f * std::cos(rad), 4.6f * std::sin(rad)), D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddLine(D2D1::Point2F(6.1f * std::cos(rad), 6.1f * std::sin(rad)));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
    }

    // Crisp angled speedometer needle from hub (0, 1.0) to upper-right (3.8, -3.1)
    sink->BeginFigure(D2D1::Point2F(0.0f, 1.0f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(3.8f, -3.1f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

std::wstring TrimWhitespaceSimple(const std::wstring& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) {
        ++a;
    }
    size_t b = s.size();
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) {
        --b;
    }
    return s.substr(a, b - a);
}

ID2D1LinearGradientBrush* CreateLocalVerticalBrush(ID2D1RenderTarget* rt,
                                                   float y0,
                                                   float y1,
                                                   const D2D1_COLOR_F& topCol,
                                                   const D2D1_COLOR_F& botCol) noexcept {
    if (!rt) {
        return nullptr;
    }
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, topCol},
        {1.0f, botCol}
    };
    ID2D1GradientStopCollection* stopCol = nullptr;
    if (FAILED(rt->CreateGradientStopCollection(stops, 2, &stopCol)) || !stopCol) {
        return nullptr;
    }
    ID2D1LinearGradientBrush* br = nullptr;
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(17.0f, y0),
        D2D1::Point2F(17.0f, y1)
    );
    const HRESULT hr = rt->CreateLinearGradientBrush(props, stopCol, &br);
    stopCol->Release();
    return SUCCEEDED(hr) ? br : nullptr;
}

struct SubTabInfo {
    TweakSubGroup subGroup;
    std::wstring_view label;
    float estWidth;
};

constexpr std::array<SubTabInfo, 5> kOverviewSubTabs = {{
    {TweakSubGroup::Core,     L"Cốt lõi",         82.0f},
    {TweakSubGroup::Privacy,  L"Quyền riêng tư",  118.0f},
    {TweakSubGroup::Apps,     L"Ứng dụng",        90.0f},
    {TweakSubGroup::Latency,  L"Độ trễ",          78.0f},
    {TweakSubGroup::Services, L"Dịch vụ",         82.0f}
}};

constexpr std::array<SubTabInfo, 4> kHardwareSubTabs = {{
    {TweakSubGroup::Cpu,  L"CPU",    68.0f},
    {TweakSubGroup::Gpu,  L"GPU",    68.0f},
    {TweakSubGroup::Ram,  L"RAM",    68.0f},
    {TweakSubGroup::Disk, L"Ổ đĩa",  76.0f}
}};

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

float EaseOutCubic(float t) noexcept {
    const float u = 1.0f - (std::clamp)(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

std::wstring ToLowerVi(std::wstring s) {
    if (!s.empty()) {
        ::CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
    }
    return s;
}

std::wstring CompactAdaptivePill(const std::wstring& raw) {
    constexpr std::wstring_view kPrefix = L"Tự thích ứng: ";
    if (raw.size() > kPrefix.size() && raw.compare(0, kPrefix.size(), kPrefix) == 0) {
        return raw.substr(kPrefix.size());
    }
    return raw;
}

float MeasureBadgeWidth(const UiResources& ui, std::wstring_view text, float minW = 46.0f) noexcept {
    const float w = draw::MeasureTextWidth(ui, text, ui.fontBadge, 320.0f);
    if (w <= 0.0f) {
        return (std::max)(minW, static_cast<float>(text.size()) * 6.4f + 16.0f);
    }
    return (std::max)(minW, w + 16.0f);
}

void DrawCloseGlyph(const UiResources& ui, float cx, float cy, const D2D1_COLOR_F& color) noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, color);
    if (col.a <= 0.001f) {
        return;
    }
    ui.brush->SetColor(col);
    ui.rt->DrawLine(D2D1::Point2F(cx - 3.2f, cy - 3.2f), D2D1::Point2F(cx + 3.2f, cy + 3.2f), ui.brush, 1.4f);
    ui.rt->DrawLine(D2D1::Point2F(cx + 3.2f, cy - 3.2f), D2D1::Point2F(cx - 3.2f, cy + 3.2f), ui.brush, 1.4f);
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

void ReleaseLinearBrush(ID2D1LinearGradientBrush*& br) noexcept {
    if (br) {
        br->Release();
        br = nullptr;
    }
}

void FillRoundRectCached(const UiResources& ui,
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

void DrawSleekToggle(const UiResources& ui,
                     const D2D1_RECT_F& rect,
                     float animPos,
                     bool hovered,
                     bool enabled,
                     ID2D1LinearGradientBrush* brOn,
                     ID2D1LinearGradientBrush* brOnHover) noexcept {
    if (!ui.rt || !ui.brush || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }
    const float p = (std::clamp)(animPos, 0.0f, 1.0f);
    const float h = rect.bottom - rect.top;
    const float radius = h * 0.5f;

    // Base OFF track + smooth cached ON gradient overlay (ZERO per-frame brush creation!)
    draw::FillRoundRect(ui, rect, radius, Theme::TOGGLE_OFF_BG);
    if (p > 0.02f) {
        ID2D1LinearGradientBrush* onBrush = (enabled && hovered && brOnHover) ? brOnHover : brOn;
        const float onOpacity = p * (enabled ? 1.0f : 0.48f);
        FillRoundRectCached(ui, onBrush, rect, radius, Theme::TOGGLE_ON_TOP, onOpacity);
    }

    if (p < 0.90f) {
        const D2D1_COLOR_F bd = (hovered && enabled) ? Theme::BORDER_ACTIVE : Theme::TOGGLE_OFF_BORDER;
        draw::DrawRoundRect(ui, rect, radius, Theme::WithAlpha(bd, 1.0f - p), 1.0f);
    }

    // Tactile 16px circular #FFFFFF thumb with subtle inner highlight ring (40x22 track)
    const float thumbRadius = (std::max)(2.0f, (h - 6.0f) * 0.5f);
    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float leftCx = rect.left + radius;
    const float rightCx = rect.right - radius;
    const float cx = leftCx + (rightCx - leftCx) * p;

    const D2D1_COLOR_F thumbColor = enabled
        ? Theme::TEXT_ON_ACCENT
        : Theme::WithAlpha(Theme::TEXT_ON_ACCENT, 0.85f);
    draw::FillCircle(ui, cx, cy, thumbRadius, thumbColor);

    const D2D1_COLOR_F ringCol = (p > 0.5f)
        ? Theme::WithAlpha(Theme::SIDEBAR_ACTIVE_DOT, 0.28f)
        : Theme::WithAlpha(Theme::TOGGLE_OFF_BORDER, 0.85f);
    const D2D1_COLOR_F finalRing = draw::ApplyContentAlpha(ui, ringCol);
    if (finalRing.a > 0.001f) {
        ui.brush->SetColor(finalRing);
        ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), thumbRadius - 0.5f, thumbRadius - 0.5f), ui.brush, 1.0f);
    }
}

} // namespace

TweaksView::TweaksView()
    : sidebarStatusText_(L"Chưa bật tối ưu hóa"),
      dnsProviders_(DnsOptimizer::GetAllProviders()) {
    appManagerSubView_.SetIconCache(&iconCache_);
    startupSubView_.SetIconCache(&iconCache_);
}

TweaksView::~TweaksView() {
    iconCache_.ClearBitmaps();
    InvalidateCardLayoutCache();
    ReleaseCachedBrushes();
}

void TweaksView::ClearIconBitmaps() noexcept {
    appManagerSubView_.ClearIconBitmaps();
    startupSubView_.ClearIconBitmaps();
    iconCache_.ClearBitmaps();
}

void TweaksView::SetData(std::vector<TweakViewItem> items,
                         const std::wstring& adaptiveSummary,
                         int activeCount,
                         int totalCount,
                         std::array<int, 4> groupActive,
                         std::array<int, 4> groupTotal) {
    items_ = std::move(items);
    adaptiveSummary_ = adaptiveSummary;
    adaptivePillText_ = CompactAdaptivePill(adaptiveSummary_);
    if (!items_.empty()) {
        int exactActive = 0;
        std::array<int, kGroupCount> exactGroupActive{0, 0, 0, 0};
        std::array<int, kGroupCount> exactGroupTotal{0, 0, 0, 0};
        for (const auto& item : items_) {
            const int gIdx = static_cast<int>(item.mainGroup);
            if (gIdx >= 0 && gIdx < kGroupCount) {
                ++exactGroupTotal[static_cast<size_t>(gIdx)];
                if (item.active) {
                    ++exactGroupActive[static_cast<size_t>(gIdx)];
                }
            }
            if (item.active) {
                ++exactActive;
            }
        }
        activeCount_ = exactActive;
        totalCount_ = static_cast<int>(items_.size());
        groupActive_ = exactGroupActive;
        groupTotal_ = exactGroupTotal;
    } else {
        activeCount_ = activeCount;
        totalCount_ = totalCount;
        groupActive_ = groupActive;
        groupTotal_ = groupTotal;
    }
    sidebarStatusText_ = (activeCount_ > 0)
        ? (L"Đã tối ưu " + std::to_wstring(activeCount_) + L" mục")
        : L"Chưa bật tối ưu hóa";

    lowerTitles_.clear();
    lowerDescs_.clear();
    lowerTitles_.reserve(items_.size());
    lowerDescs_.reserve(items_.size());

    for (const auto& item : items_) {
        lowerTitles_.push_back(ToLowerVi(item.title));
        lowerDescs_.push_back(ToLowerVi(item.description));

        const float target = item.active ? 1.0f : 0.0f;
        auto it = toggleAnims_.find(item.id);
        if (it == toggleAnims_.end()) {
            ToggleAnimState st{};
            st.pos = target;
            st.startPos = target;
            st.targetPos = target;
            st.elapsed = kToggleAnimSec;
            st.animating = false;
            toggleAnims_.emplace(item.id, st);
        } else if (std::fabs(it->second.targetPos - target) > 0.01f) {
            it->second.startPos = it->second.pos;
            it->second.targetPos = target;
            it->second.elapsed = 0.0f;
            it->second.animating = true;
        }
    }

    RecomputeNewCounts();
    RebuildFilter();
}

void TweaksView::SetPendingTweaks(const std::unordered_set<std::string>& pendingIds,
                                  bool bulkBusy,
                                  const std::wstring& bulkStatusText) {
    pendingIds_ = pendingIds;
    busy_ = bulkBusy;
    busyText_ = bulkStatusText;

    if (busy_) {
        pressed_ = {};
        confirmModal_.open = false;
    } else if (confirmModal_.open) {
        if (confirmModal_.isRevertGroup && !pendingIds_.empty()) {
            confirmModal_.open = false;
        } else if (!confirmModal_.isRevertGroup && IsTweakPending(confirmModal_.tweakId)) {
            confirmModal_.open = false;
        }
    }
}

void TweaksView::SetBusy(bool busy, const std::wstring& statusText) {
    busy_ = busy;
    busyText_ = statusText;
    if (busy_) {
        pressed_ = {};
        confirmModal_.open = false;
    }
}

void TweaksView::SetOnToggleTweak(std::function<void(const std::string& id, bool targetEnable)> cb) {
    onToggleTweak_ = std::move(cb);
}

void TweaksView::SetOnToggleTweakWithVss(
    std::function<void(const std::string& id, bool targetEnable, bool createQuickVss)> cb) {
    onToggleTweakWithVss_ = std::move(cb);
}

void TweaksView::SetOnApplySafeProfile(std::function<void()> cb) {
    // Removed in Phase 24 (no-op compat setter)
    (void)cb;
}

void TweaksView::SetOnRevertGroup(std::function<void(TweakMainGroup group)> cb) {
    onRevertGroup_ = std::move(cb);
}

void TweaksView::SetDnsState(const ActiveNetAdapterInfo& adapter, std::vector<DnsServerEntry> providers) {
    dnsAdapter_ = adapter;
    if (!providers.empty()) {
        dnsProviders_ = std::move(providers);
    } else if (dnsProviders_.empty()) {
        dnsProviders_ = DnsOptimizer::GetAllProviders();
    }
    // Synchronize active DNS highlight cleanly against current adapter state
    for (auto& entry : dnsProviders_) {
        entry.isActive = dnsAdapter_.hasAdapter && !dnsAdapter_.isDhcp &&
            !dnsAdapter_.primaryDns.empty() && (entry.primaryIp == dnsAdapter_.primaryDns);
    }
}

void TweaksView::SetDnsBusy(bool benchmarking, const std::string& applyingId) {
    dnsBenchmarking_ = benchmarking;
    dnsApplyingId_ = applyingId;
    if (IsDnsActionBusy()) {
        if (pressed_.kind == HitKind::DnsAddCustomBtn ||
            pressed_.kind == HitKind::DnsBenchmarkBtn ||
            pressed_.kind == HitKind::DnsResetDhcpBtn ||
            pressed_.kind == HitKind::DnsRowApplyBtn ||
            pressed_.kind == HitKind::DnsRowDeleteBtn) {
            pressed_ = {};
        }
    }
}

void TweaksView::SetOnDnsBenchmark(std::function<void()> cb) {
    onDnsBenchmark_ = std::move(cb);
}

void TweaksView::SetOnDnsApply(std::function<void(const DnsServerEntry&)> cb) {
    onDnsApply_ = std::move(cb);
}

void TweaksView::SetOnDnsResetDhcp(std::function<void()> cb) {
    onDnsResetDhcp_ = std::move(cb);
}

void TweaksView::SetOnDnsSectionOpened(std::function<void()> cb) {
    onDnsSectionOpened_ = std::move(cb);
}

void TweaksView::SetOnDnsAddCustom(
    std::function<void(const std::wstring& name,
                       const std::wstring& primaryIp,
                       const std::wstring& secondaryIp,
                       bool applyNow)> cb) {
    onDnsAddCustom_ = std::move(cb);
}

void TweaksView::SetOnDnsRemoveCustom(std::function<void(const std::string& id)> cb) {
    onDnsRemoveCustom_ = std::move(cb);
}

void TweaksView::SetWarnRestorePointBeforeRisky(bool enable) noexcept {
    warnRestorePointBeforeRisky_ = enable;
}

void TweaksView::SetHardwareProfileBadge(const std::wstring& badge, bool netLocked) {
    hwProfileBadge_ = badge;
    hwNetDriverLocked_ = netLocked;
    if (!netLocked) {
        hwMachineProfile_ = HyperCoreMachineProfile::DesktopLan;
    } else if (badge.find(L"Desktop") != std::wstring::npos || badge.find(L"PC Wi-Fi") != std::wstring::npos) {
        hwMachineProfile_ = HyperCoreMachineProfile::DesktopWifi;
    } else {
        hwMachineProfile_ = HyperCoreMachineProfile::Laptop;
    }
}

void TweaksView::SetHardwareProfile(const HardwareProfile& profile) {
    hwMachineProfile_ = profile.profile;
    hwNetDriverLocked_ = profile.isWifiDriverLocked();
    hwProfileBadge_ = HardwareProfileDetector::ProfileDisplayBadge(profile.profile);
}

void TweaksView::SetOnLockedTweakClicked(std::function<void(const std::wstring& reason)> cb) {
    onLockedTweakClicked_ = std::move(cb);
}

void TweaksView::SetDeepKernelStatus(const DeepKernelStatus& status) {
    hwMachineProfile_ = status.machineProfile;
    hwNetDriverLocked_ = status.wifiDriverLocked;
    hwProfileBadge_ = !status.hardwareBadge.empty()
        ? status.hardwareBadge
        : HardwareProfileDetector::ProfileDisplayBadge(status.machineProfile);
    hyperCoreSubView_.SetStatus(status);
}

void TweaksView::SetDeepKernelBusy(bool busy, const std::wstring& statusText) {
    hyperCoreSubView_.SetBusy(busy, statusText);
}

void TweaksView::SetHyperCoreCallbacks(HyperCoreSubViewCallbacks cb) {
    auto userLockedCb = std::move(cb.onLockedNotice);
    cb.onLockedNotice = [this, userLockedCb = std::move(userLockedCb)](const std::wstring& reason) {
        if (userLockedCb) {
            userLockedCb(reason);
        } else if (onLockedTweakClicked_) {
            onLockedTweakClicked_(reason);
        }
    };
    hyperCoreSubView_.SetCallbacks(std::move(cb));
}

void TweaksView::SetProToolsCallbacks(ProToolsSubViewCallbacks cb) {
    proToolsSubView_.SetCallbacks(std::move(cb));
}

void TweaksView::SetGameConfigCallbacks(GameConfigSubViewCallbacks cb) {
    gameConfigSubView_.SetCallbacks(std::move(cb));
}

void TweaksView::SetHealthCheckCallbacks(HealthCheckSubViewCallbacks cb) {
    healthCheckSubView_.SetCallbacks(std::move(cb));
}

void TweaksView::SetInventoryCallbacks(InventorySubViewCallbacks cb) {
    inventorySubView_.SetCallbacks(std::move(cb));
}

void TweaksView::SetShutdownCallbacks(ShutdownSubViewCallbacks cb) {
    shutdownSubView_.SetCallbacks(std::move(cb));
}

void TweaksView::SetShutdownScheduleActive(bool active) noexcept {
    shutdownScheduleActive_ = active;
}

bool TweaksView::IsInventoryFullscreenOverlayActive() const noexcept {
    return activeSidebarIdx_ == kSidebarInventoryIndex &&
           inventorySubView_.IsFullscreenOverlayActive();
}

void TweaksView::CloseInventoryFullscreenOverlay() noexcept {
    inventorySubView_.CloseFullscreenOverlay();
}

void TweaksView::RenderInventoryFullscreenOverlay(const UiResources& ui, const D2D1_RECT_F& fullBounds) const {
    if (IsInventoryFullscreenOverlayActive()) {
        inventorySubView_.RenderFullscreenOverlay(ui, fullBounds);
    }
}

void TweaksView::SetRamChannelBadge(const std::wstring& badge) {
    ramChannelBadge_ = badge;
}

void TweaksView::SetProcessBreakdown(const ProcessBreakdownSnapshot& snap) {
    processBreakdown_ = snap;
    hasProcessBreakdown_ = true;
}

void TweaksView::SetOnRefreshProcessBreakdown(std::function<void()> cb) {
    onRefreshProcessBreakdown_ = std::move(cb);
}

void TweaksView::SetExpertMode(bool enabled) noexcept {
    if (expertMode_ == enabled) {
        return;
    }
    expertMode_ = enabled;
    scroll_.ResetToTop();
    RecomputeNewCounts();
    RebuildFilter();
}

std::string TweaksView::ComputeSafetyNoticeFingerprint() const {
    return "corp=" + std::string(corporateManagedBanner_ ? "1" : "0") +
           ";risky=" + std::to_string(legacyRiskyCount_);
}

bool TweaksView::IsSafetyNoticeDismissed() const noexcept {
    if (!corporateManagedBanner_ && legacyRiskyCount_ <= 0) {
        return true;
    }
    if (!dismissedSafetyLoaded_) {
        dismissedSafetyLoaded_ = true;
        std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
        if (!cfgDir.empty() && cfgDir.back() != L'\\' && cfgDir.back() != L'/') {
            cfgDir.push_back(L'\\');
        }
        if (const auto opt = ReadUtf8FileSafe(cfgDir + L"banner_dismissed.txt"); opt.has_value()) {
            std::string v = *opt;
            while (!v.empty() && (v.back() == '\r' || v.back() == '\n' || v.back() == ' ')) {
                v.pop_back();
            }
            dismissedSafetyFingerprint_ = std::move(v);
        }
    }
    return !dismissedSafetyFingerprint_.empty() &&
           dismissedSafetyFingerprint_ == ComputeSafetyNoticeFingerprint();
}

void TweaksView::DismissSafetyNotice() {
    dismissedSafetyFingerprint_ = ComputeSafetyNoticeFingerprint();
    dismissedSafetyLoaded_ = true;
    std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
    if (!cfgDir.empty() && cfgDir.back() != L'\\' && cfgDir.back() != L'/') {
        cfgDir.push_back(L'\\');
    }
    (void)AtomicWriteUtf8File(cfgDir + L"banner_dismissed.txt", dismissedSafetyFingerprint_);
}

void TweaksView::SetCorporateManagedBanner(bool managed) noexcept {
    corporateManagedBanner_ = managed;
}

void TweaksView::SetLegacyRiskyNotice(int count) noexcept {
    legacyRiskyCount_ = (count > 0) ? count : 0;
}

void TweaksView::SetOnReviewLegacyRisky(std::function<void()> cb) {
    onReviewLegacyRisky_ = std::move(cb);
}

void TweaksView::SetNewBadgeState(std::unordered_set<std::string> newIds,
                                  bool showWhatsNewBanner,
                                  int totalNewCount,
                                  const std::wstring& bannerTitle,
                                  const std::wstring& bannerDetail) {
    newItemIds_ = std::move(newIds);
    showWhatsNewBanner_ = showWhatsNewBanner;
    totalNewCount_ = (totalNewCount > 0) ? totalNewCount : 0;
    whatsNewBannerTitle_ = bannerTitle;
    whatsNewBannerDetail_ = bannerDetail;
    healthCheckSubView_.SetShowNewBadge(newItemIds_.find("page_health_check") != newItemIds_.end());
    inventorySubView_.SetShowNewBadge(newItemIds_.find("page_hardware_inventory") != newItemIds_.end());
    RecomputeNewCounts();
    if (visibleNewTweakCount_ == 0) {
        newOnlyFilter_ = false;
    }
    RebuildFilter();
}

void TweaksView::SetOnMarkItemSeen(std::function<void(const std::string&)> cb) {
    onMarkItemSeen_ = std::move(cb);
}

void TweaksView::SetOnMarkAllNewSeen(std::function<void()> cb) {
    onMarkAllNewSeen_ = std::move(cb);
}

void TweaksView::SetOnDismissWhatsNewBanner(std::function<void()> cb) {
    onDismissWhatsNewBanner_ = std::move(cb);
}

bool TweaksView::IsItemNewQualifying(const TweakViewItem& item) const noexcept {
    if (!item.applicable) {
        return false;
    }
    if (item.expertOnly && !expertMode_) {
        return false;
    }
    return newItemIds_.find(item.id) != newItemIds_.end();
}

void TweaksView::RecomputeNewCounts() noexcept {
    groupNewCounts_ = {0, 0, 0, 0};
    visibleNewTweakCount_ = 0;
    for (const auto& item : items_) {
        if (!IsItemNewQualifying(item)) {
            continue;
        }
        const int gIdx = static_cast<int>(item.mainGroup);
        if (gIdx >= 0 && gIdx < kGroupCount) {
            ++groupNewCounts_[static_cast<size_t>(gIdx)];
        }
        ++visibleNewTweakCount_;
    }
    if (visibleNewTweakCount_ == 0) {
        newOnlyFilter_ = false;
    }
}

void TweaksView::MarkLocalItemSeen(const std::string& id) {
    if (id.empty()) {
        return;
    }
    if (newItemIds_.erase(id) > 0u) {
        if (totalNewCount_ > 0) {
            --totalNewCount_;
        }
        const bool wasNewOnly = newOnlyFilter_;
        RecomputeNewCounts();
        if (wasNewOnly) {
            RebuildFilter();
        } else {
            InvalidateCardLayoutCache();
        }
        if (onMarkItemSeen_) {
            onMarkItemSeen_(id);
        }
    }
}

void TweaksView::SetOnRestartWifiAdapter(std::function<void()> cb) {
    onRestartWifiAdapter_ = std::move(cb);
}

bool TweaksView::IsServicesSubTabActive() const noexcept {
    return !IsSubViewSectionActive() &&
           !IsDnsSectionActive() &&
           activeGroup_ == TweakMainGroup::Overview &&
           overviewSubIdx_ == 4;
}

void TweaksView::SetOnSectionChanged(std::function<void(int sidebarIdx)> cb) {
    onSectionChanged_ = std::move(cb);
}

bool TweaksView::IsActiveSubViewModalOrPopupOpen() const noexcept {
    if (activeSidebarIdx_ == kSidebarHyperCoreIndex) {
        return hyperCoreSubView_.HasOpenDropdown();
    }
    if (activeSidebarIdx_ == kSidebarAppsIndex) {
        return appManagerSubView_.IsModalOpen();
    }
    if (activeSidebarIdx_ == kSidebarStartupIndex) {
        return startupSubView_.IsModalOpen();
    }
    if (activeSidebarIdx_ == kSidebarPowerIndex) {
        return powerSubView_.IsPopupOpen();
    }
    if (activeSidebarIdx_ == kSidebarShutdownIndex) {
        return shutdownSubView_.IsPopupOpen();
    }
    if (activeSidebarIdx_ == kSidebarProToolsIndex) {
        return proToolsSubView_.IsModalOpen();
    }
    if (activeSidebarIdx_ == kSidebarGameConfigIndex) {
        return gameConfigSubView_.IsModalOpen();
    }
    if (activeSidebarIdx_ == kSidebarInventoryIndex) {
        return inventorySubView_.IsFullscreenOverlayActive();
    }
    return false;
}

bool TweaksView::IsModalOrPopupOpen() const noexcept {
    return confirmModal_.open || customDnsModalOpen_ || IsActiveSubViewModalOrPopupOpen();
}

void TweaksView::DeactivateSubView(int sidebarIdx) {
    switch (sidebarIdx) {
    case kSidebarHyperCoreIndex:
        hyperCoreSubView_.OnDeactivate();
        break;
    case kSidebarSpeedTestIndex:
        speedTestSubView_.OnDeactivate();
        break;
    case kSidebarCleanerIndex:
        cleanerSubView_.OnDeactivate();
        break;
    case kSidebarDuplicateFinderIndex:
        duplicateFinderSubView_.OnDeactivate();
        break;
    case kSidebarDriverBackupIndex:
        driverBackupSubView_.OnDeactivate();
        break;
    case kSidebarKeyRemapIndex:
        keyRemapSubView_.OnDeactivate();
        break;
    case kSidebarAppsIndex:
        appManagerSubView_.OnDeactivate();
        break;
    case kSidebarStartupIndex:
        startupSubView_.OnDeactivate();
        break;
    case kSidebarPowerIndex:
        powerSubView_.OnDeactivate();
        break;
    case kSidebarShutdownIndex:
        shutdownSubView_.OnDeactivate();
        break;
    case kSidebarProToolsIndex:
        proToolsSubView_.OnDeactivate();
        break;
    case kSidebarGameConfigIndex:
        gameConfigSubView_.OnDeactivate();
        break;
    case kSidebarHealthIndex:
        healthCheckSubView_.OnDeactivate();
        break;
    case kSidebarInventoryIndex:
        inventorySubView_.OnDeactivate();
        break;
    case kSidebarAppOptimizerIndex:
        appOptimizerSubView_.OnDeactivate();
        break;
    default:
        break;
    }
}

void TweaksView::SelectSidebarSection(int sidebarIdx) {
    const int nextIdx = (std::clamp)(sidebarIdx, 0, kSidebarCount - 1);
    if (nextIdx == activeSidebarIdx_) {
        return;
    }
    const int prevIdx = activeSidebarIdx_;
    if (IsSubViewIndex(prevIdx)) {
        DeactivateSubView(prevIdx);
    }

    activeSidebarIdx_ = nextIdx;
    newOnlyFilter_ = false;
    searchFocused_ = false;
    confirmModal_.open = false;
    customDnsModalOpen_ = false;
    draggingScrollbar_ = false;
    pressed_ = {};
    scroll_.ResetToTop();
    subTabInitialized_ = false;
    subTabAnimating_ = false;

    // Auto-expand the accordion group containing the selected section
    const int targetGroup = SidebarItemToAccordionGroup(nextIdx);
    if (targetGroup >= 0 && targetGroup < kSidebarGroupCount && !sidebarGroupExpanded_[targetGroup]) {
        sidebarGroupExpanded_[targetGroup] = true;
        if (hasLastBounds_) {
            sidebarGroupAnimStart_[targetGroup] = sidebarGroupProgress_[targetGroup];
            sidebarGroupAnimElapsed_[targetGroup] = 0.0f;
            sidebarGroupAnimating_[targetGroup] = true;
        } else {
            sidebarGroupProgress_[targetGroup] = 1.0f;
            sidebarGroupAnimStart_[targetGroup] = 1.0f;
            sidebarGroupAnimElapsed_[targetGroup] = kSidebarGroupAnimSec;
            sidebarGroupAnimating_[targetGroup] = false;
        }
    }

    if (hasLastBounds_) {
        const LayoutMetrics m = ComputeLayout(lastBounds_);
        StartSidebarAnimation(m, nextIdx);
    } else {
        sidebarPillInitialized_ = false;
        sidebarAnimating_ = false;
    }

    if (nextIdx == kSidebarDnsIndex) {
        if (onDnsSectionOpened_) {
            onDnsSectionOpened_();
        }
    } else if (nextIdx == kSidebarAppOptimizerIndex) {
        appOptimizerSubView_.OnActivate();
    } else {
        const int gIdx = SidebarIndexToGroupIndex(nextIdx);
        if (gIdx >= 0 && gIdx < kGroupCount) {
            activeGroup_ = static_cast<TweakMainGroup>(gIdx);
            RebuildFilter();
            if (hasLastBounds_) {
                const LayoutMetrics nextM = ComputeLayout(lastBounds_);
                SnapSubTabUnderline(nextM);
            }
        }
    }

    if (onSectionChanged_) {
        onSectionChanged_(nextIdx);
    }
}

bool TweaksView::IsTweakPending(const std::string& id) const noexcept {
    return pendingIds_.find(id) != pendingIds_.end();
}

bool TweaksView::AreBulkButtonsDisabled() const noexcept {
    return busy_ || !pendingIds_.empty();
}

bool TweaksView::IsDnsActionBusy() const noexcept {
    return dnsBenchmarking_ || !dnsApplyingId_.empty();
}

bool TweaksView::IsWifiAdvOptActive() const noexcept {
    for (const auto& item : items_) {
        if (item.id == "net_wifi_adv_opt") {
            return item.active;
        }
    }
    return false;
}

int TweaksView::SidebarIndexToGroupIndex(int sidebarIdx) noexcept {
    switch (sidebarIdx) {
        case kSidebarOverviewIndex: return 0; // Overview
        case kSidebarHardwareIndex: return 1; // Hardware
        case kSidebarNetworkIndex:  return 2; // Network
        case kSidebarAdvancedIndex: return 3; // Advanced
        default:                    return -1; // SubViews & DNS
    }
}

int TweaksView::GetActiveSubTabIndex() const noexcept {
    if (activeGroup_ == TweakMainGroup::Overview) {
        return (std::clamp)(overviewSubIdx_, 0, static_cast<int>(kOverviewSubTabs.size()) - 1);
    }
    if (activeGroup_ == TweakMainGroup::Hardware) {
        return (std::clamp)(hardwareSubIdx_, 0, static_cast<int>(kHardwareSubTabs.size()) - 1);
    }
    return 0;
}

void TweaksView::SetActiveSubTabIndex(int idx) noexcept {
    if (activeGroup_ == TweakMainGroup::Overview) {
        overviewSubIdx_ = (std::clamp)(idx, 0, static_cast<int>(kOverviewSubTabs.size()) - 1);
    } else if (activeGroup_ == TweakMainGroup::Hardware) {
        hardwareSubIdx_ = (std::clamp)(idx, 0, static_cast<int>(kHardwareSubTabs.size()) - 1);
    }
}

TweakSubGroup TweaksView::GetActiveSubGroup() const noexcept {
    if (activeGroup_ == TweakMainGroup::Overview) {
        return kOverviewSubTabs[GetActiveSubTabIndex()].subGroup;
    }
    if (activeGroup_ == TweakMainGroup::Hardware) {
        return kHardwareSubTabs[GetActiveSubTabIndex()].subGroup;
    }
    return TweakSubGroup::None;
}

void TweaksView::RebuildFilter() {
    filteredIndices_.clear();
    filteredIndices_.reserve(items_.size());

    const std::wstring qLower = ToLowerVi(searchQuery_);
    const bool hasQuery = !qLower.empty();
    const bool filterNewOnly = newOnlyFilter_ && (visibleNewTweakCount_ > 0);
    const bool filterBySubGroup =
        !hasQuery && !filterNewOnly &&
        (activeGroup_ == TweakMainGroup::Overview || activeGroup_ == TweakMainGroup::Hardware);
    const TweakSubGroup targetSub = GetActiveSubGroup();

    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].expertOnly && !expertMode_) {
            continue;
        }
        if (filterNewOnly) {
            if (!IsItemNewQualifying(items_[i])) {
                continue;
            }
        } else {
            if (items_[i].mainGroup != activeGroup_) {
                continue;
            }
            if (filterBySubGroup && items_[i].subGroup != targetSub) {
                continue;
            }
        }
        if (hasQuery) {
            const bool matchTitle = lowerTitles_[i].find(qLower) != std::wstring::npos;
            const bool matchDesc = lowerDescs_[i].find(qLower) != std::wstring::npos;
            if (!matchTitle && !matchDesc) {
                continue;
            }
        }
        filteredIndices_.push_back(i);
    }
    InvalidateCardLayoutCache();
}

void TweaksView::InvalidateCardLayoutCache() noexcept {
    cardLayoutCache_.clear();
    cachedLayoutColW_ = -1.0f;
}

void TweaksView::EnsureCachedBrushes(const UiResources& ui) const noexcept {
    ID2D1RenderTarget* rt = ui.rt;
    if (!rt || cachedBrushesReady_) {
        return;
    }
    brSidebarBg_ = CreateVerticalLinearBrush(rt, Theme::SIDEBAR_BG_TOP, Theme::SIDEBAR_BG_BOTTOM);
    brSidebarActive_ = CreateVerticalLinearBrush(rt, Theme::SIDEBAR_ACTIVE_TOP, Theme::SIDEBAR_ACTIVE_BOT);
    brProgressFill_ = CreateVerticalLinearBrush(rt, Theme::BTN_PRIMARY_TOP, Theme::DOCK_CIRCLE_BOTTOM);
    brPrimaryBtn_ = CreateVerticalLinearBrush(rt, Theme::BTN_PRIMARY_TOP, Theme::BTN_PRIMARY_BOTTOM);
    brPrimaryBtnHover_ = CreateVerticalLinearBrush(rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
    brPrimaryBtnPressed_ = CreateVerticalLinearBrush(rt, Theme::BTN_PRIMARY_PRESSED_TOP, Theme::BTN_PRIMARY_PRESSED_BOTTOM);
    brIceBtn_ = CreateVerticalLinearBrush(rt, Theme::TURBO_PURGE_ICE_TOP, Theme::TURBO_PURGE_ICE_BOT);
    brIceBtnHover_ = CreateVerticalLinearBrush(rt, Theme::TURBO_PURGE_ICE_HOVER_TOP, Theme::TURBO_PURGE_ICE_HOVER_BOT);
    brCardOn_ = CreateVerticalLinearBrush(rt, Theme::CARD_BENTO_ON_TOP, Theme::CARD_BENTO_ON_BOT);
    brToggleOn_ = CreateVerticalLinearBrush(rt, Theme::TOGGLE_ON_TOP, Theme::TOGGLE_ON_DEEP_BOT);
    brToggleOnHover_ = CreateVerticalLinearBrush(rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::BTN_PRIMARY_HOVER_BOTTOM);
    brBottomFade_ = CreateVerticalLinearBrush(
        rt,
        Theme::WithAlpha(Theme::VIEWPORT_FADE_COLOR, 0.0f),
        Theme::WithAlpha(Theme::VIEWPORT_FADE_COLOR, 0.95f)
    );
    brCardBottomFade_ = CreateVerticalLinearBrush(
        rt,
        Theme::WithAlpha(Theme::BG_CARD, 0.0f),
        Theme::WithAlpha(Theme::BG_CARD, 0.95f)
    );

    // Phase 26 DNS Brand Vector Icon Cached Resources (10 providers — ZERO per-frame allocs!)
    brDnsOdGrad_ = CreateLocalVerticalBrush(rt, 7.5f, 26.5f, Theme::DNS_OD_CYAN, Theme::DNS_OD_BLUE);
    brDnsAgGrad_ = CreateLocalVerticalBrush(rt, 6.8f, 27.2f, Theme::DNS_AG_LIGHT, Theme::DNS_AG_DARK);

    ID2D1Factory* factory = ui.factory;
    if (!factory) {
        rt->GetFactory(&factory);
    }
    if (factory) {
        const D2D1_STROKE_STYLE_PROPERTIES roundProps = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
        (void)factory->CreateStrokeStyle(roundProps, nullptr, 0, &dnsStrokeRound_);

        const D2D1_STROKE_STYLE_PROPERTIES flatProps = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER);
        (void)factory->CreateStrokeStyle(flatProps, nullptr, 0, &dnsStrokeFlat_);

        // 1. Cloudflare
        geoDnsCfCloud_ = BuildCloudflareMainGeo(factory);
        geoDnsCfLight_ = BuildCloudflareLightGeo(factory);
        geoDnsCfArc_ = BuildCloudflareArcGeo(factory);

        // 2. Google 4-color G arcs (slight 2-3 deg overlap for zero anti-alias seam)
        geoDnsGgRed_ = BuildSingleArcGeo(factory, 17.0f, 17.0f, 8.2f, -148.0f, 108.0f);
        geoDnsGgYellow_ = BuildSingleArcGeo(factory, 17.0f, 17.0f, 8.2f, 144.0f, 71.0f);
        geoDnsGgGreen_ = BuildSingleArcGeo(factory, 17.0f, 17.0f, 8.2f, 39.0f, 108.0f);
        geoDnsGgBlue_ = BuildSingleArcGeo(factory, 17.0f, 17.0f, 8.2f, -2.0f, 44.0f);

        // 3. Quad9 geometric tail
        geoDnsQ9Tail_ = BuildQuad9TailGeo(factory);

        // 5. AdGuard shield + checkmark
        geoDnsAgShield_ = BuildAdGuardShieldGeo(factory);
        geoDnsAgCheck_ = BuildAdGuardCheckGeo(factory);

        // 6. Control D compass arrows
        geoDnsCdCyan_ = BuildControlDPointersGeo(factory, true);
        geoDnsCdWhite_ = BuildControlDPointersGeo(factory, false);

        // 7. CleanBrowsing 3-arc protective orbit swirl
        const ArcSpec cbArcs[3] = {
            {17.0f, 17.0f, 8.6f, -34.0f, 78.0f},
            {17.0f, 17.0f, 8.6f,  86.0f, 78.0f},
            {17.0f, 17.0f, 8.6f, 206.0f, 78.0f}
        };
        geoDnsCbSwirl_ = BuildMultiArcGeo(factory, cbArcs, 3u);

        // 8. Viettel double concentric parenthesis/signal wave arcs
        const ArcSpec vtOuter[2] = {
            {17.0f, 17.0f, 9.4f, 134.0f, 92.0f},
            {17.0f, 17.0f, 9.4f, -46.0f, 92.0f}
        };
        const ArcSpec vtInner[2] = {
            {17.0f, 17.0f, 5.6f, 138.0f, 84.0f},
            {17.0f, 17.0f, 5.6f, -42.0f, 84.0f}
        };
        geoDnsVtOuter_ = BuildMultiArcGeo(factory, vtOuter, 2u);
        geoDnsVtInner_ = BuildMultiArcGeo(factory, vtInner, 2u);

        // 9. VNPT globe meridians + tilted orbit ribbon
        geoDnsVnptMeridian_ = BuildVnptMeridianGeo(factory);
        geoDnsVnptOrbit_ = BuildVnptOrbitGeo(factory);

        // 10. FPT 3-color slanted parallel parallelogram blocks
        geoDnsFptBlue_ = BuildParallelogramGeo(factory, 5.5f, 5.4f, 10.2f, 23.8f, 3.2f);
        geoDnsFptOrange_ = BuildParallelogramGeo(factory, 12.7f, 5.4f, 10.2f, 23.8f, 3.2f);
        geoDnsFptGreen_ = BuildParallelogramGeo(factory, 19.9f, 5.4f, 10.2f, 23.8f, 3.2f);

        // 11. Custom DNS emerald-teal globe + '+' badge
        geoDnsCustomGlobe_ = BuildCustomDnsGlobeGeo(factory);
        geoDnsCustomPlus_ = BuildCustomDnsPlusGeo(factory);

        // 12. Phase 32 Sidebar HYPERCORE (nested hex/diamond) & SpeedTest (speedometer) icons
        geoSidebarHyperCore_ = BuildSidebarHyperCoreGeo(factory);
        geoSidebarSpeedo_ = BuildSidebarSpeedoGeo(factory);
    }

    cachedBrushesReady_ = true;
}

void TweaksView::ReleaseCachedBrushes() noexcept {
    ReleaseLinearBrush(brSidebarBg_);
    ReleaseLinearBrush(brSidebarActive_);
    ReleaseLinearBrush(brProgressFill_);
    ReleaseLinearBrush(brPrimaryBtn_);
    ReleaseLinearBrush(brPrimaryBtnHover_);
    ReleaseLinearBrush(brPrimaryBtnPressed_);
    ReleaseLinearBrush(brIceBtn_);
    ReleaseLinearBrush(brIceBtnHover_);
    ReleaseLinearBrush(brCardOn_);
    ReleaseLinearBrush(brToggleOn_);
    ReleaseLinearBrush(brToggleOnHover_);
    ReleaseLinearBrush(brBottomFade_);
    ReleaseLinearBrush(brCardBottomFade_);

    ReleaseCom(dnsStrokeRound_);
    ReleaseCom(dnsStrokeFlat_);
    ReleaseLinearBrush(brDnsOdGrad_);
    ReleaseLinearBrush(brDnsAgGrad_);
    ReleaseCom(geoDnsCfCloud_);
    ReleaseCom(geoDnsCfLight_);
    ReleaseCom(geoDnsCfArc_);
    ReleaseCom(geoDnsGgRed_);
    ReleaseCom(geoDnsGgYellow_);
    ReleaseCom(geoDnsGgGreen_);
    ReleaseCom(geoDnsGgBlue_);
    ReleaseCom(geoDnsQ9Tail_);
    ReleaseCom(geoDnsAgShield_);
    ReleaseCom(geoDnsAgCheck_);
    ReleaseCom(geoDnsCdCyan_);
    ReleaseCom(geoDnsCdWhite_);
    ReleaseCom(geoDnsCbSwirl_);
    ReleaseCom(geoDnsVtOuter_);
    ReleaseCom(geoDnsVtInner_);
    ReleaseCom(geoDnsVnptMeridian_);
    ReleaseCom(geoDnsVnptOrbit_);
    ReleaseCom(geoDnsFptBlue_);
    ReleaseCom(geoDnsFptOrange_);
    ReleaseCom(geoDnsFptGreen_);
    ReleaseCom(geoDnsCustomGlobe_);
    ReleaseCom(geoDnsCustomPlus_);
    ReleaseCom(geoSidebarHyperCore_);
    ReleaseCom(geoSidebarSpeedo_);
    ReleaseCom(fontSidebarHeader_);
    ReleaseCom(fontSidebarItem_);
    ReleaseCom(fontSidebarItemActive_);

    cachedBrushesReady_ = false;
}

TweaksView::LayoutMetrics TweaksView::ComputeLayout(const D2D1_RECT_F& bounds) const {
    LayoutMetrics m{};
    const float extraPadX = (bounds.left < kMarginX) ? (kMarginX - bounds.left) : 0.0f;
    const float x0 = bounds.left + extraPadX;
    const float x1 = (std::max)(x0 + 360.0f, bounds.right - extraPadX);
    const float width = x1 - x0;
    const float y0 = bounds.top;
    const float bodyBottom = (std::max)(y0 + 340.0f, bounds.bottom - kViewportBottomMargin);

    // 1. Fixed 208px Left Sidebar (5 collapsible accordion groups, 19 items + fixed footer)
    const float totalWinW = bounds.left + bounds.right;
    const float sidebarW = (totalWinW >= 1200.0f) ? kSidebarWidthWide : kSidebarWidthCompact;
    m.sidebarCard = D2D1::RectF(x0, y0, x0 + sidebarW, bodyBottom);

    constexpr float kBottomBlockH = 62.0f;
    m.sidebarDividerY = bodyBottom - kBottomBlockH;
    const float innerLeft = x0 + 14.0f;
    const float innerRight = x0 + sidebarW - 14.0f;
    const float progTop = (std::min)(bodyBottom - 9.0f, m.sidebarDividerY + 48.0f);
    m.sidebarProgressTrack = D2D1::RectF(innerLeft, progTop, innerRight, progTop + 5.0f);

    m.sidebarScrollViewport = D2D1::RectF(x0 + 2.0f, y0 + 6.0f, x0 + sidebarW - 2.0f, m.sidebarDividerY - 4.0f);
    m.sidebarItemH = kSidebarChildItemH;
    m.sidebarItemGap = kSidebarChildItemGap;

    const float sidePadX = 8.0f;
    const float scrollY = sidebarScroll_.SnappedY(lastDpiScale_);
    float totalSidebarH = 2.0f;
    for (int g = 0; g < kSidebarGroupCount; ++g) {
        const auto& grp = kSidebarAccordionGroups[g];
        const float prog = (std::clamp)(sidebarGroupProgress_[g], 0.0f, 1.0f);
        const float headerTop = m.sidebarScrollViewport.top + totalSidebarH - scrollY;
        m.sidebarGroupHeaderRects[g] = D2D1::RectF(
            x0 + sidePadX,
            headerTop,
            x0 + sidebarW - sidePadX,
            headerTop + kSidebarGroupHeaderH
        );
        totalSidebarH += kSidebarGroupHeaderH;

        const float fullItemsH =
            static_cast<float>(grp.count) * kSidebarChildItemH +
            static_cast<float>((std::max)(0, grp.count - 1)) * kSidebarChildItemGap +
            4.0f;
        const float visibleItemsH = fullItemsH * prog;
        const float clipTop = headerTop + kSidebarGroupHeaderH;
        m.sidebarGroupClipRects[g] = D2D1::RectF(
            x0 + sidePadX - 2.0f,
            clipTop,
            x0 + sidebarW - sidePadX + 2.0f,
            clipTop + visibleItemsH
        );

        float iy = clipTop + 2.0f;
        for (int k = 0; k < grp.count; ++k) {
            const int idx = grp.items[k];
            m.sidebarGroupRects[idx] = D2D1::RectF(
                x0 + sidePadX + 6.0f,
                iy,
                x0 + sidebarW - sidePadX,
                iy + kSidebarChildItemH
            );
            iy += kSidebarChildItemH + kSidebarChildItemGap;
        }
        totalSidebarH += visibleItemsH + kSidebarGroupGap;
    }

    const float vpH = (std::max)(1.0f, m.sidebarScrollViewport.bottom - m.sidebarScrollViewport.top);
    m.sidebarContentH = totalSidebarH + 4.0f;
    m.sidebarMaxScroll = (std::max)(0.0f, m.sidebarContentH - vpH);
    sidebarMaxScroll_ = m.sidebarMaxScroll;

    // 2. Right Content Area (Tweaks Mode OR Integrated Tối ưu DNS Mode OR Hosted SubView Mode)
    const float rx0 = x0 + sidebarW + kSidebarGap;
    const float rx1 = (std::max)(rx0 + 260.0f, x1);
    m.isDnsMode = IsDnsSectionActive();
    m.isSubViewMode = IsSubViewSectionActive();
    m.subViewBounds = D2D1::RectF(rx0, y0, rx1, bodyBottom);

    if (m.isSubViewMode) {
        m.maxScroll = 0.0f;
    } else if (m.isDnsMode) {
        float ry = y0;
        m.dnsHeaderRect = D2D1::RectF(rx0, ry, rx1, ry + 50.0f);
        ry += 56.0f;

        // Adapter Status Card (h = 56px) with 3 right buttons: + Thêm DNS | Đặt lại DHCP | Đo tốc độ DNS
        m.dnsAdapterCard = D2D1::RectF(rx0, ry, rx1, ry + 56.0f);
        {
            const float btnH = 34.0f;
            const float btnTop = ry + (56.0f - btnH) * 0.5f;
            const float benchW = 124.0f;
            const float dhcpW = 104.0f;
            const float addW = 104.0f;
            m.dnsBenchmarkBtn = D2D1::RectF(rx1 - 12.0f - benchW, btnTop, rx1 - 12.0f, btnTop + btnH);
            m.dnsResetDhcpBtn = D2D1::RectF(
                m.dnsBenchmarkBtn.left - 8.0f - dhcpW,
                btnTop,
                m.dnsBenchmarkBtn.left - 8.0f,
                btnTop + btnH);
            m.dnsAddCustomBtn = D2D1::RectF(
                m.dnsResetDhcpBtn.left - 8.0f - addW,
                btnTop,
                m.dnsResetDhcpBtn.left - 8.0f,
                btnTop + btnH);
        }
        ry += 56.0f + 12.0f;

        // 10-Provider Table Card (stops cleanly above BottomDock!)
        const float tableRight = (std::max)(rx0 + 200.0f, rx1 - kScrollbarLaneW);
        const float tableBottom = (std::max)(ry + 120.0f, bounds.bottom - kViewportBottomMargin);
        m.dnsTableCard = D2D1::RectF(rx0, ry, tableRight, tableBottom);
        m.dnsTableHeader = D2D1::RectF(rx0, ry, tableRight, ry + kDnsTableHeaderH);
        m.dnsRowsViewport = D2D1::RectF(rx0 + 1.0f, ry + kDnsTableHeaderH, tableRight - 1.0f, tableBottom - 1.0f);
        m.gridViewport = m.dnsRowsViewport;

        const size_t rowCount = dnsProviders_.size();
        m.contentHeight = (rowCount > 0u)
            ? (static_cast<float>(rowCount) * kDnsRowHeight + 28.0f)
            : 80.0f;
        const float viewportH = (std::max)(1.0f, m.dnsRowsViewport.bottom - m.dnsRowsViewport.top);
        m.maxScroll = (std::max)(0.0f, m.contentHeight - viewportH);

        const float trackTop = m.dnsRowsViewport.top + 2.0f;
        const float trackBottom = (std::max)(trackTop + 40.0f, m.dnsRowsViewport.bottom - 4.0f);
        const float trackRight = rx1 - 2.0f;
        const float trackLeft = trackRight - kScrollbarWidth;
        m.scrollTrackRect = D2D1::RectF(trackLeft, trackTop, trackRight, trackBottom);

        if (m.maxScroll > 0.5f) {
            const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
            const float visibleRatio = (std::clamp)(viewportH / (std::max)(1.0f, m.contentHeight), 0.14f, 1.0f);
            const float thumbH = (std::max)(34.0f, trackH * visibleRatio);
            const float scrollRatio = (std::clamp)(scroll_.SnappedY(lastDpiScale_) / m.maxScroll, 0.0f, 1.0f);
            const float thumbTop = m.scrollTrackRect.top + (trackH - thumbH) * scrollRatio;
            m.scrollThumbRect = D2D1::RectF(trackLeft, thumbTop, trackRight, thumbTop + thumbH);
        }
    } else {
        float ry = y0;

        // Row 1: Header (32px)
        m.rightHeaderRect = D2D1::RectF(rx0, ry, rx1, ry + kRightHeaderH);
        ry += kRightHeaderH + 6.0f;

        // Row 2: Unified Single-Row Toolbar (40px — Sub-tabs OR subtitle on left; Search 190x34 + Revert 132x34 on right)
        m.toolbarRect = D2D1::RectF(rx0, ry, rx1, ry + kToolbarH);
        {
            const float ctrlH = 34.0f;
            const float ctrlTop = ry + (kToolbarH - ctrlH) * 0.5f - 2.0f;
            const float revertW = 138.0f;
            const float searchW = 190.0f;

            m.revertGroupBtn = D2D1::RectF(rx1 - revertW, ctrlTop, rx1, ctrlTop + ctrlH);
            const float searchR = m.revertGroupBtn.left - 8.0f;
            m.searchRect = D2D1::RectF(searchR - searchW, ctrlTop, searchR, ctrlTop + ctrlH);
            m.searchClearRect = D2D1::RectF(
                m.searchRect.right - 25.0f,
                m.searchRect.top + 5.0f,
                m.searchRect.right - 4.0f,
                m.searchRect.bottom - 5.0f
            );
            if (activeGroup_ == TweakMainGroup::Network && IsWifiAdvOptActive()) {
                constexpr float kWifiBtnW = 166.0f;
                const float wifiR = m.searchRect.left - 8.0f;
                if (wifiR - kWifiBtnW >= rx0 + 120.0f) {
                    m.hasWifiApplyNowBtn = true;
                    m.wifiApplyNowBtnRect = D2D1::RectF(wifiR - kWifiBtnW, ctrlTop, wifiR, ctrlTop + ctrlH);
                }
            } else if (activeGroup_ == TweakMainGroup::Advanced) {
                constexpr float kSecBtnW = 152.0f;
                const float secR = m.searchRect.left - 8.0f;
                if (secR - kSecBtnW >= rx0 + 120.0f) {
                    m.hasOpenWinSecBtn = true;
                    m.openWinSecBtnRect = D2D1::RectF(secR - kSecBtnW, ctrlTop, secR, ctrlTop + ctrlH);
                }
            }
        }

        if (activeGroup_ == TweakMainGroup::Overview || activeGroup_ == TweakMainGroup::Hardware) {
            m.hasSubTabs = true;
            m.subTabCount = (activeGroup_ == TweakMainGroup::Overview)
                ? static_cast<int>(kOverviewSubTabs.size())
                : static_cast<int>(kHardwareSubTabs.size());
            m.subTabBarRect = m.toolbarRect;

            float tx = rx0;
            for (int i = 0; i < m.subTabCount; ++i) {
                const float w = (activeGroup_ == TweakMainGroup::Overview)
                    ? kOverviewSubTabs[i].estWidth
                    : kHardwareSubTabs[i].estWidth;
                m.subTabRects[i] = D2D1::RectF(tx, ry, tx + w, ry + kToolbarH);
                tx += w + kSubTabGap;
            }
        } else {
            m.hasSubTabs = false;
            m.subTabCount = 0;
            m.subTabBarRect = m.toolbarRect;
        }
        ry += kToolbarH + 10.0f;

        // Wave 53 Part B: Non-blocking What's New Banner at top of content area (NO popup!)
        if (showWhatsNewBanner_ && !whatsNewBannerTitle_.empty()) {
            constexpr float kBannerH = 56.0f;
            constexpr float kBtnH = 28.0f;
            constexpr float kDismissW = 74.0f;
            constexpr float kViewNewW = 108.0f;
            const float bannerRight = (std::max)(rx0 + 280.0f, rx1 - kScrollbarLaneW);
            m.hasWhatsNewBanner = true;
            m.whatsNewBannerRect = D2D1::RectF(rx0, ry, bannerRight, ry + kBannerH);
            const float btnTop = ry + (kBannerH - kBtnH) * 0.5f;
            m.bannerDismissBtnRect = D2D1::RectF(
                bannerRight - 10.0f - kDismissW,
                btnTop,
                bannerRight - 10.0f,
                btnTop + kBtnH
            );
            m.bannerViewNewBtnRect = D2D1::RectF(
                m.bannerDismissBtnRect.left - 8.0f - kViewNewW,
                btnTop,
                m.bannerDismissBtnRect.left - 8.0f,
                btnTop + kBtnH
            );
            ry += kBannerH + 8.0f;
        }

        // Wave 53 Part B: "Chỉ hiện mục Mới (N)" + "Đánh dấu đã xem tất cả" strip (HIDDEN when N == 0!)
        if (visibleNewTweakCount_ > 0) {
            constexpr float kFilterStripH = 30.0f;
            constexpr float kFilterBtnW = 172.0f;
            constexpr float kMarkAllBtnW = 166.0f;
            const float stripRight = (std::max)(rx0 + 280.0f, rx1 - kScrollbarLaneW);
            m.hasNewFilterStrip = true;
            m.newFilterStripRect = D2D1::RectF(rx0, ry, stripRight, ry + kFilterStripH);
            m.newOnlyFilterBtnRect = D2D1::RectF(
                rx0,
                ry + 1.0f,
                (std::min)(stripRight, rx0 + kFilterBtnW),
                ry + kFilterStripH - 1.0f
            );
            const float markLeft = m.newOnlyFilterBtnRect.right + 8.0f;
            if (markLeft + 96.0f <= stripRight) {
                m.markAllNewSeenBtnRect = D2D1::RectF(
                    markLeft,
                    ry + 1.0f,
                    (std::min)(stripRight, markLeft + kMarkAllBtnW),
                    ry + kFilterStripH - 1.0f
                );
            }
            ry += kFilterStripH + 8.0f;
        }

        // Wave 50: Compact Before/After Process Reduction Strip ONLY on Overview -> Dịch vụ (sub-tab 4)
        if (activeGroup_ == TweakMainGroup::Overview && overviewSubIdx_ == 4) {
            constexpr float kProcStripH = 40.0f;
            constexpr float kProcBtnW = 72.0f;
            constexpr float kProcBtnH = 26.0f;
            const float stripRight = (std::max)(rx0 + 240.0f, rx1 - kScrollbarLaneW);
            m.hasProcessStrip = true;
            m.processStripRect = D2D1::RectF(rx0, ry, stripRight, ry + kProcStripH);
            const float btnTop = ry + (kProcStripH - kProcBtnH) * 0.5f;
            m.procRefreshBtnRect = D2D1::RectF(
                stripRight - 10.0f - kProcBtnW,
                btnTop,
                stripRight - 10.0f,
                btnTop + kProcBtnH
            );
            ry += kProcStripH + 10.0f;
        }

        // Wave 53 Part A: Non-blocking Safety Notice Bar (Legacy Risky or Corporate Managed)
        if ((legacyRiskyCount_ > 0 || corporateManagedBanner_) && !IsSafetyNoticeDismissed()) {
            constexpr float kNoticeH = 34.0f;
            constexpr float kNoticeBtnW = 128.0f;
            constexpr float kNoticeBtnH = 24.0f;
            constexpr float kDismissW = 54.0f;
            const float barRight = (std::max)(rx0 + 260.0f, rx1 - kScrollbarLaneW);
            m.hasSafetyNoticeBar = true;
            m.safetyNoticeBarRect = D2D1::RectF(rx0, ry, barRight, ry + kNoticeH);
            const float btnTop = ry + (kNoticeH - kNoticeBtnH) * 0.5f;
            m.safetyNoticeDismissRect = D2D1::RectF(
                barRight - 8.0f - kDismissW,
                btnTop,
                barRight - 8.0f,
                btnTop + kNoticeBtnH
            );
            if (legacyRiskyCount_ > 0) {
                m.safetyNoticeActionRect = D2D1::RectF(
                    m.safetyNoticeDismissRect.left - 6.0f - kNoticeBtnW,
                    btnTop,
                    m.safetyNoticeDismissRect.left - 6.0f,
                    btnTop + kNoticeBtnH
                );
            }
            ry += kNoticeH + 8.0f;
        }

        // 3. 2-Column Scrollable Grid Viewport (ZERO Dock collision: bottom = bounds.bottom - 86px!)
        const float gridRight = (std::max)(rx0 + 1.0f, rx1 - kScrollbarLaneW);
        const float viewportBottom = (std::max)(ry + 80.0f, bounds.bottom - kViewportBottomMargin);
        m.gridViewport = D2D1::RectF(rx0, ry, gridRight, viewportBottom);
        const float gridW = (std::max)(0.0f, m.gridViewport.right - m.gridViewport.left);
        m.colWidth = (std::max)(0.0f, (gridW - kGridGap) * 0.5f);

        const size_t rowCount = (filteredIndices_.size() + 1u) / 2u;
        if (rowCount > 0u) {
            m.contentHeight =
                static_cast<float>(rowCount) * kCardHeight +
                static_cast<float>(rowCount - 1u) * kGridGap +
                kGridBottomScrollPad;
        } else {
            m.contentHeight = 100.0f;
        }
        const float viewportH = m.gridViewport.bottom - m.gridViewport.top;
        m.maxScroll = (std::max)(0.0f, m.contentHeight - viewportH);

        // 4. Ultra-slim 5px Scrollbar aligned with cardViewportRect (2px from right edge)
        const float trackTop = m.gridViewport.top + 2.0f;
        const float trackBottom = (std::max)(trackTop + 40.0f, m.gridViewport.bottom - 4.0f);
        const float trackRight = rx1 - 2.0f;
        const float trackLeft = trackRight - kScrollbarWidth;
        m.scrollTrackRect = D2D1::RectF(trackLeft, trackTop, trackRight, trackBottom);

        if (m.maxScroll > 0.5f) {
            const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
            const float visibleRatio = (std::clamp)(viewportH / (std::max)(1.0f, m.contentHeight), 0.14f, 1.0f);
            const float thumbH = (std::max)(34.0f, trackH * visibleRatio);
            const float scrollRatio = (std::clamp)(scroll_.SnappedY(lastDpiScale_) / m.maxScroll, 0.0f, 1.0f);
            const float thumbTop = m.scrollTrackRect.top + (trackH - thumbH) * scrollRatio;
            m.scrollThumbRect = D2D1::RectF(trackLeft, thumbTop, trackRight, thumbTop + thumbH);
        }
    }

    // 5. Polished Centered Confirmation / RiskConfirmModal (16px radius; centered dynamically in bounds)
    {
        const float maxModalW = confirmModal_.isRedRiskTweak
            ? 496.0f
            : (confirmModal_.hasRestoreHint ? 468.0f : 448.0f);
        const float modalW = (std::min)(maxModalW, (std::max)(320.0f, width - 40.0f));
        const float desiredH = confirmModal_.isRedRiskTweak
            ? 294.0f
            : (confirmModal_.hasRestoreHint ? 248.0f : 198.0f);
        const float modalH = (std::min)(desiredH, (std::max)(180.0f, (bodyBottom - y0) - 24.0f));
        const float mcx = (bounds.left + bounds.right) * 0.5f;
        const float mcy = (y0 + bodyBottom) * 0.5f;
        m.modalRect = D2D1::RectF(mcx - modalW * 0.5f, mcy - modalH * 0.5f,
                                  mcx + modalW * 0.5f, mcy + modalH * 0.5f);

        const float btnH = 36.0f;
        const float btnY = m.modalRect.bottom - 18.0f - btnH;
        const float confirmW = 128.0f;
        const float cancelW = 96.0f;
        m.modalConfirmRect = D2D1::RectF(
            m.modalRect.right - 20.0f - confirmW,
            btnY,
            m.modalRect.right - 20.0f,
            btnY + btnH
        );
        m.modalCancelRect = D2D1::RectF(
            m.modalConfirmRect.left - 10.0f - cancelW,
            btnY,
            m.modalConfirmRect.left - 10.0f,
            btnY + btnH
        );
        if (confirmModal_.isRedRiskTweak) {
            constexpr float kVssRowH = 36.0f;
            m.modalVssCheckRect = D2D1::RectF(
                m.modalRect.left + 20.0f,
                btnY - 12.0f - kVssRowH,
                m.modalRect.right - 20.0f,
                btnY - 12.0f
            );
        }
    }

    // 6. Centered Direct2D Custom DNS Modal (460x344px, centered dynamically in bounds)
    {
        const float cmW = (std::min)(460.0f, (std::max)(340.0f, width - 40.0f));
        const float cmH = (std::min)(344.0f, (std::max)(300.0f, (bodyBottom - y0) - 24.0f));
        const float mcx = (bounds.left + bounds.right) * 0.5f;
        const float mcy = (y0 + bodyBottom) * 0.5f;
        const float cmX = mcx - cmW * 0.5f;
        const float cmY = mcy - cmH * 0.5f;
        m.customDnsModalRect = D2D1::RectF(cmX, cmY, cmX + cmW, cmY + cmH);

        const float padX = 22.0f;
        float fy = cmY + 76.0f;
        for (int f = 0; f < 3; ++f) {
            // 18px label above + 34px input box + 12px gap
            m.customDnsFieldRects[f] = D2D1::RectF(
                cmX + padX,
                fy + 19.0f,
                cmX + cmW - padX,
                fy + 19.0f + 34.0f
            );
            fy += 65.0f;
        }

        const float btnH = 34.0f;
        const float btnY = m.customDnsModalRect.bottom - 18.0f - btnH;
        const float applyW = 148.0f;
        const float saveW = 132.0f;
        const float cancelW = 72.0f;
        m.customDnsSaveApplyRect = D2D1::RectF(cmX + cmW - padX - applyW, btnY, cmX + cmW - padX, btnY + btnH);
        m.customDnsSaveOnlyRect = D2D1::RectF(
            m.customDnsSaveApplyRect.left - 8.0f - saveW,
            btnY,
            m.customDnsSaveApplyRect.left - 8.0f,
            btnY + btnH
        );
        m.customDnsCancelRect = D2D1::RectF(
            m.customDnsSaveOnlyRect.left - 8.0f - cancelW,
            btnY,
            m.customDnsSaveOnlyRect.left - 8.0f,
            btnY + btnH
        );
    }

    return m;
}

D2D1_RECT_F TweaksView::ComputeCardRect(const LayoutMetrics& m, size_t filteredPos) const noexcept {
    const size_t row = filteredPos / 2u;
    const size_t col = filteredPos % 2u;
    const float left = m.gridViewport.left + static_cast<float>(col) * (m.colWidth + kGridGap);
    const float top = m.gridViewport.top + static_cast<float>(row) * (kCardHeight + kGridGap) - scroll_.SnappedY(lastDpiScale_);
    return D2D1::RectF(left, top, left + m.colWidth, top + kCardHeight);
}

D2D1_RECT_F TweaksView::ComputeToggleRect(const D2D1_RECT_F& cardRect) const noexcept {
    const float right = cardRect.right - kCardPadX;
    const float bottom = cardRect.bottom - kCardPadY - 1.0f;
    return D2D1::RectF(right - kToggleWidth, bottom - kToggleHeight, right, bottom);
}

D2D1_RECT_F TweaksView::ComputeRiskPillRect(const D2D1_RECT_F& cardRect, const TweakViewItem& item) const noexcept {
    const float left = cardRect.left + kCardPadX;
    const float bottom = cardRect.bottom - kCardPadY;
    float pillW = 76.0f;
    if (item.risk == TweakRisk::Caution) {
        pillW = 88.0f;
    } else if (item.risk == TweakRisk::Advanced) {
        pillW = IsSecurityBypassTweakId(item.id) ? 104.0f : 96.0f;
    }
    return D2D1::RectF(left, bottom - kRiskPillHeight, left + pillW, bottom);
}

D2D1_RECT_F TweaksView::ComputeDnsRowRect(const LayoutMetrics& m, size_t rowIndex) const noexcept {
    const float top = m.dnsRowsViewport.top + static_cast<float>(rowIndex) * kDnsRowHeight - scroll_.SnappedY(lastDpiScale_);
    return D2D1::RectF(m.dnsRowsViewport.left, top, m.dnsRowsViewport.right, top + kDnsRowHeight);
}

D2D1_RECT_F TweaksView::ComputeDnsApplyBtnRect(const D2D1_RECT_F& rowRect) const noexcept {
    constexpr float kBtnW = 88.0f;
    constexpr float kBtnH = 30.0f;
    const float cy = (rowRect.top + rowRect.bottom) * 0.5f;
    return D2D1::RectF(
        rowRect.right - 14.0f - kBtnW,
        cy - kBtnH * 0.5f,
        rowRect.right - 14.0f,
        cy + kBtnH * 0.5f);
}

D2D1_RECT_F TweaksView::ComputeDnsDeleteBtnRect(const D2D1_RECT_F& rowRect) const noexcept {
    const D2D1_RECT_F applyR = ComputeDnsApplyBtnRect(rowRect);
    constexpr float kDelSize = 28.0f;
    const float cy = (rowRect.top + rowRect.bottom) * 0.5f;
    return D2D1::RectF(
        applyR.left - 6.0f - kDelSize,
        cy - kDelSize * 0.5f,
        applyR.left - 6.0f,
        cy + kDelSize * 0.5f);
}

void TweaksView::ClampScroll(const D2D1_RECT_F& bounds) noexcept {
    const LayoutMetrics m = ComputeLayout(bounds);
    scroll_.SetMaxScroll(m.maxScroll);
}

void TweaksView::SnapSidebarPill(const LayoutMetrics& m) noexcept {
    const int idx = (std::clamp)(activeSidebarIdx_, 0, kSidebarCount - 1);
    const float y = m.sidebarGroupRects[idx].top;
    sidebarPillStartY_ = y;
    sidebarPillCurrentY_ = y;
    sidebarPillTargetY_ = y;
    sidebarAnimElapsed_ = kSidebarAnimSec;
    sidebarAnimating_ = false;
    sidebarPillInitialized_ = true;
}

void TweaksView::StartSidebarAnimation(const LayoutMetrics& m, int newSidebarIdx) noexcept {
    const int idx = (std::clamp)(newSidebarIdx, 0, kSidebarCount - 1);
    const float targetY = m.sidebarGroupRects[idx].top;
    if (SmoothScrollController::IsReducedMotionEnabled() || !sidebarPillInitialized_) {
        sidebarPillStartY_ = targetY;
        sidebarPillCurrentY_ = targetY;
        sidebarPillTargetY_ = targetY;
        sidebarAnimElapsed_ = kSidebarAnimSec;
        sidebarAnimating_ = false;
        sidebarPillInitialized_ = true;
        return;
    }
    // Seamless mid-flight retargeting from current animated position
    sidebarPillStartY_ = sidebarPillCurrentY_;
    sidebarPillTargetY_ = targetY;
    sidebarAnimElapsed_ = 0.0f;
    sidebarAnimating_ = (std::fabs(sidebarPillTargetY_ - sidebarPillStartY_) > 0.25f);
    if (!sidebarAnimating_) {
        sidebarPillCurrentY_ = sidebarPillTargetY_;
    }
}

void TweaksView::SnapSubTabUnderline(const LayoutMetrics& m) noexcept {
    if (!m.hasSubTabs || m.subTabCount <= 0) {
        subTabAnimating_ = false;
        subTabInitialized_ = false;
        return;
    }
    const int idx = (std::clamp)(GetActiveSubTabIndex(), 0, m.subTabCount - 1);
    const D2D1_RECT_F& r = m.subTabRects[idx];
    subTabCurX_ = r.left;
    subTabCurW_ = r.right - r.left;
    subTabStartX_ = subTabCurX_;
    subTabStartW_ = subTabCurW_;
    subTabTargetX_ = subTabCurX_;
    subTabTargetW_ = subTabCurW_;
    subTabAnimating_ = false;
    subTabInitialized_ = true;
}

void TweaksView::StartSubTabAnimation(const LayoutMetrics& m, int newSubIdx) noexcept {
    if (!m.hasSubTabs || m.subTabCount <= 0) {
        subTabAnimating_ = false;
        return;
    }
    const int idx = (std::clamp)(newSubIdx, 0, m.subTabCount - 1);
    const D2D1_RECT_F& target = m.subTabRects[idx];
    if (SmoothScrollController::IsReducedMotionEnabled() || !subTabInitialized_) {
        SnapSubTabUnderline(m);
        return;
    }
    subTabStartX_ = subTabCurX_;
    subTabStartW_ = subTabCurW_;
    subTabTargetX_ = target.left;
    subTabTargetW_ = target.right - target.left;
    subTabElapsed_ = 0.0f;
    subTabAnimating_ = true;
}

TweaksView::HitResult TweaksView::HitTest(float x, float y, const LayoutMetrics& m) const {
    if (customDnsModalOpen_) {
        if (draw::PointInRect(x, y, m.customDnsCancelRect)) {
            return {HitKind::CustomDnsCancel, 0};
        }
        if (draw::PointInRect(x, y, m.customDnsSaveOnlyRect)) {
            return {HitKind::CustomDnsSaveOnly, 0};
        }
        if (draw::PointInRect(x, y, m.customDnsSaveApplyRect)) {
            return {HitKind::CustomDnsSaveApply, 0};
        }
        for (int f = 0; f < 3; ++f) {
            if (draw::PointInRect(x, y, m.customDnsFieldRects[f])) {
                return {HitKind::CustomDnsField, f};
            }
        }
        if (!draw::PointInRect(x, y, m.customDnsModalRect)) {
            return {HitKind::CustomDnsBackdrop, 0};
        }
        return {};
    }

    if (confirmModal_.open) {
        if (confirmModal_.isRedRiskTweak && draw::PointInRect(x, y, m.modalVssCheckRect)) {
            return {HitKind::ModalVssCheckbox, 0};
        }
        if (draw::PointInRect(x, y, m.modalConfirmRect)) {
            return {HitKind::ModalConfirm, 0};
        }
        if (draw::PointInRect(x, y, m.modalCancelRect)) {
            return {HitKind::ModalCancel, 0};
        }
        if (!draw::PointInRect(x, y, m.modalRect)) {
            return {HitKind::ModalBackdrop, 0};
        }
        return {};
    }

    // Left Sidebar (5 collapsible accordion groups, 19 items, clipped strictly inside viewport)
    if (draw::PointInRect(x, y, m.sidebarScrollViewport)) {
        for (int g = 0; g < kSidebarGroupCount; ++g) {
            if (draw::PointInRect(x, y, m.sidebarGroupHeaderRects[g])) {
                return {HitKind::SidebarGroupHeader, g};
            }
            if (sidebarGroupExpanded_[g] && sidebarGroupProgress_[g] > 0.5f &&
                draw::PointInRect(x, y, m.sidebarGroupClipRects[g])) {
                const auto& grp = kSidebarAccordionGroups[g];
                for (int k = 0; k < grp.count; ++k) {
                    const int idx = grp.items[k];
                    if (draw::PointInRect(x, y, m.sidebarGroupRects[idx])) {
                        return {HitKind::SidebarGroup, idx};
                    }
                }
            }
        }
    }

    if (m.isSubViewMode) {
        return {};
    }

    // Slim Scrollbar (shared by both Tweaks grid and DNS table)
    if (m.maxScroll > 0.5f) {
        const D2D1_RECT_F hitThumb = D2D1::RectF(
            m.scrollThumbRect.left - 5.0f,
            m.scrollThumbRect.top,
            m.scrollThumbRect.right + 4.0f,
            m.scrollThumbRect.bottom
        );
        if (draw::PointInRect(x, y, hitThumb)) {
            return {HitKind::ScrollbarThumb, 0};
        }
        const D2D1_RECT_F hitTrack = D2D1::RectF(
            m.scrollTrackRect.left - 5.0f,
            m.scrollTrackRect.top,
            m.scrollTrackRect.right + 4.0f,
            m.scrollTrackRect.bottom
        );
        if (draw::PointInRect(x, y, hitTrack)) {
            return {HitKind::ScrollbarTrack, 0};
        }
    }

    if (m.isDnsMode) {
        if (!IsDnsActionBusy()) {
            if (draw::PointInRect(x, y, m.dnsAddCustomBtn)) {
                return {HitKind::DnsAddCustomBtn, 0};
            }
            if (draw::PointInRect(x, y, m.dnsBenchmarkBtn)) {
                return {HitKind::DnsBenchmarkBtn, 0};
            }
            if (draw::PointInRect(x, y, m.dnsResetDhcpBtn)) {
                return {HitKind::DnsResetDhcpBtn, 0};
            }
        }
        if (draw::PointInRect(x, y, m.dnsRowsViewport)) {
            const float relY = (y - m.dnsRowsViewport.top) + scroll_.SnappedY(lastDpiScale_);
            if (relY >= 0.0f) {
                const size_t idx = static_cast<size_t>(relY / kDnsRowHeight);
                if (idx < dnsProviders_.size()) {
                    const D2D1_RECT_F rowR = ComputeDnsRowRect(m, idx);
                    const D2D1_RECT_F btnR = ComputeDnsApplyBtnRect(rowR);
                    const DnsServerEntry& entry = dnsProviders_[idx];
                    if (!IsDnsActionBusy() && entry.isCustom) {
                        const D2D1_RECT_F delR = ComputeDnsDeleteBtnRect(rowR);
                        if (draw::PointInRect(x, y, delR)) {
                            return {HitKind::DnsRowDeleteBtn, static_cast<int>(idx)};
                        }
                    }
                    if (!IsDnsActionBusy() && !entry.isActive && draw::PointInRect(x, y, btnR)) {
                        return {HitKind::DnsRowApplyBtn, static_cast<int>(idx)};
                    }
                    return {HitKind::DnsRow, static_cast<int>(idx)};
                }
            }
        }
        return {};
    }

    // Right Header Controls (Tweaks mode)
    if (!AreBulkButtonsDisabled() && draw::PointInRect(x, y, m.revertGroupBtn)) {
        return {HitKind::RevertGroupBtn, 0};
    }
    if (m.hasWifiApplyNowBtn && !AreBulkButtonsDisabled() &&
        draw::PointInRect(x, y, m.wifiApplyNowBtnRect)) {
        return {HitKind::WifiApplyNowBtn, 0};
    }
    if (m.hasOpenWinSecBtn && draw::PointInRect(x, y, m.openWinSecBtnRect)) {
        return {HitKind::OpenWinSecBtn, 0};
    }
    if (!searchQuery_.empty() && draw::PointInRect(x, y, m.searchClearRect)) {
        return {HitKind::SearchClear, 0};
    }
    if (draw::PointInRect(x, y, m.searchRect)) {
        return {HitKind::SearchBox, 0};
    }

    // Sub-tabs
    if (m.hasSubTabs) {
        for (int i = 0; i < m.subTabCount; ++i) {
            if (draw::PointInRect(x, y, m.subTabRects[i])) {
                return {HitKind::SubTab, i};
            }
        }
    }

    // Wave 53 Part B What's New Banner & New-only Filter Strip
    if (m.hasWhatsNewBanner) {
        if (draw::PointInRect(x, y, m.bannerViewNewBtnRect)) {
            return {HitKind::BannerViewNewBtn, 0};
        }
        if (draw::PointInRect(x, y, m.bannerDismissBtnRect)) {
            return {HitKind::BannerDismissBtn, 0};
        }
    }
    if (m.hasNewFilterStrip) {
        if (draw::PointInRect(x, y, m.newOnlyFilterBtnRect)) {
            return {HitKind::NewOnlyFilterBtn, 0};
        }
        if (m.markAllNewSeenBtnRect.right > m.markAllNewSeenBtnRect.left &&
            draw::PointInRect(x, y, m.markAllNewSeenBtnRect)) {
            return {HitKind::MarkAllNewSeenBtn, 0};
        }
    }

    // Wave 50 Process Reduction Strip refresh button
    if (m.hasProcessStrip && draw::PointInRect(x, y, m.procRefreshBtnRect)) {
        return {HitKind::ProcRefreshBtn, 0};
    }

    // Wave 53 Part A Safety Notice Bar action / dismiss buttons
    if (m.hasSafetyNoticeBar) {
        if (draw::PointInRect(x, y, m.safetyNoticeDismissRect)) {
            return {HitKind::SafetyNoticeDismissBtn, 0};
        }
        if (legacyRiskyCount_ > 0 && draw::PointInRect(x, y, m.safetyNoticeActionRect)) {
            return {HitKind::SafetyNoticeActionBtn, 0};
        }
    }

    // 2-Column Card Grid
    if (draw::PointInRect(x, y, m.gridViewport)) {
        const float relY = (y - m.gridViewport.top) + scroll_.SnappedY(lastDpiScale_);
        if (relY >= 0.0f) {
            const float rowPitch = kCardHeight + kGridGap;
            const size_t row = static_cast<size_t>(relY / rowPitch);
            const size_t firstIdx = row * 2u;
            for (size_t col = 0; col < 2u; ++col) {
                const size_t pos = firstIdx + col;
                if (pos >= filteredIndices_.size()) {
                    break;
                }
                const D2D1_RECT_F cardR = ComputeCardRect(m, pos);
                if (!draw::PointInRect(x, y, cardR)) {
                    continue;
                }
                const TweakViewItem& item = items_[filteredIndices_[pos]];

                const D2D1_RECT_F riskR = ComputeRiskPillRect(cardR, item);
                if (draw::PointInRect(x, y, riskR)) {
                    return {HitKind::CardRiskPill, static_cast<int>(pos)};
                }

                if (item.lockedOnCurrentHardware) {
                    const D2D1_RECT_F toggleR = ComputeToggleRect(cardR);
                    const D2D1_RECT_F hitToggle = D2D1::RectF(
                        toggleR.left - 8.0f,
                        toggleR.top - 6.0f,
                        toggleR.right + 6.0f,
                        toggleR.bottom + 6.0f
                    );
                    if (draw::PointInRect(x, y, hitToggle)) {
                        return {HitKind::CardLocked, static_cast<int>(pos)};
                    }
                    const D2D1_RECT_F lockPillHit = D2D1::RectF(
                        cardR.right - 178.0f,
                        cardR.top + 4.0f,
                        cardR.right - kCardPadX,
                        cardR.top + 32.0f
                    );
                    if (draw::PointInRect(x, y, lockPillHit)) {
                        return {HitKind::CardLocked, static_cast<int>(pos)};
                    }
                    return {HitKind::CardBody, static_cast<int>(pos)};
                }

                if (!busy_ && item.applicable && !IsTweakPending(item.id)) {
                    const D2D1_RECT_F toggleR = ComputeToggleRect(cardR);
                    const D2D1_RECT_F hitToggle = D2D1::RectF(
                        toggleR.left - 8.0f,
                        toggleR.top - 6.0f,
                        toggleR.right + 6.0f,
                        toggleR.bottom + 6.0f
                    );
                    if (draw::PointInRect(x, y, hitToggle)) {
                        return {HitKind::CardToggle, static_cast<int>(pos)};
                    }
                }

                return {HitKind::CardBody, static_cast<int>(pos)};
            }
        }
    }

    return {};
}

void TweaksView::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    if (!ui.rt || !ui.brush) {
        return;
    }

    EnsureCachedBrushes(ui);
    lastDpiScale_ = (ui.dpiScale > 0.25f) ? ui.dpiScale : 1.0f;
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    ClampScroll(bounds);
    const LayoutMetrics m = ComputeLayout(bounds);
    sidebarScroll_.SetMaxScroll(m.sidebarMaxScroll);

    const int sIdx = (std::clamp)(activeSidebarIdx_, 0, kSidebarCount - 1);
    const float expectedTargetY = m.sidebarGroupRects[sIdx].top;
    if (!sidebarPillInitialized_) {
        SnapSidebarPill(m);
    } else if (!sidebarAnimating_) {
        sidebarPillCurrentY_ = expectedTargetY;
        sidebarPillTargetY_ = expectedTargetY;
    } else {
        sidebarPillTargetY_ = expectedTargetY;
    }

    if (!m.isDnsMode && m.hasSubTabs) {
        if (!subTabInitialized_) {
            SnapSubTabUnderline(m);
        } else if (!subTabAnimating_) {
            const int idx = (std::clamp)(GetActiveSubTabIndex(), 0, m.subTabCount - 1);
            const D2D1_RECT_F& r = m.subTabRects[idx];
            subTabCurX_ = r.left;
            subTabCurW_ = r.right - r.left;
        }
    }

    ui.rt->PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_ALIASED);

    RenderSidebar(ui, m);
    if (m.isSubViewMode) {
        switch (activeSidebarIdx_) {
        case kSidebarHyperCoreIndex:
            hyperCoreSubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarSpeedTestIndex:
            speedTestSubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarCleanerIndex:
            cleanerSubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarDuplicateFinderIndex:
            duplicateFinderSubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarDriverBackupIndex:
            driverBackupSubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarKeyRemapIndex:
            keyRemapSubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarAppsIndex:
            appManagerSubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarStartupIndex:
            startupSubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarPowerIndex:
            powerSubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarShutdownIndex:
            shutdownSubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarProToolsIndex:
            proToolsSubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarGameConfigIndex:
            gameConfigSubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarHealthIndex:
            healthCheckSubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarInventoryIndex:
            inventorySubView_.Render(ui, m.subViewBounds);
            break;
        case kSidebarAppOptimizerIndex:
            appOptimizerSubView_.Initialize(nullptr, ui.dw);
            appOptimizerSubView_.Render(ui.rt, m.subViewBounds, ui.dpiScale);
            break;
        default:
            break;
        }
    } else if (m.isDnsMode) {
        RenderDnsPanel(ui, m);
        RenderBottomFade(ui, m);
        RenderScrollbar(ui, m);
    } else {
        RenderRightHeader(ui, m);
        RenderToolbar(ui, m);
        if (m.hasWhatsNewBanner) {
            RenderWhatsNewBanner(ui, m);
        }
        if (m.hasNewFilterStrip) {
            RenderNewFilterStrip(ui, m);
        }
        if (m.hasProcessStrip) {
            RenderProcessStrip(ui, m);
        }
        if (m.hasSafetyNoticeBar) {
            RenderSafetyNoticeBar(ui, m);
        }
        RenderCardGrid(ui, m);
        RenderBottomFade(ui, m);
        RenderScrollbar(ui, m);

        if (!confirmModal_.open && !scroll_.IsAnimating() && hover_.kind == HitKind::CardRiskPill) {
            RenderRiskTooltip(ui, bounds, m);
        }
    }

    if (confirmModal_.open) {
        RenderConfirmModal(ui, bounds, m);
    }
    if (customDnsModalOpen_) {
        RenderCustomDnsModal(ui, bounds, m);
    }

    ui.rt->PopAxisAlignedClip();
}

void TweaksView::RenderSidebar(const UiResources& ui, const LayoutMetrics& m) const {
    const D2D1_RECT_F& card = m.sidebarCard;
    const auto& pal = Theme::GetActiveTheme();
    FillRoundRectCached(ui, brSidebarBg_, card, kSidebarRadius, Theme::SIDEBAR_BG_TOP);
    draw::DrawRoundRect(ui, card, kSidebarRadius, Theme::SIDEBAR_BORDER, 1.0f);

    if (!fontSidebarHeader_ && ui.dw) {
        ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                12.5f, L"vi-VN", &fontSidebarHeader_);
    }
    if (!fontSidebarItem_ && ui.dw) {
        ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_MEDIUM,
                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                13.0f, L"vi-VN", &fontSidebarItem_);
    }
    if (!fontSidebarItemActive_ && ui.dw) {
        ui.dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                13.0f, L"vi-VN", &fontSidebarItemActive_);
    }
    IDWriteTextFormat* hdrFont = fontSidebarHeader_ ? fontSidebarHeader_ : ui.fontCardTitle;
    IDWriteTextFormat* itemFont = fontSidebarItem_ ? fontSidebarItem_ : ui.fontBody;
    IDWriteTextFormat* itemActiveFont = fontSidebarItemActive_ ? fontSidebarItemActive_ : ui.fontCardTitle;

    const int activeIdx = (std::clamp)(activeSidebarIdx_, 0, kSidebarCount - 1);
    const int activeGroup = SidebarItemToAccordionGroup(activeIdx);

    auto isItemActiveDot = [&](int i) -> bool {
        if (i == kSidebarHyperCoreIndex) {
            return hyperCoreSubView_.HasUnsavedDraftChanges() || hyperCoreSubView_.IsActive();
        }
        if (i == kSidebarDnsIndex) {
            return dnsAdapter_.hasAdapter && !dnsAdapter_.isDhcp;
        }
        if (i == kSidebarSpeedTestIndex) {
            return speedTestSubView_.IsRunning();
        }
        if (i == kSidebarShutdownIndex) {
            return shutdownScheduleActive_;
        }
        const int gIdx = SidebarIndexToGroupIndex(i);
        return (gIdx >= 0 && gIdx < kGroupCount && groupActive_[gIdx] > 0);
    };

    // Clip all scrollable accordion content strictly inside sidebar viewport (NO scrollbar, 0 PushLayer)
    ui.rt->PushAxisAlignedClip(m.sidebarScrollViewport, D2D1_ANTIALIAS_MODE_ALIASED);

    for (int g = 0; g < kSidebarGroupCount; ++g) {
        const auto& grp = kSidebarAccordionGroups[g];
        const float prog = (std::clamp)(sidebarGroupProgress_[g], 0.0f, 1.0f);
        const D2D1_RECT_F& hr = m.sidebarGroupHeaderRects[g];
        const bool hdrHovered = (hover_.kind == HitKind::SidebarGroupHeader && hover_.index == g);
        const bool isExpanded = sidebarGroupExpanded_[g];

        if (hr.bottom >= m.sidebarScrollViewport.top - 4.0f && hr.top <= m.sidebarScrollViewport.bottom + 4.0f) {
            if (hdrHovered) {
                draw::FillRoundRect(ui, hr, 8.0f, Theme::BG_CARD_TINT);
            }

            // Rotating chevron ▸ (0 deg closed -> 90 deg open)
            const float chevCx = hr.left + 13.0f;
            const float chevCy = (hr.top + hr.bottom) * 0.5f;
            const D2D1_COLOR_F chevCol = draw::ApplyContentAlpha(
                ui, (isExpanded || hdrHovered) ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY);
            if (chevCol.a > 0.001f) {
                D2D1_MATRIX_3X2_F prevXf{};
                ui.rt->GetTransform(&prevXf);
                const D2D1_ANTIALIAS_MODE prevAA = ui.rt->GetAntialiasMode();
                ui.rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                ui.rt->SetTransform(D2D1::Matrix3x2F::Rotation(90.0f * prog, D2D1::Point2F(chevCx, chevCy)) * prevXf);
                ui.brush->SetColor(chevCol);
                ui.rt->DrawLine(D2D1::Point2F(chevCx - 2.2f, chevCy - 3.8f), D2D1::Point2F(chevCx + 2.4f, chevCy), ui.brush, 1.6f, dnsStrokeRound_);
                ui.rt->DrawLine(D2D1::Point2F(chevCx + 2.4f, chevCy), D2D1::Point2F(chevCx - 2.2f, chevCy + 3.8f), ui.brush, 1.6f, dnsStrokeRound_);
                ui.rt->SetTransform(prevXf);
                ui.rt->SetAntialiasMode(prevAA);
            }

            // Small blue dot when group is collapsed and contains an active optimization/item
            bool groupHasActive = false;
            if (!isExpanded) {
                for (int k = 0; k < grp.count; ++k) {
                    if (isItemActiveDot(grp.items[k])) {
                        groupHasActive = true;
                        break;
                    }
                }
            }
            const float textRight = groupHasActive ? (hr.right - 20.0f) : (hr.right - 8.0f);
            draw::DrawTextEllipsis(
                ui,
                grp.title,
                hdrFont,
                D2D1::RectF(hr.left + 26.0f, hr.top, (std::max)(hr.left + 40.0f, textRight), hr.bottom),
                (isExpanded || hdrHovered) ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
            if (groupHasActive) {
                draw::FillCircle(ui, hr.right - 11.0f, chevCy, 3.2f, pal.accent);
            }
        }

        // Group child items with smooth PushAxisAlignedClip accordion + staggered fade/slide
        if (prog > 0.005f) {
            const D2D1_RECT_F& gClip = m.sidebarGroupClipRects[g];
            if (gClip.bottom > m.sidebarScrollViewport.top && gClip.top < m.sidebarScrollViewport.bottom) {
                ui.rt->PushAxisAlignedClip(gClip, D2D1_ANTIALIAS_MODE_ALIASED);

                // Sliding active pill inside the active group
                if (g == activeGroup) {
                    const D2D1_RECT_F& activeR = m.sidebarGroupRects[activeIdx];
                    const float pillTop = sidebarAnimating_
                        ? (std::clamp)(sidebarPillCurrentY_, gClip.top, (std::max)(gClip.top, gClip.bottom - kSidebarChildItemH))
                        : activeR.top;
                    const D2D1_RECT_F pillR = D2D1::RectF(activeR.left, pillTop, activeR.right, pillTop + kSidebarChildItemH);
                    draw::FillRoundRect(ui, pillR, 9.0f, pal.accentSoftBg);

                    const float stretch = (std::min)(4.0f, std::fabs(sidebarPillTargetY_ - pillTop) * 0.03f);
                    const float barH = 18.0f + stretch;
                    const float pillCy = pillTop + kSidebarChildItemH * 0.5f;
                    draw::FillRoundRect(
                        ui,
                        D2D1::RectF(pillR.left + 3.0f, pillCy - barH * 0.5f, pillR.left + 6.0f, pillCy + barH * 0.5f),
                        1.5f,
                        pal.accent
                    );
                }

                for (int k = 0; k < grp.count; ++k) {
                    const int i = grp.items[k];
                    const float staggerDelay = static_cast<float>(k) * 0.08f;
                    const float localT = (std::clamp)((prog - staggerDelay) / (1.0f - staggerDelay), 0.0f, 1.0f);
                    const float itemOffsetY = -6.0f * (1.0f - localT);
                    const D2D1_RECT_F& baseR = m.sidebarGroupRects[i];
                    const D2D1_RECT_F r = D2D1::RectF(baseR.left, baseR.top + itemOffsetY, baseR.right, baseR.bottom + itemOffsetY);

                    if (r.bottom < m.sidebarScrollViewport.top - 4.0f || r.top > m.sidebarScrollViewport.bottom + 4.0f) {
                        continue;
                    }

                    const bool isActive = (i == activeIdx);
                    const bool isHovered = (!isActive && hover_.kind == HitKind::SidebarGroup && hover_.index == i);
                    if (isHovered) {
                        draw::FillRoundRect(ui, r, 9.0f, Theme::WithAlpha(Theme::BG_CARD_TINT, localT));
                    }

                    const D2D1_COLOR_F iconCol = Theme::WithAlpha(
                        (isActive || isHovered) ? pal.accentText : Theme::DOCK_ICON_INACTIVE, localT);
                    const D2D1_COLOR_F textCol = Theme::WithAlpha(
                        (isActive || isHovered) ? pal.accentText : Theme::TEXT_PRIMARY, localT);

                    const float cy = (r.top + r.bottom) * 0.5f;
                    const float icx = r.left + 21.0f;
                    if (i == kSidebarKeyRemapIndex) {
                        const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, iconCol);
                        if (col.a > 0.001f) {
                            ui.brush->SetColor(col);
                            const D2D1_RECT_F kb = D2D1::RectF(icx - 7.5f, cy - 4.8f, icx + 7.5f, cy + 4.8f);
                            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(kb, 2.0f, 2.0f), ui.brush, 1.35f, dnsStrokeRound_);
                            ui.rt->DrawLine(D2D1::Point2F(icx - 4.2f, cy - 1.5f), D2D1::Point2F(icx - 2.6f, cy - 1.5f), ui.brush, 1.2f, dnsStrokeRound_);
                            ui.rt->DrawLine(D2D1::Point2F(icx - 0.8f, cy - 1.5f), D2D1::Point2F(icx + 0.8f, cy - 1.5f), ui.brush, 1.2f, dnsStrokeRound_);
                            ui.rt->DrawLine(D2D1::Point2F(icx + 2.6f, cy - 1.5f), D2D1::Point2F(icx + 4.2f, cy - 1.5f), ui.brush, 1.2f, dnsStrokeRound_);
                            ui.rt->DrawLine(D2D1::Point2F(icx - 3.6f, cy + 1.8f), D2D1::Point2F(icx + 3.6f, cy + 1.8f), ui.brush, 1.25f, dnsStrokeRound_);
                        }
                    } else if (i == kSidebarHyperCoreIndex && geoSidebarHyperCore_) {
                        const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, iconCol);
                        if (col.a > 0.001f) {
                            D2D1_MATRIX_3X2_F prevXf{};
                            ui.rt->GetTransform(&prevXf);
                            const D2D1_ANTIALIAS_MODE prevAA = ui.rt->GetAntialiasMode();
                            ui.rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                            ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(icx, cy) * prevXf);
                            ui.brush->SetColor(col);
                            ui.rt->DrawGeometry(geoSidebarHyperCore_, ui.brush, 1.45f, dnsStrokeRound_);
                            ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 1.15f, 1.15f), ui.brush);
                            ui.rt->SetTransform(prevXf);
                            ui.rt->SetAntialiasMode(prevAA);
                        }
                    } else if (i == kSidebarSpeedTestIndex && geoSidebarSpeedo_) {
                        const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, iconCol);
                        if (col.a > 0.001f) {
                            D2D1_MATRIX_3X2_F prevXf{};
                            ui.rt->GetTransform(&prevXf);
                            const D2D1_ANTIALIAS_MODE prevAA = ui.rt->GetAntialiasMode();
                            ui.rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                            ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(icx, cy) * prevXf);
                            ui.brush->SetColor(col);
                            ui.rt->DrawGeometry(geoSidebarSpeedo_, ui.brush, 1.45f, dnsStrokeRound_);
                            ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 1.0f), 1.25f, 1.25f), ui.brush);
                            ui.rt->SetTransform(prevXf);
                            ui.rt->SetAntialiasMode(prevAA);
                        }
                    } else if (i == kSidebarDuplicateFinderIndex) {
                        const D2D1_COLOR_F col = draw::ApplyContentAlpha(ui, iconCol);
                        if (col.a > 0.001f) {
                            ui.brush->SetColor(col);
                            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(icx - 5.5f, cy - 6.0f, icx + 1.5f, cy + 3.0f), 1.5f, 1.5f), ui.brush, 1.4f);
                            ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(icx - 1.5f, cy - 3.0f, icx + 5.5f, cy + 6.0f), 1.5f, 1.5f), ui.brush, 1.4f);
                        }
                    } else {
                        const D2D1_RECT_F iconR = D2D1::RectF(r.left + 13.0f, cy - 8.0f, r.left + 29.0f, cy + 8.0f);
                        icons::DrawTweakIcon(ui, kSidebarIcons[i], iconR, iconCol, 1.6f);
                    }

                    const bool isHyperCoreUnsaved = (i == kSidebarHyperCoreIndex && hyperCoreSubView_.HasUnsavedDraftChanges());
                    const bool isHyperCoreOn = (i == kSidebarHyperCoreIndex && hyperCoreSubView_.IsActive());
                    const int gIdx = SidebarIndexToGroupIndex(i);
                    const int sidebarNewCount = (gIdx >= 0 && gIdx < kGroupCount) ? groupNewCounts_[static_cast<size_t>(gIdx)] : 0;
                    const bool isDiagPageNew =
                        (i == kSidebarHealthIndex && newItemIds_.find("page_health_check") != newItemIds_.end()) ||
                        (i == kSidebarInventoryIndex && newItemIds_.find("page_hardware_inventory") != newItemIds_.end());
                    const bool hasActiveDot = isItemActiveDot(i);

                    float textRight = hasActiveDot ? (r.right - 20.0f) : (r.right - 7.0f);
                    if (isDiagPageNew) {
                        const float badgeW = (std::clamp)(MeasureBadgeWidth(ui, L"Mới", 32.0f), 32.0f, 40.0f);
                        const float badgeRight = r.right - 6.0f;
                        const D2D1_RECT_F nbRect = D2D1::RectF(badgeRight - badgeW, cy - 8.0f, badgeRight, cy + 8.0f);
                        draw::FillRoundRect(ui, nbRect, 8.0f, Theme::WithAlpha(Theme::W54_NEW_BG, localT));
                        draw::DrawRoundRect(ui, nbRect, 8.0f, Theme::WithAlpha(Theme::W54_NEW_BORDER, localT), 1.0f);
                        draw::DrawTextClipped(ui, L"Mới", ui.fontBadge, nbRect, Theme::WithAlpha(Theme::W54_NEW_TEXT, localT),
                                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                        textRight = nbRect.left - 5.0f;
                    } else if (sidebarNewCount > 0) {
                        const std::wstring cntStr = std::to_wstring(sidebarNewCount);
                        const float badgeW = (std::clamp)(MeasureBadgeWidth(ui, cntStr, 22.0f) + 6.0f, 24.0f, 38.0f);
                        const float badgeRight = hasActiveDot ? (r.right - 20.0f) : (r.right - 6.0f);
                        const D2D1_RECT_F nbRect = D2D1::RectF(badgeRight - badgeW, cy - 8.0f, badgeRight, cy + 8.0f);
                        draw::FillRoundRect(ui, nbRect, 8.0f, Theme::WithAlpha(Theme::W54_NEW_BG, localT));
                        draw::DrawRoundRect(ui, nbRect, 8.0f, Theme::WithAlpha(Theme::W54_NEW_BORDER, localT), 1.0f);
                        draw::FillCircle(ui, nbRect.left + 6.5f, cy, 2.5f, Theme::WithAlpha(Theme::W54_NEW_DOT, localT));
                        draw::DrawTextClipped(ui, cntStr, ui.fontBadge,
                                              D2D1::RectF(nbRect.left + 10.5f, nbRect.top, nbRect.right - 4.0f, nbRect.bottom),
                                              Theme::WithAlpha(Theme::W54_NEW_TEXT, localT),
                                              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                        textRight = nbRect.left - 5.0f;
                    }

                    draw::DrawTextEllipsis(
                        ui,
                        kSidebarLabels[i],
                        isActive ? itemActiveFont : itemFont,
                        D2D1::RectF(r.left + 35.0f, r.top, (std::max)(r.left + 48.0f, textRight), r.bottom),
                        textCol,
                        DWRITE_TEXT_ALIGNMENT_LEADING,
                        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                    );

                    if (isHyperCoreUnsaved) {
                        draw::FillCircle(ui, r.right - 11.0f, cy, 5.5f, Theme::WithAlpha(Theme::SIDEBAR_ACTIVE_DOT, 0.22f * localT));
                        draw::FillCircle(ui, r.right - 11.0f, cy, 3.5f, Theme::WithAlpha(Theme::SIDEBAR_ACTIVE_DOT, localT));
                    } else if (isHyperCoreOn) {
                        draw::FillCircle(ui, r.right - 11.0f, cy, 5.5f, Theme::WithAlpha(Theme::HC32_SIDEBAR_ACTIVE_DOT, 0.24f * localT));
                        draw::FillCircle(ui, r.right - 11.0f, cy, 3.5f, Theme::WithAlpha(Theme::HC32_SIDEBAR_ACTIVE_DOT, localT));
                    } else if (hasActiveDot) {
                        draw::FillCircle(ui, r.right - 11.0f, cy, 3.0f, Theme::WithAlpha(Theme::SIDEBAR_ACTIVE_DOT, localT));
                    }
                }

                ui.rt->PopAxisAlignedClip();
            }
        }
    }

    ui.rt->PopAxisAlignedClip();

    // Compact bottom status section anchored at bottom of Sidebar
    draw::DrawLine(
        ui,
        card.left + 12.0f,
        m.sidebarDividerY,
        card.right - 12.0f,
        m.sidebarDividerY,
        Theme::DIVIDER_SOFT,
        1.0f
    );

    const float ix = card.left + 14.0f;
    const float ir = card.right - 14.0f;
    draw::DrawTextClipped(
        ui,
        L"Trạng thái máy",
        ui.fontBadge,
        D2D1::RectF(ix, m.sidebarDividerY + 6.0f, ir, m.sidebarDividerY + 23.0f),
        Theme::SIDEBAR_LABEL,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    draw::DrawTextEllipsis(
        ui,
        sidebarStatusText_,
        ui.fontCardTitle,
        D2D1::RectF(ix, m.sidebarDividerY + 23.0f, ir, m.sidebarDividerY + 43.0f),
        Theme::TITLE_GENZ,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // Slim 5px rounded progress bar (cached gradient brush)
    const D2D1_RECT_F& trk = m.sidebarProgressTrack;
    draw::FillRoundRect(ui, trk, 2.5f, Theme::SIDEBAR_PROGRESS_TRACK);
    if (totalCount_ > 0 && activeCount_ > 0) {
        const float ratio = (std::clamp)(
            static_cast<float>(activeCount_) / static_cast<float>(totalCount_),
            0.0f,
            1.0f
        );
        const float fillW = (std::max)(5.0f, (trk.right - trk.left) * ratio);
        const D2D1_RECT_F fillR = D2D1::RectF(trk.left, trk.top, (std::min)(trk.right, trk.left + fillW), trk.bottom);
        FillRoundRectCached(ui, brProgressFill_, fillR, 2.5f, Theme::BTN_PRIMARY_TOP);
    }
}

void TweaksView::RenderRightHeader(const UiResources& ui, const LayoutMetrics& m) const {
    const int gIdx = (std::clamp)(static_cast<int>(activeGroup_), 0, kGroupCount - 1);
    const float rx0 = m.rightHeaderRect.left;
    const float rx1 = m.rightHeaderRect.right;
    const float topY = m.rightHeaderRect.top;
    const float botY = m.rightHeaderRect.bottom;

    // Large crisp Gen Z title + optional "N mới" badge + adaptive hardware pill right beside it
    const std::wstring_view title = (newOnlyFilter_ && visibleNewTweakCount_ > 0)
        ? std::wstring_view(L"Mục mới cập nhật")
        : kGroupHeaderTitles[gIdx];
    const float titleW = (std::max)(140.0f, draw::MeasureTextWidth(ui, title, ui.fontTitle, 300.0f) + 6.0f);
    const D2D1_RECT_F titleR = D2D1::RectF(rx0, topY, (std::min)(rx0 + titleW, rx1), botY);
    draw::DrawTextEllipsis(
        ui,
        title,
        ui.fontTitle,
        titleR,
        Theme::TITLE_GENZ,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    float headerPillX = titleR.right + 10.0f;
    const int headerNewCount = (newOnlyFilter_ && visibleNewTweakCount_ > 0)
        ? visibleNewTweakCount_
        : groupNewCounts_[static_cast<size_t>(gIdx)];
    if (headerNewCount > 0 && headerPillX + 52.0f <= rx1) {
        const std::wstring newTag = std::to_wstring(headerNewCount) + L" mới";
        const float pillH = 22.0f;
        const float pillTop = topY + (kRightHeaderH - pillH) * 0.5f;
        const float pillW = (std::min)(rx1 - headerPillX, MeasureBadgeWidth(ui, newTag, 48.0f) + 12.0f);
        const D2D1_RECT_F newPillR = D2D1::RectF(headerPillX, pillTop, headerPillX + pillW, pillTop + pillH);
        const float nCy = (newPillR.top + newPillR.bottom) * 0.5f;
        draw::FillRoundRect(ui, newPillR, pillH * 0.5f, Theme::W54_NEW_BG);
        draw::DrawRoundRect(ui, newPillR, pillH * 0.5f, Theme::W54_NEW_BORDER, 1.0f);
        draw::FillCircle(ui, newPillR.left + 9.0f, nCy, 3.0f, Theme::W54_NEW_DOT);
        draw::DrawTextClipped(
            ui,
            newTag,
            ui.fontBadge,
            D2D1::RectF(newPillR.left + 15.0f, newPillR.top, newPillR.right - 7.0f, newPillR.bottom),
            Theme::W54_NEW_TEXT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        headerPillX = newPillR.right + 8.0f;
    }

    if (activeGroup_ == TweakMainGroup::Network) {
        const std::wstring hwBadgeStorage = !hwProfileBadge_.empty()
            ? hwProfileBadge_
            : HardwareProfileDetector::ProfileDisplayBadge(hwMachineProfile_);
        const std::wstring_view hwBadge(hwBadgeStorage);
        const float pillX = headerPillX;
        if (pillX + 96.0f <= rx1) {
            const float pillH = 24.0f;
            const float pillTop = topY + (kRightHeaderH - pillH) * 0.5f;
            const float pillW = (std::min)(rx1 - pillX, MeasureBadgeWidth(ui, hwBadge, 96.0f) + 20.0f);
            const D2D1_RECT_F pillR = D2D1::RectF(pillX, pillTop, pillX + pillW, pillTop + pillH);
            const float pCy = (pillR.top + pillR.bottom) * 0.5f;
            if (hwNetDriverLocked_) {
                draw::FillRoundRect(ui, pillR, pillH * 0.5f, Theme::LOCK36_PILL_BG);
                draw::DrawRoundRect(ui, pillR, pillH * 0.5f, Theme::BORDER_DEFAULT, 1.0f);
                icons::DrawLockMini(
                    ui,
                    D2D1::RectF(pillR.left + 8.0f, pCy - 5.5f, pillR.left + 19.0f, pCy + 5.5f),
                    Theme::LOCK36_PILL_TEXT
                );
                draw::DrawTextEllipsis(
                    ui,
                    hwBadge,
                    ui.fontBadge,
                    D2D1::RectF(pillR.left + 22.0f, pillR.top, pillR.right - 9.0f, pillR.bottom),
                    Theme::LOCK36_PILL_TEXT,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
            } else {
                draw::FillRoundRect(ui, pillR, pillH * 0.5f, Theme::STATUS_OK_BG);
                draw::DrawRoundRect(ui, pillR, pillH * 0.5f, Theme::BTN_OK_BORDER, 1.0f);
                draw::FillCircle(ui, pillR.left + 11.0f, pCy, 3.0f, Theme::VSS36_OK_DOT);
                draw::DrawTextEllipsis(
                    ui,
                    hwBadge,
                    ui.fontBadge,
                    D2D1::RectF(pillR.left + 19.0f, pillR.top, pillR.right - 9.0f, pillR.bottom),
                    Theme::STATUS_OK,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
            }
        }
    } else if (activeGroup_ == TweakMainGroup::Hardware && hardwareSubIdx_ == 2 && !ramChannelBadge_.empty()) {
        float pillX = headerPillX;
        const float pillH = 24.0f;
        const float pillTop = topY + (kRightHeaderH - pillH) * 0.5f;
        if (pillX + 80.0f <= rx1) {
            const float ramPillW = (std::min)(rx1 - pillX, MeasureBadgeWidth(ui, ramChannelBadge_, 92.0f) + 8.0f);
            const D2D1_RECT_F ramPillR = D2D1::RectF(pillX, pillTop, pillX + ramPillW, pillTop + pillH);
            draw::DrawPastelBadge(
                ui,
                ramPillR,
                ramChannelBadge_,
                Theme::HEADER_PILL_BG,
                Theme::PILL_HW_BORDER,
                Theme::PILL_HW_TEXT,
                pillH * 0.5f
            );
            pillX = ramPillR.right + 8.0f;
        }
        if (!adaptivePillText_.empty() && pillX + 90.0f <= rx1) {
            const float pillW = (std::min)(rx1 - pillX, MeasureBadgeWidth(ui, adaptivePillText_, 76.0f) + 6.0f);
            const D2D1_RECT_F pillR = D2D1::RectF(pillX, pillTop, pillX + pillW, pillTop + pillH);
            draw::DrawPastelBadge(
                ui,
                pillR,
                adaptivePillText_,
                Theme::HEADER_PILL_BG,
                Theme::PILL_HW_BORDER,
                Theme::PILL_HW_TEXT,
                pillH * 0.5f
            );
        }
    } else if (!adaptivePillText_.empty()) {
        const float pillX = headerPillX;
        if (pillX + 72.0f <= rx1) {
            const float pillH = 24.0f;
            const float pillTop = topY + (kRightHeaderH - pillH) * 0.5f;
            const float pillW = (std::min)(rx1 - pillX, MeasureBadgeWidth(ui, adaptivePillText_, 76.0f) + 6.0f);
            const D2D1_RECT_F pillR = D2D1::RectF(pillX, pillTop, pillX + pillW, pillTop + pillH);
            draw::DrawPastelBadge(
                ui,
                pillR,
                adaptivePillText_,
                Theme::HEADER_PILL_BG,
                Theme::PILL_HW_BORDER,
                Theme::PILL_HW_TEXT,
                pillH * 0.5f
            );
        }
    }
}

void TweaksView::RenderToolbar(const UiResources& ui, const LayoutMetrics& m) const {
    const int gIdx = (std::clamp)(static_cast<int>(activeGroup_), 0, kGroupCount - 1);

    // Bottom 1px divider spanning the unified toolbar
    const float divY = m.toolbarRect.bottom - 0.5f;
    draw::DrawLine(ui, m.toolbarRect.left, divY, m.toolbarRect.right, divY, Theme::DIVIDER_SOFT, 1.0f);

    // Left: Clean pill/segmented sub-tabs (no numeric counts) OR clean subtitle
    if (m.hasSubTabs) {
        const auto& pal = Theme::GetActiveTheme();
        const int activeIdx = GetActiveSubTabIndex();
        for (int i = 0; i < m.subTabCount; ++i) {
            const SubTabInfo& info = (activeGroup_ == TweakMainGroup::Overview)
                ? kOverviewSubTabs[i]
                : kHardwareSubTabs[i];

            const bool isActive = (i == activeIdx);
            const bool isHovered = (!isActive && hover_.kind == HitKind::SubTab && hover_.index == i);
            const D2D1_RECT_F pillR = D2D1::RectF(
                m.subTabRects[i].left,
                m.subTabRects[i].top + 6.0f,
                m.subTabRects[i].right,
                m.subTabRects[i].bottom - 10.0f
            );

            if (isActive) {
                draw::FillRoundRect(ui, pillR, 9.0f, pal.accentSoftBg);
                draw::DrawRoundRect(ui, pillR, 9.0f, pal.accent, 1.15f);
            } else if (isHovered) {
                draw::FillRoundRect(ui, pillR, 9.0f, Theme::BG_SURFACE_HOVER);
                draw::DrawRoundRect(ui, pillR, 9.0f, Theme::BORDER_ACTIVE, 1.0f);
            } else {
                draw::FillRoundRect(ui, pillR, 9.0f, Theme::BG_CARD);
                draw::DrawRoundRect(ui, pillR, 9.0f, Theme::BORDER_DEFAULT, 1.0f);
            }

            const D2D1_COLOR_F col = isActive
                ? pal.accentText
                : (isHovered ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY);

            draw::DrawTextClipped(
                ui,
                std::wstring(info.label),
                isActive ? ui.fontSmall : ui.fontBadge,
                pillR,
                col,
                DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        }

        // Smooth slim active indicator line aligned under active pill
        if (subTabCurW_ > 1.0f) {
            const D2D1_RECT_F underline = D2D1::RectF(
                subTabCurX_ + 8.0f,
                m.toolbarRect.bottom - 2.5f,
                subTabCurX_ + subTabCurW_ - 8.0f,
                m.toolbarRect.bottom
            );
            draw::FillRoundRect(ui, underline, 1.25f, pal.accent);
        }
    } else {
        const std::wstring_view subText = (busy_ && !busyText_.empty())
            ? std::wstring_view(busyText_)
            : kGroupHeaderSubtitles[gIdx];
        const float rightLimit = m.hasWifiApplyNowBtn
            ? m.wifiApplyNowBtnRect.left
            : (m.hasOpenWinSecBtn ? m.openWinSecBtnRect.left : m.searchRect.left);
        const float leftMaxX = (std::max)(m.toolbarRect.left + 120.0f, rightLimit - 12.0f);
        draw::DrawTextEllipsis(
            ui,
            subText,
            ui.fontSmall,
            D2D1::RectF(m.toolbarRect.left, m.toolbarRect.top, leftMaxX, m.toolbarRect.bottom - 3.0f),
            busy_ ? Theme::STATUS_WARN : Theme::HEADER_SUBTITLE,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // Optional confirmed button: "Áp dụng Wi-Fi ngay (~2s)" when net_wifi_adv_opt is active on Network group
    if (m.hasWifiApplyNowBtn) {
        draw::DrawSecondaryButton(
            ui,
            m.wifiApplyNowBtnRect,
            L"Áp dụng Wi-Fi ngay (~2s)",
            !AreBulkButtonsDisabled() && hover_.kind == HitKind::WifiApplyNowBtn,
            !AreBulkButtonsDisabled() && pressed_.kind == HitKind::WifiApplyNowBtn,
            10.0f
        );
    } else if (m.hasOpenWinSecBtn) {
        draw::DrawSecondaryButton(
            ui,
            m.openWinSecBtnRect,
            L"Mở Windows Security",
            hover_.kind == HitKind::OpenWinSecBtn,
            pressed_.kind == HitKind::OpenWinSecBtn,
            10.0f
        );
    }

    // Right: Search Box (190x34, static caret — ZERO blink timer!)
    const bool searchHover = (hover_.kind == HitKind::SearchBox || hover_.kind == HitKind::SearchClear);
    const D2D1_COLOR_F searchBorder = searchFocused_
        ? Theme::ACCENT_PRIMARY
        : (searchHover ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);
    draw::FillRoundRect(ui, m.searchRect, 10.0f, Theme::BG_CARD);
    draw::DrawRoundRect(ui, m.searchRect, 10.0f, searchBorder, 1.0f);

    const float scy = (m.searchRect.top + m.searchRect.bottom) * 0.5f;
    icons::DrawSearchGlass(
        ui,
        D2D1::RectF(m.searchRect.left + 9.0f, scy - 6.5f, m.searchRect.left + 22.0f, scy + 6.5f),
        Theme::TEXT_MUTED
    );

    const float textLeft = m.searchRect.left + 28.0f;
    const float textRight = searchQuery_.empty() ? (m.searchRect.right - 10.0f) : (m.searchClearRect.left - 3.0f);
    const D2D1_RECT_F textRect = D2D1::RectF(textLeft, m.searchRect.top, textRight, m.searchRect.bottom);

    if (searchQuery_.empty()) {
        draw::DrawTextEllipsis(
            ui,
            L"Tìm tối ưu hóa...",
            ui.fontSmall,
            textRect,
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    } else {
        draw::DrawTextClipped(
            ui,
            searchQuery_,
            ui.fontSmall,
            textRect,
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    if (searchFocused_) {
        const float measured = searchQuery_.empty()
            ? 0.0f
            : draw::MeasureTextWidth(ui, searchQuery_, ui.fontSmall, (std::max)(1.0f, textRight - textLeft));
        const float caretX = (std::min)(textRight - 2.0f, textLeft + measured + 1.0f);
        draw::DrawLine(
            ui,
            caretX,
            m.searchRect.top + 8.0f,
            caretX,
            m.searchRect.bottom - 8.0f,
            Theme::ACCENT_PRIMARY,
            1.4f
        );
    }

    if (!searchQuery_.empty()) {
        const bool clearHover = (hover_.kind == HitKind::SearchClear);
        if (clearHover) {
            draw::FillRoundRect(ui, m.searchClearRect, 6.0f, Theme::BG_SURFACE_HOVER);
        }
        DrawCloseGlyph(
            ui,
            (m.searchClearRect.left + m.searchClearRect.right) * 0.5f,
            (m.searchClearRect.top + m.searchClearRect.bottom) * 0.5f,
            clearHover ? Theme::TEXT_PRIMARY : Theme::TEXT_MUTED
        );
    }

    // Revert group button (34px height, 10px radius, white -> soft danger tint on hover)
    const D2D1_RECT_F& revR = m.revertGroupBtn;
    if (AreBulkButtonsDisabled()) {
        draw::FillRoundRect(ui, revR, 10.0f, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, revR, 10.0f, Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextClipped(
            ui,
            L"Khôi phục mục này",
            ui.fontSmall,
            revR,
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    } else {
        const bool hovered = (hover_.kind == HitKind::RevertGroupBtn);
        const bool pressed = (pressed_.kind == HitKind::RevertGroupBtn);
        const D2D1_COLOR_F bg = pressed
            ? Theme::DANGER_BTN_BG
            : (hovered ? Theme::STATUS_ERROR_BG : Theme::BG_CARD);
        const D2D1_COLOR_F bd = (hovered || pressed) ? Theme::DANGER_HOVER_BORDER : Theme::BORDER_DEFAULT;
        const D2D1_COLOR_F fg = (hovered || pressed) ? Theme::DANGER_BTN_TEXT : Theme::TEXT_SECONDARY;
        draw::FillRoundRect(ui, revR, 10.0f, bg);
        draw::DrawRoundRect(ui, revR, 10.0f, bd, 1.0f);
        draw::DrawTextClipped(
            ui,
            L"Khôi phục mục này",
            ui.fontSmall,
            revR,
            fg,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }
}

void TweaksView::RenderProcessStrip(const UiResources& ui, const LayoutMetrics& m) const {
    if (!m.hasProcessStrip) {
        return;
    }
    const D2D1_RECT_F& sr = m.processStripRect;
    draw::FillRoundRect(ui, sr, 11.0f, Theme::HEADER_PILL_BG);
    draw::DrawRoundRect(ui, sr, 11.0f, Theme::PILL_HW_BORDER, 1.0f);

    const float cy = (sr.top + sr.bottom) * 0.5f;
    const float maxContentX = m.procRefreshBtnRect.left - 10.0f;
    float x = sr.left + 12.0f;

    // Left: "Tiến trình Windows:" + Before -> After or Current count
    constexpr std::wstring_view kLabel = L"Tiến trình Windows:";
    const float labelW = (std::min)(124.0f, draw::MeasureTextWidth(ui, kLabel, ui.fontSmall, 130.0f) + 4.0f);
    draw::DrawTextClipped(
        ui,
        kLabel,
        ui.fontSmall,
        D2D1::RectF(x, sr.top, (std::min)(maxContentX, x + labelW), sr.bottom),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
    x += labelW + 4.0f;

    std::wstring mainVal;
    D2D1_COLOR_F mainCol = Theme::TEXT_PRIMARY;
    if (!hasProcessBreakdown_) {
        mainVal = L"Đang đo tiến trình nền...";
        mainCol = Theme::TEXT_MUTED;
    } else if (processBreakdown_.hasBaseline) {
        mainVal = L"Trước: " + std::to_wstring(processBreakdown_.baselineWindowsProcs) +
                  L" \u2192 Sau: " + std::to_wstring(processBreakdown_.windowsAndServiceProcs);
        if (processBreakdown_.windowsAndServiceProcs < processBreakdown_.baselineWindowsProcs) {
            mainCol = Theme::RISK49_SAFE_ACCENT;
        }
    } else {
        mainVal = L"Hiện tại: " + std::to_wstring(processBreakdown_.windowsAndServiceProcs) +
                  L" (trừ ứng dụng người dùng)";
    }

    if (x + 60.0f < maxContentX) {
        const float valW = (std::min)(maxContentX - x, draw::MeasureTextWidth(ui, mainVal, ui.fontCardTitle, 280.0f) + 6.0f);
        draw::DrawTextEllipsis(
            ui,
            mainVal,
            ui.fontCardTitle,
            D2D1::RectF(x, sr.top, x + valW, sr.bottom),
            mainCol,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        x += valW + 10.0f;
    }

    // Middle-left pills: Tiến trình nền (svchost) + Rác hãng đã tắt / đang chạy
    if (hasProcessBreakdown_) {
        constexpr float kPillH = 22.0f;
        const float pillTop = cy - kPillH * 0.5f;

        const std::wstring bgPillText =
            L"Tiến trình nền: " + std::to_wstring(processBreakdown_.svchostCount);
        const float bgPillW = MeasureBadgeWidth(ui, bgPillText, 92.0f) + 4.0f;
        if (x + bgPillW <= maxContentX) {
            const D2D1_RECT_F pillR = D2D1::RectF(x, pillTop, x + bgPillW, pillTop + kPillH);
            draw::DrawPastelBadge(
                ui,
                pillR,
                bgPillText,
                Theme::BG_CARD,
                Theme::BORDER_DEFAULT,
                Theme::TEXT_PRIMARY,
                kPillH * 0.5f
            );
            x = pillR.right + 8.0f;
        }

        const bool hasRunningOem = (processBreakdown_.oemBloatRunningCount > 0u);
        const std::wstring oemPillText = hasRunningOem
            ? (L"Rác hãng đang chạy: " + std::to_wstring(processBreakdown_.oemBloatRunningCount))
            : (L"Rác hãng đã tắt: " + std::to_wstring(processBreakdown_.stoppedOemCount));
        const float oemPillW = MeasureBadgeWidth(ui, oemPillText, 96.0f) + 4.0f;
        if (x + oemPillW <= maxContentX) {
            const D2D1_RECT_F pillR = D2D1::RectF(x, pillTop, x + oemPillW, pillTop + kPillH);
            draw::DrawPastelBadge(
                ui,
                pillR,
                oemPillText,
                hasRunningOem ? Theme::RISK49_WARN_BG : Theme::RISK49_SAFE_BG,
                hasRunningOem ? Theme::RISK49_WARN_BORDER : Theme::RISK49_SAFE_BORDER,
                hasRunningOem ? Theme::RISK49_WARN_ACCENT : Theme::RISK49_SAFE_ACCENT,
                kPillH * 0.5f
            );
        }
    }

    // Right: compact secondary button "Đo lại"
    draw::DrawSecondaryButton(
        ui,
        m.procRefreshBtnRect,
        L"Đo lại",
        hover_.kind == HitKind::ProcRefreshBtn,
        pressed_.kind == HitKind::ProcRefreshBtn,
        8.0f
    );
}

void TweaksView::RenderWhatsNewBanner(const UiResources& ui, const LayoutMetrics& m) const {
    if (!m.hasWhatsNewBanner) {
        return;
    }
    const D2D1_RECT_F& bar = m.whatsNewBannerRect;
    draw::FillRoundRect(ui, bar, 10.0f, Theme::W53_BANNER_BG);
    draw::DrawRoundRect(ui, bar, 10.0f, Theme::W53_BANNER_BORDER, 1.0f);

    // Crisp left vertical accent bar (ZERO neon, ZERO PushLayer)
    const D2D1_RECT_F accentStrip = D2D1::RectF(
        bar.left + 4.0f,
        bar.top + 8.0f,
        bar.left + 7.5f,
        bar.bottom - 8.0f
    );
    draw::FillRoundRect(ui, accentStrip, 1.75f, Theme::W53_BANNER_ACCENT);

    const float textLeft = bar.left + 16.0f;
    const float textRight = (std::max)(textLeft + 80.0f, m.bannerViewNewBtnRect.left - 12.0f);
    draw::DrawTextEllipsis(
        ui,
        whatsNewBannerTitle_,
        ui.fontCardTitle,
        D2D1::RectF(textLeft, bar.top + 7.0f, textRight, bar.top + 28.0f),
        Theme::W53_BANNER_ACCENT,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false
    );
    if (!whatsNewBannerDetail_.empty()) {
        draw::DrawTextEllipsis(
            ui,
            whatsNewBannerDetail_,
            ui.fontSmall,
            D2D1::RectF(textLeft, bar.top + 28.0f, textRight, bar.bottom - 6.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false
        );
    }

    // Primary pill button: "Xem mục mới"
    const bool viewHov = (hover_.kind == HitKind::BannerViewNewBtn);
    const bool viewPrs = (pressed_.kind == HitKind::BannerViewNewBtn);
    const D2D1_COLOR_F viewBg = viewPrs
        ? Theme::BTN_PRIMARY_PRESSED_TOP
        : (viewHov ? Theme::BTN_PRIMARY_HOVER_TOP : Theme::W53_BANNER_ACCENT);
    draw::FillRoundRect(ui, m.bannerViewNewBtnRect, 8.0f, viewBg);
    draw::DrawTextClipped(
        ui,
        L"Xem mục mới",
        ui.fontBadge,
        m.bannerViewNewBtnRect,
        Theme::TEXT_ON_ACCENT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // Secondary pill button: "Đã hiểu"
    const bool disHov = (hover_.kind == HitKind::BannerDismissBtn);
    const bool disPrs = (pressed_.kind == HitKind::BannerDismissBtn);
    draw::FillRoundRect(
        ui,
        m.bannerDismissBtnRect,
        8.0f,
        disPrs ? Theme::BG_SURFACE_HOVER : (disHov ? Theme::BG_CARD : Theme::WithAlpha(Theme::BG_CARD, 0.88f))
    );
    draw::DrawRoundRect(ui, m.bannerDismissBtnRect, 8.0f, Theme::W53_BANNER_BORDER, 1.0f);
    draw::DrawTextClipped(
        ui,
        L"Đã hiểu",
        ui.fontBadge,
        m.bannerDismissBtnRect,
        Theme::W53_BANNER_ACCENT,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
}

void TweaksView::RenderNewFilterStrip(const UiResources& ui, const LayoutMetrics& m) const {
    if (!m.hasNewFilterStrip || visibleNewTweakCount_ <= 0) {
        return;
    }

    // Toggle pill button: "Chỉ hiện mục Mới (N)"
    const D2D1_RECT_F& fBtn = m.newOnlyFilterBtnRect;
    const bool fHov = (hover_.kind == HitKind::NewOnlyFilterBtn);
    const bool fActive = newOnlyFilter_;
    const D2D1_COLOR_F fBg = fActive
        ? Theme::W54_NEW_BG
        : (fHov ? Theme::BG_SURFACE_HOVER : Theme::BG_CARD);
    const D2D1_COLOR_F fBd = fActive
        ? Theme::W54_NEW_BORDER
        : (fHov ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);
    const D2D1_COLOR_F fFg = fActive ? Theme::W54_NEW_TEXT : Theme::TEXT_SECONDARY;
    const float fCy = (fBtn.top + fBtn.bottom) * 0.5f;

    draw::FillRoundRect(ui, fBtn, 8.0f, fBg);
    draw::DrawRoundRect(ui, fBtn, 8.0f, fBd, 1.0f);
    draw::FillCircle(ui, fBtn.left + 11.0f, fCy, 3.0f, Theme::W54_NEW_DOT);

    const std::wstring filterLabel = L"Chỉ hiện mục Mới (" + std::to_wstring(visibleNewTweakCount_) + L")";
    draw::DrawTextEllipsis(
        ui,
        filterLabel,
        ui.fontBadge,
        D2D1::RectF(fBtn.left + 19.0f, fBtn.top, fBtn.right - 8.0f, fBtn.bottom),
        fFg,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false
    );

    // Compact button: "Đánh dấu đã xem tất cả"
    if (m.markAllNewSeenBtnRect.right > m.markAllNewSeenBtnRect.left) {
        const D2D1_RECT_F& mBtn = m.markAllNewSeenBtnRect;
        const bool mHov = (hover_.kind == HitKind::MarkAllNewSeenBtn);
        const bool mPrs = (pressed_.kind == HitKind::MarkAllNewSeenBtn);
        draw::FillRoundRect(
            ui,
            mBtn,
            8.0f,
            mPrs ? Theme::BG_SURFACE_HOVER : (mHov ? Theme::BG_CARD_TINT : Theme::BG_CARD)
        );
        draw::DrawRoundRect(ui, mBtn, 8.0f, mHov ? Theme::W54_NEW_BORDER : Theme::BORDER_DEFAULT, 1.0f);
        draw::DrawTextEllipsis(
            ui,
            L"Đánh dấu đã xem tất cả",
            ui.fontBadge,
            D2D1::RectF(mBtn.left + 8.0f, mBtn.top, mBtn.right - 8.0f, mBtn.bottom),
            mHov ? Theme::W54_NEW_TEXT : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false
        );

        if (fActive && mBtn.right + 120.0f < m.newFilterStripRect.right) {
            draw::DrawTextEllipsis(
                ui,
                L"Đang lọc tất cả mục Mới trên mọi nhóm",
                ui.fontBadge,
                D2D1::RectF(mBtn.right + 12.0f, m.newFilterStripRect.top, m.newFilterStripRect.right - 4.0f, m.newFilterStripRect.bottom),
                Theme::W53_BANNER_ACCENT,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                false
            );
        }
    }
}

void TweaksView::RenderSafetyNoticeBar(const UiResources& ui, const LayoutMetrics& m) const {
    if (!m.hasSafetyNoticeBar) {
        return;
    }
    const D2D1_RECT_F& bar = m.safetyNoticeBarRect;
    draw::FillRoundRect(ui, bar, 9.0f, Theme::W53_CORP_BG);
    draw::DrawRoundRect(ui, bar, 9.0f, Theme::W53_CORP_BORDER, 1.0f);

    std::wstring msg;
    if (legacyRiskyCount_ > 0) {
        msg = L"Phát hiện " + std::to_wstring(legacyRiskyCount_) +
              L" tinh chỉnh đang bật có thể ảnh hưởng ổn định.";
        if (corporateManagedBanner_) {
            msg += L" (Máy do công ty quản lý)";
        }
    } else {
        msg = L"Máy do công ty quản lý, chính sách tổ chức có thể ghi đè một số tinh chỉnh.";
    }

    const float textRight = (legacyRiskyCount_ > 0)
        ? (m.safetyNoticeActionRect.left - 10.0f)
        : (m.safetyNoticeDismissRect.left - 10.0f);
    draw::DrawTextEllipsis(
        ui,
        msg,
        ui.fontSmall,
        D2D1::RectF(bar.left + 12.0f, bar.top, (std::max)(bar.left + 60.0f, textRight), bar.bottom),
        Theme::W53_CORP_TEXT,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false
    );

    if (legacyRiskyCount_ > 0) {
        const bool hov = (hover_.kind == HitKind::SafetyNoticeActionBtn);
        draw::FillRoundRect(
            ui,
            m.safetyNoticeActionRect,
            7.0f,
            hov ? Theme::BG_CARD : Theme::WithAlpha(Theme::BG_CARD, 0.85f)
        );
        draw::DrawRoundRect(ui, m.safetyNoticeActionRect, 7.0f, Theme::W53_CORP_BORDER, 1.0f);
        draw::DrawTextClipped(
            ui,
            L"Xem và khôi phục",
            ui.fontBadge,
            m.safetyNoticeActionRect,
            Theme::W53_CORP_TEXT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // Dismiss button: "Ẩn ×" (persists fingerprint to config/banner_dismissed.txt)
    {
        const bool disHov = (hover_.kind == HitKind::SafetyNoticeDismissBtn);
        draw::FillRoundRect(
            ui,
            m.safetyNoticeDismissRect,
            7.0f,
            disHov ? Theme::BG_CARD : Theme::WithAlpha(Theme::BG_CARD, 0.65f)
        );
        draw::DrawRoundRect(ui, m.safetyNoticeDismissRect, 7.0f, Theme::W53_CORP_BORDER, 1.0f);
        draw::DrawTextClipped(
            ui,
            L"Ẩn ×",
            ui.fontBadge,
            m.safetyNoticeDismissRect,
            Theme::W53_CORP_TEXT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }
}

void TweaksView::RenderCardGrid(const UiResources& ui, const LayoutMetrics& m) const {
    ui.rt->PushAxisAlignedClip(m.gridViewport, D2D1_ANTIALIAS_MODE_ALIASED);

    if (filteredIndices_.empty()) {
        draw::DrawTextClipped(
            ui,
            L"Không tìm thấy tối ưu hóa phù hợp với bộ lọc hiện tại.",
            ui.fontBody,
            D2D1::RectF(
                m.gridViewport.left,
                m.gridViewport.top + 24.0f,
                m.gridViewport.right,
                m.gridViewport.top + 80.0f
            ),
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        ui.rt->PopAxisAlignedClip();
        return;
    }

    // Lazily maintain CardLayoutCache keyed by filteredIndices_ count & column width
    if (cardLayoutCache_.size() != filteredIndices_.size() || std::fabs(cachedLayoutColW_ - m.colWidth) > 0.5f) {
        cardLayoutCache_.clear();
        cardLayoutCache_.resize(filteredIndices_.size());
        cachedLayoutColW_ = m.colWidth;
    }

    // Draw only visible rows directly using cached IDWriteTextLayout* and cached brushes.
    // Eliminates the full-window offscreen bitmap rebuild hitch when crossing cache boundaries.
    const float scrollY = scroll_.SnappedY(ui.dpiScale);
    const float vpH = (std::max)(1.0f, m.gridViewport.bottom - m.gridViewport.top);
    const draw::ScopedScrollTextMode scrollMode(ui, scroll_.IsAnimating());
    const UiResources scrollUi = scrollMode.MakeUi(ui);
    RenderCardGridRows(
        scrollUi, m, m.gridViewport.left, m.gridViewport.top, scrollY, scrollY + vpH,
        brCardOn_, brToggleOn_, brToggleOnHover_
    );
    ui.rt->PopAxisAlignedClip();
}

void TweaksView::RenderCardGridRows(const UiResources& scrollUi,
                                    const LayoutMetrics& m,
                                    float originX,
                                    float originY,
                                    float viewTopY,
                                    float viewBottomY,
                                    ID2D1LinearGradientBrush* cardOnBr,
                                    ID2D1LinearGradientBrush* toggleOnBr,
                                    ID2D1LinearGradientBrush* toggleOnHoverBr) const {
    const D2D1_DRAW_TEXT_OPTIONS layoutTextOpts =
        D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_NO_SNAP;
    const UiResources& ui = scrollUi;

    const float rowPitch = kCardHeight + kGridGap;
    const size_t totalRows = (filteredIndices_.size() + 1u) / 2u;
    const size_t firstRow = static_cast<size_t>((std::max)(0.0f, std::floor(viewTopY / rowPitch)));
    const size_t lastRow = (std::min)(
        totalRows,
        static_cast<size_t>(std::ceil(viewBottomY / rowPitch)) + 1u
    );

    for (size_t row = firstRow; row < lastRow; ++row) {
        for (size_t col = 0; col < 2u; ++col) {
            const size_t pos = row * 2u + col;
            if (pos >= filteredIndices_.size()) {
                break;
            }
            const TweakViewItem& item = items_[filteredIndices_[pos]];
            const float cardLeft = originX + static_cast<float>(col) * (m.colWidth + kGridGap);
            const float cardTop = originY + static_cast<float>(row) * rowPitch - viewTopY;
            const D2D1_RECT_F cardR = D2D1::RectF(cardLeft, cardTop, cardLeft + m.colWidth, cardTop + kCardHeight);
            const D2D1_RECT_F toggleR = ComputeToggleRect(cardR);
            const D2D1_RECT_F riskR = ComputeRiskPillRect(cardR, item);

            const bool isOn = item.active;
            const bool cardHovered = item.applicable &&
                (hover_.index == static_cast<int>(pos)) &&
                (hover_.kind == HitKind::CardBody || hover_.kind == HitKind::CardToggle || hover_.kind == HitKind::CardRiskPill);

            // Tactile Bento ON vs OFF card surface (cached gradient brush — ZERO per-frame alloc!)
            if (isOn) {
                FillRoundRectCached(scrollUi, cardOnBr, cardR, Theme::RADIUS_CARD, Theme::CARD_BENTO_ON_TOP);
                draw::DrawRoundRect(scrollUi, cardR, Theme::RADIUS_CARD, Theme::CARD_BENTO_ON_BORDER, 1.3f);
            } else {
                if (cardHovered) {
                    draw::FillRoundRect(scrollUi, cardR, Theme::RADIUS_CARD, Theme::CARD_BENTO_OFF_HOVER);
                    draw::DrawRoundRect(scrollUi, cardR, Theme::RADIUS_CARD, Theme::CARD_BENTO_OFF_HOVER_BORDER, 1.0f);
                } else {
                    draw::FillRoundRect(scrollUi, cardR, Theme::RADIUS_CARD, Theme::BG_CARD);
                    draw::DrawRoundRect(scrollUi, cardR, Theme::RADIUS_CARD, Theme::CARD_OFF_BORDER, 1.0f);
                }
            }

            // Wave 49: Crisp 3px vertical red accent strip inset along left edge for Cấp 3 Đỏ cards
            if (item.risk == TweakRisk::Advanced) {
                const D2D1_RECT_F redStrip = D2D1::RectF(
                    cardR.left + 2.0f,
                    cardR.top + 10.0f,
                    cardR.left + 5.0f,
                    cardR.bottom - 10.0f
                );
                draw::FillRoundRect(scrollUi, redStrip, 1.5f, Theme::RISK49_HIGH_STRIP);
            }

            const float ix = cardR.left + kCardPadX;
            const float ir = cardR.right - kCardPadX;
            const float iy = cardR.top + kCardPadY;

            // 1. Top Row: 30x30 (9px radius) Icon Box + Cached Title Layout + optional compat pill
            const D2D1_RECT_F iconBoxR = D2D1::RectF(ix, iy, ix + kIconBoxSize, iy + kIconBoxSize);
            draw::FillRoundRect(
                scrollUi,
                iconBoxR,
                9.0f,
                isOn ? Theme::CARD_ON_ICON_BG : Theme::CARD_OFF_ICON_BG
            );
            const D2D1_RECT_F iconInnerR = D2D1::RectF(
                iconBoxR.left + 6.5f,
                iconBoxR.top + 6.5f,
                iconBoxR.right - 6.5f,
                iconBoxR.bottom - 6.5f
            );
            const D2D1_COLOR_F iconStrokeCol = !item.applicable
                ? Theme::TEXT_MUTED
                : (isOn ? Theme::CARD_ON_ICON_STROKE : Theme::CARD_OFF_ICON_STROKE);
            icons::DrawTweakIcon(scrollUi, item.icon, iconInnerR, iconStrokeCol, 1.75f);

            CardTextLayoutEntry& cached = cardLayoutCache_[pos];
            float titleRight = ir;
            if (item.lockedOnCurrentHardware) {
                const std::wstring_view lockText = !item.hardwareLockBadge.empty()
                    ? std::wstring_view(item.hardwareLockBadge)
                    : std::wstring_view(L"Chỉ dành cho PC (LAN)");
                if (cached.badgePillW < 0.0f || cached.badgePillText != lockText) {
                    cached.badgePillText.assign(lockText);
                    cached.badgePillW = (std::min)(176.0f, MeasureBadgeWidth(scrollUi, lockText, 78.0f) + 16.0f);
                }
                const float pillW = cached.badgePillW;
                const D2D1_RECT_F pillR = D2D1::RectF(ir - pillW, iy + 5.0f, ir, iy + 25.0f);
                const float pCy = (pillR.top + pillR.bottom) * 0.5f;
                draw::FillRoundRect(scrollUi, pillR, Theme::RADIUS_BADGE, Theme::LOCK36_PILL_BG);
                draw::DrawRoundRect(scrollUi, pillR, Theme::RADIUS_BADGE, Theme::BORDER_DEFAULT, 1.0f);
                icons::DrawLockMini(
                    scrollUi,
                    D2D1::RectF(pillR.left + 6.0f, pCy - 5.5f, pillR.left + 17.0f, pCy + 5.5f),
                    Theme::LOCK36_PILL_TEXT
                );
                draw::DrawTextEllipsis(
                    scrollUi,
                    lockText,
                    scrollUi.fontBadge,
                    D2D1::RectF(pillR.left + 19.0f, pillR.top, pillR.right - 6.0f, pillR.bottom),
                    Theme::LOCK36_PILL_TEXT,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
                titleRight = pillR.left - 8.0f;
            } else if (!item.compatPill.empty() || !item.applicable) {
                const std::wstring_view badgeText = !item.compatPill.empty()
                    ? std::wstring_view(item.compatPill)
                    : std::wstring_view(L"Không áp dụng cho máy này");
                const float maxBadgeW = item.applicable ? 134.0f : 186.0f;
                if (cached.badgePillW < 0.0f || cached.badgePillText != badgeText) {
                    cached.badgePillText.assign(badgeText);
                    cached.badgePillW = (std::min)(maxBadgeW, MeasureBadgeWidth(scrollUi, badgeText, 44.0f) + (item.applicable ? 0.0f : 4.0f));
                }
                const float pillW = cached.badgePillW;
                const D2D1_RECT_F pillR = D2D1::RectF(ir - pillW, iy + 5.0f, ir, iy + 25.0f);
                D2D1_COLOR_F pBg = Theme::ACCENT_SOFT_BG;
                D2D1_COLOR_F pFg = Theme::ACCENT_TEXT;
                if (!item.applicable) {
                    pBg = Theme::BG_SURFACE_SUBTLE;
                    pFg = Theme::TEXT_MUTED;
                } else if (item.warnLowRam) {
                    pBg = Theme::STATUS_WARN_BG;
                    pFg = Theme::STATUS_WARN;
                }
                draw::DrawPastelBadge(scrollUi, pillR, badgeText, pBg, pFg, Theme::RADIUS_BADGE);
                titleRight = pillR.left - 8.0f;
            }

            const float titleLeft = iconBoxR.right + 10.0f;
            const float titleTop = iy + 3.0f;
            const bool showNewChip = IsItemNewQualifying(item);
            const float titleSpanW = titleRight - titleLeft;
            float titleMaxW = (std::max)(28.0f, titleSpanW);
            const float titleH = 24.0f;
            // Wave 53 Part B: Crisp "Mới" text chip directly after qualifying applicable tweak title (cached widths!)
            D2D1_RECT_F newChipRect{};
            bool hasNewChipRect = false;
            if (showNewChip && titleSpanW >= 84.0f) {
                if (cached.newChipW <= 0.5f || std::fabs(cached.titleSpanW - titleSpanW) > 0.5f) {
                    cached.newChipW = (std::clamp)(MeasureBadgeWidth(scrollUi, L"Mới", 36.0f), 36.0f, 48.0f);
                    const float maxTitleBeforeChip = (std::max)(28.0f, titleSpanW - cached.newChipW - 8.0f);
                    cached.rawTitleW = draw::MeasureTextWidth(scrollUi, item.title, scrollUi.fontCardTitle, maxTitleBeforeChip + 24.0f);
                    cached.titleSpanW = titleSpanW;
                }
                const float chipW = cached.newChipW;
                const float maxTitleBeforeChip = (std::max)(28.0f, titleSpanW - chipW - 8.0f);
                const float drawnTitleW = (std::min)(maxTitleBeforeChip, (cached.rawTitleW > 1.0f) ? cached.rawTitleW : maxTitleBeforeChip);
                const float chipLeft = (std::min)(titleRight - chipW, titleLeft + drawnTitleW + 7.0f);
                newChipRect = D2D1::RectF(chipLeft, iy + 5.5f, chipLeft + chipW, iy + 24.5f);
                titleMaxW = (std::max)(28.0f, chipLeft - 6.0f - titleLeft);
                hasNewChipRect = true;
            }

            const float descTop = iy + kIconBoxSize + 1.0f;
            const float descMaxW = (std::max)(20.0f, ir - ix);
            const float descH = (std::max)(12.0f, (riskR.top - 1.0f) - descTop);
            if (ui.dw && ui.fontCardTitle && (!cached.titleLayout || std::fabs(cached.titleMaxW - titleMaxW) > 0.5f)) {
                if (cached.titleLayout) {
                    cached.titleLayout->Release();
                    cached.titleLayout = nullptr;
                }
                if (SUCCEEDED(ui.dw->CreateTextLayout(
                        item.title.c_str(),
                        static_cast<UINT32>(item.title.size()),
                        ui.fontCardTitle,
                        titleMaxW,
                        titleH,
                        &cached.titleLayout)) && cached.titleLayout) {
                    cached.titleLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                    cached.titleLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                    cached.titleLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                    draw::ApplyEllipsisTrimming(ui.dw, cached.titleLayout);
                    cached.titleMaxW = titleMaxW;
                }
            }

            if (ui.dw && ui.fontSmall && (!cached.descLayout || std::fabs(cached.descMaxW - descMaxW) > 0.5f)) {
                if (cached.descLayout) {
                    cached.descLayout->Release();
                    cached.descLayout = nullptr;
                }
                if (SUCCEEDED(ui.dw->CreateTextLayout(
                        item.description.c_str(),
                        static_cast<UINT32>(item.description.size()),
                        ui.fontSmall,
                        descMaxW,
                        descH,
                        &cached.descLayout)) && cached.descLayout) {
                    cached.descLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                    cached.descLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                    cached.descLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                    draw::ApplyEllipsisTrimming(ui.dw, cached.descLayout);

                    // Clamp vertical multi-line overflow cleanly with "..." so 2-line cards never hard-clip at 100%-150% DPI
                    DWRITE_TEXT_METRICS tm{};
                    if (SUCCEEDED(cached.descLayout->GetMetrics(&tm)) && tm.height > descH + 1.0f && tm.lineCount >= 2u) {
                        std::vector<DWRITE_LINE_METRICS> lines(tm.lineCount);
                        UINT32 actualLines = 0;
                        if (SUCCEEDED(cached.descLayout->GetLineMetrics(lines.data(), tm.lineCount, &actualLines)) && actualLines >= 2u) {
                            const UINT32 safeLines = (std::min)(actualLines, tm.lineCount);
                            float accumH = 0.0f;
                            UINT32 fitLines = 0;
                            for (UINT32 li = 0; li < safeLines; ++li) {
                                if (fitLines > 0 && accumH + lines[li].height > descH + 1.5f) {
                                    break;
                                }
                                accumH += lines[li].height;
                                ++fitLines;
                            }
                            if (fitLines > 0 && fitLines < safeLines) {
                                UINT32 keepLen = 0;
                                for (UINT32 li = 0; li < fitLines; ++li) {
                                    keepLen += lines[li].length;
                                }
                                keepLen = (std::min)(keepLen, static_cast<UINT32>(item.description.size()));
                                while (keepLen > 0 && (item.description[keepLen - 1] == L' ' ||
                                                       item.description[keepLen - 1] == L'\n' ||
                                                       item.description[keepLen - 1] == L'\r')) {
                                    --keepLen;
                                }
                                if (keepLen > 2u) {
                                    std::wstring clipped = item.description.substr(0, keepLen);
                                    for (int attempt = 0; attempt < 6; ++attempt) {
                                        if (!clipped.empty() &&
                                            clipped.back() >= static_cast<wchar_t>(0xD800) &&
                                            clipped.back() <= static_cast<wchar_t>(0xDBFF)) {
                                            clipped.pop_back();
                                        }
                                        const std::wstring candidate = clipped + L"...";
                                        IDWriteTextLayout* testLayout = nullptr;
                                        if (SUCCEEDED(ui.dw->CreateTextLayout(
                                                candidate.c_str(),
                                                static_cast<UINT32>(candidate.size()),
                                                ui.fontSmall,
                                                descMaxW,
                                                descH,
                                                &testLayout)) && testLayout) {
                                            testLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                                            testLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                                            testLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                                            draw::ApplyEllipsisTrimming(ui.dw, testLayout);
                                            DWRITE_TEXT_METRICS cm{};
                                            const bool fits = SUCCEEDED(testLayout->GetMetrics(&cm)) && cm.lineCount <= fitLines;
                                            if (fits || clipped.size() <= 4u || attempt == 5) {
                                                cached.descLayout->Release();
                                                cached.descLayout = testLayout;
                                                break;
                                            }
                                            testLayout->Release();
                                        } else {
                                            break;
                                        }
                                        const size_t sp = clipped.find_last_of(L' ');
                                        if (sp != std::wstring::npos && sp + 1u < clipped.size() && sp > 3u) {
                                            clipped.resize(sp);
                                        } else if (clipped.size() > 3u) {
                                            clipped.resize(clipped.size() - 3u);
                                        } else {
                                            break;
                                        }
                                    }
                                }
                            }
                        }
                    }
                    cached.descMaxW = descMaxW;
                }
            }

            const D2D1_COLOR_F titleCol = draw::ApplyContentAlpha(
                scrollUi, item.applicable ? Theme::CARD_BENTO_TITLE : Theme::TEXT_MUTED);
            if (cached.titleLayout && titleCol.a > 0.001f) {
                scrollUi.brush->SetColor(titleCol);
                scrollUi.rt->DrawTextLayout(
                    D2D1::Point2F(titleLeft, titleTop),
                    cached.titleLayout,
                    scrollUi.brush,
                    layoutTextOpts
                );
            } else if (!cached.titleLayout && titleCol.a > 0.001f) {
                draw::DrawTextEllipsis(
                    scrollUi,
                    item.title,
                    scrollUi.fontCardTitle,
                    D2D1::RectF(titleLeft, titleTop, titleLeft + titleMaxW, titleTop + titleH),
                    item.applicable ? Theme::CARD_BENTO_TITLE : Theme::TEXT_MUTED,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                    false
                );
            }

            if (hasNewChipRect) {
                draw::FillRoundRect(scrollUi, newChipRect, 6.0f, Theme::W54_NEW_BG);
                draw::DrawRoundRect(scrollUi, newChipRect, 6.0f, Theme::W54_NEW_BORDER, 1.0f);
                draw::DrawTextClipped(
                    scrollUi,
                    L"Mới",
                    scrollUi.fontBadge,
                    newChipRect,
                    Theme::W54_NEW_TEXT,
                    DWRITE_TEXT_ALIGNMENT_CENTER,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
            }

            // 2. Middle Row: Cached 2-line wrapped Vietnamese description with ellipsis (ZERO per-frame layout build!)
            const D2D1_COLOR_F descCol = draw::ApplyContentAlpha(
                scrollUi, item.applicable ? Theme::CARD_BENTO_DESC : Theme::TEXT_MUTED);
            if (cached.descLayout && descCol.a > 0.001f) {
                scrollUi.brush->SetColor(descCol);
                scrollUi.rt->DrawTextLayout(
                    D2D1::Point2F(ix, descTop),
                    cached.descLayout,
                    scrollUi.brush,
                    layoutTextOpts
                );
            } else if (!cached.descLayout && descCol.a > 0.001f) {
                draw::DrawTextEllipsis(
                    scrollUi,
                    item.description,
                    scrollUi.fontSmall,
                    D2D1::RectF(ix, descTop, ir, descTop + descH),
                    item.applicable ? Theme::CARD_BENTO_DESC : Theme::TEXT_MUTED,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
                    true
                );
            }

            // 3. Bottom Row: Wave 49 3-Tier Vector Risk Badge (An toàn / Cảnh báo / Rủi ro cao / Bỏ bảo mật)
            const bool riskHovered = (hover_.kind == HitKind::CardRiskPill && hover_.index == static_cast<int>(pos));
            D2D1_COLOR_F pillBg = Theme::RISK49_SAFE_BG;
            D2D1_COLOR_F pillFg = Theme::RISK49_SAFE_ACCENT;
            D2D1_COLOR_F pillBorder = Theme::RISK49_SAFE_BORDER;
            std::wstring_view riskLabel = L"An toàn";

            if (item.risk == TweakRisk::Caution) {
                pillBg = Theme::RISK49_WARN_BG;
                pillFg = Theme::RISK49_WARN_ACCENT;
                pillBorder = Theme::RISK49_WARN_BORDER;
                riskLabel = L"Cảnh báo";
            } else if (item.risk == TweakRisk::Advanced) {
                pillBg = Theme::RISK49_HIGH_BG;
                pillFg = Theme::RISK49_HIGH_ACCENT;
                pillBorder = Theme::RISK49_HIGH_BORDER;
                riskLabel = IsSecurityBypassTweakId(item.id) ? L"Bỏ bảo mật" : L"Rủi ro cao";
            }

            draw::FillRoundRect(scrollUi, riskR, 7.0f, pillBg);
            draw::DrawRoundRect(
                scrollUi,
                riskR,
                7.0f,
                riskHovered ? Theme::WithAlpha(pillFg, 0.65f) : pillBorder,
                1.0f
            );
            const float rcy = (riskR.top + riskR.bottom) * 0.5f;
            const D2D1_RECT_F miniR = D2D1::RectF(riskR.left + 6.0f, rcy - 5.5f, riskR.left + 17.0f, rcy + 5.5f);
            if (item.risk == TweakRisk::Safe) {
                icons::DrawShieldCheckMini(scrollUi, miniR, pillFg);
            } else if (item.risk == TweakRisk::Caution) {
                icons::DrawWarnTriangleMini(scrollUi, miniR, pillFg);
            } else {
                icons::DrawShieldAlertMini(scrollUi, miniR, pillFg);
            }
            draw::DrawTextClipped(
                scrollUi,
                riskLabel,
                scrollUi.fontBadge,
                D2D1::RectF(miniR.right + 4.0f, riskR.top, riskR.right - 5.0f, riskR.bottom),
                pillFg,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );

            // Crisp 5px blue dot + ON / Pending-Reboot label beside risk pill
            if (isOn) {
                const std::wstring_view stateText = item.pendingReboot
                    ? L"Đang bật • Khởi động lại"
                    : L"Đang bật";
                const D2D1_COLOR_F stateCol = item.pendingReboot
                    ? Theme::CARD_REBOOT_LABEL
                    : Theme::ON_DOT_TEXT;
                const float dotCx = riskR.right + 11.5f;
                draw::FillCircle(scrollUi, dotCx, rcy, 2.5f, stateCol);
                draw::DrawTextEllipsis(
                    scrollUi,
                    stateText,
                    scrollUi.fontBadge,
                    D2D1::RectF(dotCx + 6.5f, riskR.top, toggleR.left - 8.0f, riskR.bottom),
                    stateCol,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                );
            }

            // Wave 53 Part A: Subtle Affects / Expert Mode chip cleanly beside Risk Badge
            {
                std::wstring_view affLabel;
                D2D1_COLOR_F affBg{};
                D2D1_COLOR_F affBorder{};
                D2D1_COLOR_F affText{};
                if (HasAffect(item.affects, TweakAffects::Display)) {
                    affLabel  = L"Có thể ảnh hưởng: Màn hình";
                    affBg     = Theme::W53_AFFECT_DISPLAY_BG;
                    affBorder = Theme::W53_AFFECT_DISPLAY_BORDER;
                    affText   = Theme::W53_AFFECT_DISPLAY_TEXT;
                } else if (HasAffect(item.affects, TweakAffects::Network)) {
                    affLabel  = L"Có thể ảnh hưởng: Mạng";
                    affBg     = Theme::W53_AFFECT_NET_BG;
                    affBorder = Theme::W53_AFFECT_NET_BORDER;
                    affText   = Theme::W53_AFFECT_NET_TEXT;
                } else if (item.expertOnly) {
                    affLabel  = L"Chuyên gia";
                    affBg     = Theme::W53_AFFECT_EXPERT_BG;
                    affBorder = Theme::W53_AFFECT_EXPERT_BORDER;
                    affText   = Theme::W53_AFFECT_EXPERT_TEXT;
                }

                if (!affLabel.empty() && !(isOn && item.pendingReboot)) {
                    const float chipLeft = isOn ? (riskR.right + 74.0f) : (riskR.right + 7.0f);
                    const float maxChipW = (toggleR.left - 8.0f) - chipLeft;
                    if (maxChipW >= 68.0f) {
                        const float desiredW = MeasureBadgeWidth(scrollUi, affLabel, 58.0f) + 6.0f;
                        const float chipW = (std::min)(maxChipW, desiredW);
                        const D2D1_RECT_F chipR = D2D1::RectF(chipLeft, riskR.top + 0.5f, chipLeft + chipW, riskR.bottom - 0.5f);
                        draw::FillRoundRect(scrollUi, chipR, 6.0f, affBg);
                        draw::DrawRoundRect(scrollUi, chipR, 6.0f, affBorder, 1.0f);
                        draw::DrawTextEllipsis(
                            scrollUi,
                            affLabel,
                            scrollUi.fontBadge,
                            D2D1::RectF(chipR.left + 6.0f, chipR.top, chipR.right - 6.0f, chipR.bottom),
                            affText,
                            DWRITE_TEXT_ALIGNMENT_CENTER,
                            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                            false
                        );
                    }
                }
            }

            // Sleek 40x22 tactile pill ToggleSwitch (or locked/disabled switch when hardware-locked)
            if (item.lockedOnCurrentHardware) {
                const float h = toggleR.bottom - toggleR.top;
                const float rad = h * 0.5f;
                const float cy = (toggleR.top + toggleR.bottom) * 0.5f;
                draw::FillRoundRect(scrollUi, toggleR, rad, Theme::LOCK36_PILL_BG);
                draw::DrawRoundRect(scrollUi, toggleR, rad, Theme::TOGGLE_OFF_BORDER, 1.0f);
                const float thumbR = (std::max)(2.0f, (h - 6.0f) * 0.5f);
                draw::FillCircle(scrollUi, toggleR.left + rad, cy, thumbR, Theme::WithAlpha(Theme::TEXT_ON_ACCENT, 0.78f));
                draw::DrawCircle(scrollUi, toggleR.left + rad, cy, thumbR, Theme::TOGGLE_OFF_BORDER, 1.0f);
                icons::DrawLockMini(
                    scrollUi,
                    D2D1::RectF(toggleR.right - 15.0f, cy - 5.0f, toggleR.right - 5.0f, cy + 5.0f),
                    Theme::LOCK36_PILL_TEXT
                );
            } else {
                float animPos = isOn ? 1.0f : 0.0f;
                if (auto it = toggleAnims_.find(item.id); it != toggleAnims_.end()) {
                    animPos = it->second.pos;
                }
                const bool toggleEnabled = !busy_ && item.applicable && !IsTweakPending(item.id);
                const bool toggleHovered = toggleEnabled &&
                    (hover_.kind == HitKind::CardToggle && hover_.index == static_cast<int>(pos));
                DrawSleekToggle(scrollUi, toggleR, animPos, toggleHovered, toggleEnabled, toggleOnBr, toggleOnHoverBr);
            }
        }
    }
}

void TweaksView::RenderDnsBrandIcon(const UiResources& ui,
                                    const D2D1_RECT_F& iconRect,
                                    std::string_view providerId,
                                    bool isCustom) const noexcept {
    if (!ui.rt || !ui.brush) {
        return;
    }
    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }

    // Select harmonized pastel container background + subtle 1px border per brand
    D2D1_COLOR_F bgCol = Theme::ICON_BOX_BG;
    D2D1_COLOR_F accentHint = Theme::ACCENT_PRIMARY;
    if (isCustom) {
        bgCol = Theme::DNS_CUSTOM_BG;
        accentHint = Theme::DNS_CUSTOM_TEAL;
    } else if (providerId == "cloudflare") {
        bgCol = Theme::DNS_CF_BG;
        accentHint = Theme::DNS_CF_ORANGE;
    } else if (providerId == "google") {
        bgCol = Theme::DNS_GG_BG;
        accentHint = Theme::DNS_GG_BLUE;
    } else if (providerId == "quad9") {
        bgCol = Theme::DNS_Q9_BG;
        accentHint = Theme::DNS_Q9_ROSE;
    } else if (providerId == "opendns") {
        bgCol = Theme::DNS_OD_BG;
        accentHint = Theme::DNS_OD_CYAN;
    } else if (providerId == "adguard") {
        bgCol = Theme::DNS_AG_BG;
        accentHint = Theme::DNS_AG_LIGHT;
    } else if (providerId == "controld") {
        bgCol = Theme::DNS_CD_BG;
        accentHint = Theme::DNS_CD_DARK;
    } else if (providerId == "cleanbrowsing") {
        bgCol = Theme::DNS_CB_BG;
        accentHint = Theme::DNS_CB_ORANGE;
    } else if (providerId == "viettel") {
        bgCol = Theme::DNS_VT_BG;
        accentHint = Theme::DNS_VT_RED;
    } else if (providerId == "vnpt") {
        bgCol = Theme::DNS_VNPT_BG;
        accentHint = Theme::DNS_VNPT_BLUE;
    } else if (providerId == "fpt") {
        bgCol = Theme::DNS_FPT_BG;
        accentHint = Theme::DNS_FPT_ORANGE;
    }

    const D2D1_COLOR_F borderCol = Theme::LerpColor(bgCol, accentHint, 0.18f);
    draw::FillRoundRect(ui, iconRect, 10.0f, bgCol);
    draw::DrawRoundRect(ui, iconRect, 10.0f, borderCol, 1.0f);

    const auto setSolid = [&](const D2D1_COLOR_F& col) noexcept {
        ui.brush->SetColor(draw::ApplyContentAlpha(ui, col));
    };

    const D2D1_ANTIALIAS_MODE prevAA = ui.rt->GetAntialiasMode();
    D2D1_MATRIX_3X2_F prevTransform{};
    ui.rt->GetTransform(&prevTransform);

    ui.rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(iconRect.left, iconRect.top) * prevTransform);

    if (isCustom) {
        setSolid(Theme::DNS_CUSTOM_TEAL);
        ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(15.5f, 17.8f), 7.2f, 7.2f), ui.brush, 1.75f);
        if (geoDnsCustomGlobe_) {
            ui.rt->DrawGeometry(geoDnsCustomGlobe_, ui.brush, 1.35f, dnsStrokeRound_);
        }
        if (geoDnsCustomPlus_) {
            setSolid(Theme::DNS_CUSTOM_BG);
            ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(24.5f, 10.4f), 4.4f, 4.4f), ui.brush);
            setSolid(Theme::DNS_CUSTOM_LIGHT);
            ui.rt->DrawGeometry(geoDnsCustomPlus_, ui.brush, 2.0f, dnsStrokeRound_);
        }
    } else if (providerId == "cloudflare") {
        if (geoDnsCfCloud_) {
            setSolid(Theme::DNS_CF_ORANGE);
            ui.rt->FillGeometry(geoDnsCfCloud_, ui.brush);
        }
        if (geoDnsCfLight_) {
            setSolid(Theme::DNS_CF_LIGHT);
            ui.rt->FillGeometry(geoDnsCfLight_, ui.brush);
        }
        if (geoDnsCfArc_) {
            setSolid(Theme::DNS_CF_LIGHT);
            ui.rt->DrawGeometry(geoDnsCfArc_, ui.brush, 1.55f, dnsStrokeRound_);
        }
    } else if (providerId == "google") {
        if (geoDnsGgGreen_) {
            setSolid(Theme::DNS_GG_GREEN);
            ui.rt->DrawGeometry(geoDnsGgGreen_, ui.brush, 3.3f, dnsStrokeFlat_);
        }
        if (geoDnsGgYellow_) {
            setSolid(Theme::DNS_GG_YELLOW);
            ui.rt->DrawGeometry(geoDnsGgYellow_, ui.brush, 3.3f, dnsStrokeFlat_);
        }
        if (geoDnsGgRed_) {
            setSolid(Theme::DNS_GG_RED);
            ui.rt->DrawGeometry(geoDnsGgRed_, ui.brush, 3.3f, dnsStrokeFlat_);
        }
        if (geoDnsGgBlue_) {
            setSolid(Theme::DNS_GG_BLUE);
            ui.rt->DrawGeometry(geoDnsGgBlue_, ui.brush, 3.3f, dnsStrokeFlat_);
            ui.rt->FillRectangle(D2D1::RectF(17.0f, 15.45f, 26.68f, 18.55f), ui.brush);
        }
    } else if (providerId == "quad9") {
        setSolid(Theme::DNS_Q9_ROSE);
        ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(14.5f, 13.4f), 4.5f, 4.5f), ui.brush, 3.05f);
        if (geoDnsQ9Tail_) {
            ui.rt->DrawGeometry(geoDnsQ9Tail_, ui.brush, 3.05f, dnsStrokeRound_);
        }
        setSolid(Theme::DNS_Q9_DARK);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(23.1f, 23.2f), 2.55f, 2.55f), ui.brush);
    } else if (providerId == "opendns") {
        static constexpr float kBarX[5] = {7.0f, 12.0f, 17.0f, 22.0f, 27.0f};
        static constexpr float kBarH[5] = {7.0f, 13.0f, 19.0f, 13.0f, 7.0f};
        ID2D1Brush* barBrush = brDnsOdGrad_;
        if (brDnsOdGrad_) {
            brDnsOdGrad_->SetOpacity(op);
        } else {
            setSolid(Theme::DNS_OD_CYAN);
            barBrush = ui.brush;
        }
        for (int b = 0; b < 5; ++b) {
            const float halfH = kBarH[b] * 0.5f;
            const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                D2D1::RectF(kBarX[b] - 1.4f, 17.0f - halfH, kBarX[b] + 1.4f, 17.0f + halfH),
                1.4f,
                1.4f
            );
            ui.rt->FillRoundedRectangle(rr, barBrush);
        }
    } else if (providerId == "adguard") {
        if (geoDnsAgShield_) {
            ID2D1Brush* shieldBr = brDnsAgGrad_;
            if (brDnsAgGrad_) {
                brDnsAgGrad_->SetOpacity(op);
            } else {
                setSolid(Theme::DNS_AG_LIGHT);
                shieldBr = ui.brush;
            }
            ui.rt->FillGeometry(geoDnsAgShield_, shieldBr);
        }
        if (geoDnsAgCheck_) {
            setSolid(Theme::TEXT_ON_ACCENT);
            ui.rt->DrawGeometry(geoDnsAgCheck_, ui.brush, 2.35f, dnsStrokeRound_);
        }
    } else if (providerId == "controld") {
        setSolid(Theme::DNS_CD_DARK);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(17.0f, 17.0f), 10.6f, 10.6f), ui.brush);
        if (geoDnsCdCyan_) {
            setSolid(Theme::DNS_CD_CYAN);
            ui.rt->FillGeometry(geoDnsCdCyan_, ui.brush);
        }
        if (geoDnsCdWhite_) {
            setSolid(Theme::TEXT_ON_ACCENT);
            ui.rt->FillGeometry(geoDnsCdWhite_, ui.brush);
        }
        setSolid(Theme::TEXT_ON_ACCENT);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(17.0f, 17.0f), 1.55f, 1.55f), ui.brush);
    } else if (providerId == "cleanbrowsing") {
        setSolid(Theme::DNS_CB_DARK);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(17.0f, 17.0f), 4.0f, 4.0f), ui.brush);
        if (geoDnsCbSwirl_) {
            setSolid(Theme::DNS_CB_ORANGE);
            ui.rt->DrawGeometry(geoDnsCbSwirl_, ui.brush, 2.55f, dnsStrokeRound_);
        }
    } else if (providerId == "viettel") {
        setSolid(Theme::DNS_VT_RED);
        if (geoDnsVtOuter_) {
            ui.rt->DrawGeometry(geoDnsVtOuter_, ui.brush, 2.25f, dnsStrokeRound_);
        }
        if (geoDnsVtInner_) {
            ui.rt->DrawGeometry(geoDnsVtInner_, ui.brush, 1.95f, dnsStrokeRound_);
        }
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(17.0f, 17.0f), 1.85f, 1.85f), ui.brush);
    } else if (providerId == "vnpt") {
        setSolid(Theme::DNS_VNPT_BLUE);
        ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(17.0f, 17.0f), 7.6f, 7.6f), ui.brush, 1.7f);
        if (geoDnsVnptMeridian_) {
            ui.rt->DrawGeometry(geoDnsVnptMeridian_, ui.brush, 1.3f, dnsStrokeRound_);
        }
        if (geoDnsVnptOrbit_) {
            setSolid(Theme::DNS_VNPT_SKY);
            ui.rt->DrawGeometry(geoDnsVnptOrbit_, ui.brush, 2.25f, dnsStrokeRound_);
        }
    } else if (providerId == "fpt") {
        if (geoDnsFptBlue_) {
            setSolid(Theme::DNS_FPT_BLUE);
            ui.rt->FillGeometry(geoDnsFptBlue_, ui.brush);
        }
        if (geoDnsFptOrange_) {
            setSolid(Theme::DNS_FPT_ORANGE);
            ui.rt->FillGeometry(geoDnsFptOrange_, ui.brush);
        }
        if (geoDnsFptGreen_) {
            setSolid(Theme::DNS_FPT_GREEN);
            ui.rt->FillGeometry(geoDnsFptGreen_, ui.brush);
        }
    } else {
        icons::DrawTweakIcon(ui, IconType::Globe, D2D1::RectF(8.0f, 8.0f, 26.0f, 26.0f), Theme::ACCENT_TEXT, 1.7f);
    }

    ui.rt->SetTransform(prevTransform);
    ui.rt->SetAntialiasMode(prevAA);
}

void TweaksView::RenderDnsPanel(const UiResources& ui, const LayoutMetrics& m) const {
    // 1. Header: Tối ưu DNS + concise Vietnamese subtitle
    const D2D1_RECT_F& hdr = m.dnsHeaderRect;
    draw::DrawTextClipped(
        ui,
        L"Tối ưu DNS",
        ui.fontTitle,
        D2D1::RectF(hdr.left, hdr.top, hdr.right, hdr.top + 28.0f),
        Theme::TITLE_GENZ,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
    draw::DrawTextEllipsis(
        ui,
        L"Đo độ trễ máy chủ DNS. Cấu hình chỉ đổi khi bạn áp dụng DNS hoặc đặt lại DHCP.",
        ui.fontSmall,
        D2D1::RectF(hdr.left, hdr.top + 29.0f, hdr.right, hdr.bottom),
        Theme::HEADER_SUBTITLE,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // 2. Adapter Status Card (h = 56px, r = 14px, #FFFFFF, 1px BORDER_DEFAULT)
    const D2D1_RECT_F& ac = m.dnsAdapterCard;
    draw::FillRoundRect(ui, ac, 14.0f, Theme::BG_CARD);
    draw::DrawRoundRect(ui, ac, 14.0f, Theme::BORDER_DEFAULT, 1.0f);

    const float acCy = (ac.top + ac.bottom) * 0.5f;
    const std::wstring_view adapterLbl = (dnsAdapter_.hasAdapter && !dnsAdapter_.friendlyName.empty())
        ? std::wstring_view(dnsAdapter_.friendlyName)
        : std::wstring_view(L"Chưa kết nối");
    const float adPillW = (std::clamp)(MeasureBadgeWidth(ui, adapterLbl, 64.0f) + 8.0f, 68.0f, 150.0f);
    const D2D1_RECT_F adPillR = D2D1::RectF(ac.left + 16.0f, acCy - 13.0f, ac.left + 16.0f + adPillW, acCy + 13.0f);
    draw::DrawPastelBadge(
        ui,
        adPillR,
        adapterLbl,
        dnsAdapter_.hasAdapter ? Theme::HEADER_PILL_BG : Theme::BG_SURFACE_SUBTLE,
        dnsAdapter_.hasAdapter ? Theme::PILL_HW_BORDER : Theme::BORDER_DEFAULT,
        dnsAdapter_.hasAdapter ? Theme::PILL_HW_TEXT : Theme::TEXT_MUTED,
        8.0f
    );

    const float divX = adPillR.right + 12.0f;
    draw::DrawLine(ui, divX, acCy - 9.0f, divX, acCy + 9.0f, Theme::DIVIDER_SOFT, 1.0f);

    const float infoX = divX + 12.0f;
    const float infoMaxX = (std::max)(infoX + 80.0f, m.dnsAddCustomBtn.left - 12.0f);
    draw::DrawTextClipped(
        ui,
        L"Đang dùng:",
        ui.fontSmall,
        D2D1::RectF(infoX, ac.top, infoX + 68.0f, ac.bottom),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    const std::wstring_view curDnsTxt = !dnsAdapter_.currentDnsSummary.empty()
        ? std::wstring_view(dnsAdapter_.currentDnsSummary)
        : std::wstring_view(L"Tự động DHCP");
    draw::DrawTextEllipsis(
        ui,
        curDnsTxt,
        ui.fontCardTitle,
        D2D1::RectF(infoX + 70.0f, ac.top, infoMaxX, ac.bottom),
        Theme::TITLE_GENZ,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    const bool dnsBusy = IsDnsActionBusy();

    // Button: + Thêm DNS (crisp emerald-teal accent pill button -> opens Custom DNS modal)
    {
        const D2D1_RECT_F& r = m.dnsAddCustomBtn;
        const bool hov = !dnsBusy && (hover_.kind == HitKind::DnsAddCustomBtn);
        const bool prs = !dnsBusy && (pressed_.kind == HitKind::DnsAddCustomBtn);
        const D2D1_COLOR_F bg = dnsBusy
            ? Theme::BG_SURFACE_SUBTLE
            : (prs ? Theme::LerpColor(Theme::DNS_CUSTOM_BG, Theme::DNS_CUSTOM_LIGHT, 0.24f)
                   : (hov ? Theme::LerpColor(Theme::DNS_CUSTOM_BG, Theme::DNS_CUSTOM_LIGHT, 0.12f)
                          : Theme::DNS_CUSTOM_BG));
        const D2D1_COLOR_F bd = dnsBusy
            ? Theme::BORDER_DEFAULT
            : ((hov || prs) ? Theme::DNS_CUSTOM_LIGHT : Theme::LerpColor(Theme::DNS_CUSTOM_BG, Theme::DNS_CUSTOM_TEAL, 0.28f));
        const D2D1_COLOR_F fg = dnsBusy ? Theme::TEXT_MUTED : Theme::DNS_CUSTOM_TEAL;
        draw::FillRoundRect(ui, r, 10.0f, bg);
        draw::DrawRoundRect(ui, r, 10.0f, bd, 1.2f);
        draw::DrawTextClipped(
            ui,
            L"+ Thêm DNS",
            ui.fontSmall,
            r,
            fg,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // Button: Đặt lại DHCP (clean white secondary)
    {
        const D2D1_RECT_F& r = m.dnsResetDhcpBtn;
        const bool hov = !dnsBusy && (hover_.kind == HitKind::DnsResetDhcpBtn);
        const bool prs = !dnsBusy && (pressed_.kind == HitKind::DnsResetDhcpBtn);
        const D2D1_COLOR_F bg = (dnsBusy || prs)
            ? Theme::BG_SURFACE_SUBTLE
            : (hov ? Theme::TURBO_FEAT_HOVER_BG : Theme::BG_CARD);
        const D2D1_COLOR_F bd = (hov || prs) ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT;
        const D2D1_COLOR_F fg = dnsBusy ? Theme::TEXT_MUTED : Theme::TURBO_REFRESH_TEXT;
        draw::FillRoundRect(ui, r, 10.0f, bg);
        draw::DrawRoundRect(ui, r, 10.0f, bd, 1.2f);
        draw::DrawTextClipped(
            ui,
            L"Đặt lại DHCP",
            ui.fontSmall,
            r,
            fg,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // Button: Đo tốc độ DNS (Tactile Ice-Blue; "Đang đo..." while benchmarking)
    {
        const D2D1_RECT_F& r = m.dnsBenchmarkBtn;
        const bool hov = !dnsBusy && (hover_.kind == HitKind::DnsBenchmarkBtn);
        const bool prs = !dnsBusy && (pressed_.kind == HitKind::DnsBenchmarkBtn);

        D2D1_COLOR_F fg = Theme::TURBO_PURGE_ICE_TEXT;
        if (dnsBenchmarking_) {
            FillRoundRectCached(ui, brIceBtn_, r, 10.0f, Theme::TURBO_PURGE_ICE_TOP);
            draw::DrawRoundRect(ui, r, 10.0f, Theme::TURBO_PURGE_ICE_BORDER, 1.2f);
            draw::DrawLine(ui, r.left + 10.0f, r.top + 1.0f, r.right - 10.0f, r.top + 1.0f, Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
            fg = Theme::WithAlpha(Theme::TURBO_PURGE_ICE_TEXT, 0.68f);
        } else if (dnsBusy) {
            draw::FillRoundRect(ui, r, 10.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, r, 10.0f, Theme::BORDER_DEFAULT, 1.2f);
            fg = Theme::TEXT_MUTED;
        } else if (prs) {
            draw::FillRoundRect(ui, r, 10.0f, Theme::TURBO_PURGE_ICE_PRESSED_BG);
            draw::DrawRoundRect(ui, r, 10.0f, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.2f);
            fg = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
        } else if (hov) {
            FillRoundRectCached(ui, brIceBtnHover_, r, 10.0f, Theme::TURBO_PURGE_ICE_HOVER_TOP);
            draw::DrawRoundRect(ui, r, 10.0f, Theme::TURBO_PURGE_ICE_HOVER_BORDER, 1.2f);
            draw::DrawLine(ui, r.left + 10.0f, r.top + 1.0f, r.right - 10.0f, r.top + 1.0f, Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
            fg = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
        } else {
            FillRoundRectCached(ui, brIceBtn_, r, 10.0f, Theme::TURBO_PURGE_ICE_TOP);
            draw::DrawRoundRect(ui, r, 10.0f, Theme::TURBO_PURGE_ICE_BORDER, 1.2f);
            draw::DrawLine(ui, r.left + 10.0f, r.top + 1.0f, r.right - 10.0f, r.top + 1.0f, Theme::TURBO_PURGE_ICE_SHEEN, 1.0f);
        }

        draw::DrawTextClipped(
            ui,
            dnsBenchmarking_ ? L"Đang đo..." : L"Đo tốc độ DNS",
            ui.fontSmall,
            r,
            fg,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // 3. 10-Provider Table Card (rounded container + TABLE_HEADER_BG header + scrollable rows)
    const D2D1_RECT_F& tc = m.dnsTableCard;
    draw::FillRoundRect(ui, tc, 14.0f, Theme::BG_CARD);

    const float tableW = (std::max)(480.0f, tc.right - tc.left);
    const float actionZoneW = 136.0f;
    const float pingZoneW = 104.0f;
    const float flexW = (std::max)(240.0f, tableW - 16.0f - actionZoneW - pingZoneW);
    const float col0W = std::round(flexW * 0.57f);
    const float col0X = tc.left + 16.0f;
    const float col1X = col0X + col0W;
    const float col2X = tc.right - actionZoneW - pingZoneW;
    const float col3X = tc.right - actionZoneW;

    // Table Header Strip
    {
        const D2D1_RECT_F& th = m.dnsTableHeader;
        ui.rt->PushAxisAlignedClip(th, D2D1_ANTIALIAS_MODE_ALIASED);
        draw::FillRoundRect(ui, D2D1::RectF(th.left + 1.0f, th.top + 1.0f, th.right - 1.0f, th.bottom + 14.0f), 13.0f, Theme::TABLE_HEADER_BG);
        ui.rt->PopAxisAlignedClip();
        draw::DrawLine(ui, th.left + 1.0f, th.bottom - 0.5f, th.right - 1.0f, th.bottom - 0.5f, Theme::DIVIDER_SOFT, 1.0f);

        draw::DrawTextClipped(ui, L"Nhà cung cấp", ui.fontBadge,
            D2D1::RectF(col0X, th.top, col1X - 8.0f, th.bottom), Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        draw::DrawTextClipped(ui, L"Máy chủ chính / phụ", ui.fontBadge,
            D2D1::RectF(col1X, th.top, col2X - 8.0f, th.bottom), Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        draw::DrawTextClipped(ui, L"Độ trễ", ui.fontBadge,
            D2D1::RectF(col2X, th.top, col3X - 8.0f, th.bottom), Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        draw::DrawTextClipped(ui, L"Thao tác", ui.fontBadge,
            D2D1::RectF(tc.right - 102.0f, th.top, tc.right - 14.0f, th.bottom), Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Scrollable Provider Rows Viewport (10 built-in + custom user DNS entries)
    ui.rt->PushAxisAlignedClip(m.dnsRowsViewport, D2D1_ANTIALIAS_MODE_ALIASED);
    {
    const draw::ScopedScrollTextMode dnsScrollMode(ui, scroll_.IsAnimating());
    const UiResources scrollUi = dnsScrollMode.MakeUi(ui);
    for (size_t i = 0; i < dnsProviders_.size(); ++i) {
        const D2D1_RECT_F rowR = ComputeDnsRowRect(m, i);
        if (rowR.bottom < m.dnsRowsViewport.top - 2.0f || rowR.top > m.dnsRowsViewport.bottom + 2.0f) {
            continue;
        }
        const DnsServerEntry& entry = dnsProviders_[i];
        const bool rowHovered = (hover_.index == static_cast<int>(i)) &&
            (hover_.kind == HitKind::DnsRow ||
             hover_.kind == HitKind::DnsRowApplyBtn ||
             hover_.kind == HitKind::DnsRowDeleteBtn);

        if (rowHovered) {
            const D2D1_COLOR_F hovCol = draw::ApplyContentAlpha(scrollUi, Theme::ROW_HOVER);
            if (hovCol.a > 0.001f) {
                scrollUi.brush->SetColor(hovCol);
                scrollUi.rt->FillRectangle(rowR, scrollUi.brush);
            }
        } else if (entry.isActive) {
            const D2D1_COLOR_F actCol = draw::ApplyContentAlpha(scrollUi, Theme::BG_CARD_TINT);
            if (actCol.a > 0.001f) {
                scrollUi.brush->SetColor(actCol);
                scrollUi.rt->FillRectangle(rowR, scrollUi.brush);
            }
        }

        if (i + 1u < dnsProviders_.size()) {
            draw::DrawLine(scrollUi, rowR.left + 14.0f, rowR.bottom - 0.5f, rowR.right - 14.0f, rowR.bottom - 0.5f, Theme::ROW_DIVIDER, 1.0f);
        }

        const float rcy = (rowR.top + rowR.bottom) * 0.5f;

        // Col 0: 34x34 Multi-Color Brand Vector Icon (rounded 10px) + Name + 1-line subtitle
        const D2D1_RECT_F brandR = D2D1::RectF(col0X, rcy - 17.0f, col0X + 34.0f, rcy + 17.0f);
        RenderDnsBrandIcon(scrollUi, brandR, entry.id, entry.isCustom);

        const float nameX = brandR.right + 12.0f;
        draw::DrawTextEllipsis(
            scrollUi,
            entry.name,
            scrollUi.fontCardTitle,
            D2D1::RectF(nameX, rowR.top + 9.0f, col1X - 10.0f, rowR.top + 29.0f),
            Theme::TITLE_GENZ,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        draw::DrawTextEllipsis(
            scrollUi,
            entry.subtitle,
            scrollUi.fontBadge,
            D2D1::RectF(nameX, rowR.top + 29.0f, col1X - 10.0f, rowR.top + 47.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        // Col 1: Primary • Secondary IPs (omit bullet when custom DNS has no secondary IP)
        const std::wstring ipPair = entry.secondaryIp.empty()
            ? entry.primaryIp
            : (entry.primaryIp + L"  •  " + entry.secondaryIp);
        draw::DrawTextEllipsis(
            scrollUi,
            ipPair,
            scrollUi.fontBody,
            D2D1::RectF(col1X, rowR.top, col2X - 8.0f, rowR.bottom),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        // Col 2: Measured latency pill
        const D2D1_RECT_F pingColR = D2D1::RectF(col2X, rowR.top, col3X - 8.0f, rowR.bottom);
        if (entry.pingMs < 0) {
            draw::DrawTextClipped(
                scrollUi, L"—", scrollUi.fontBody, pingColR, Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        } else {
            const float pingCx = (pingColR.left + pingColR.right) * 0.5f;
            const D2D1_RECT_F pPillR = D2D1::RectF(pingCx - 34.0f, rcy - 12.0f, pingCx + 34.0f, rcy + 12.0f);
            D2D1_COLOR_F pBg = Theme::DNS_PING_FAST_BG;
            D2D1_COLOR_F pFg = Theme::DNS_PING_FAST_TEXT;
            if (entry.pingMs > 80) {
                pBg = Theme::DNS_PING_SLOW_BG;
                pFg = Theme::DNS_PING_SLOW_TEXT;
            } else if (entry.pingMs >= 35) {
                pBg = Theme::DNS_PING_MED_BG;
                pFg = Theme::DNS_PING_MED_TEXT;
            }
            const std::wstring pingStr = std::to_wstring(entry.pingMs) + L" ms";
            draw::DrawPastelBadge(scrollUi, pPillR, pingStr, pBg, pFg, 8.0f);
        }

        // Col 3a: Compact delete '×' button for custom DNS rows
        if (entry.isCustom) {
            const D2D1_RECT_F delR = ComputeDnsDeleteBtnRect(rowR);
            const bool dHov = !dnsBusy && (hover_.kind == HitKind::DnsRowDeleteBtn && hover_.index == static_cast<int>(i));
            const bool dPrs = !dnsBusy && (pressed_.kind == HitKind::DnsRowDeleteBtn && pressed_.index == static_cast<int>(i));
            const D2D1_COLOR_F dBg = dnsBusy
                ? Theme::BG_SURFACE_SUBTLE
                : (dPrs ? Theme::DANGER_BTN_BG : (dHov ? Theme::DANGER_SOFT_BG : Theme::BG_CARD));
            const D2D1_COLOR_F dBd = dnsBusy
                ? Theme::BORDER_DEFAULT
                : ((dHov || dPrs) ? Theme::DANGER_BTN_BORDER : Theme::DANGER_SOFT_BORDER);
            const D2D1_COLOR_F dFg = dnsBusy ? Theme::TEXT_MUTED : Theme::DANGER_TEXT;
            draw::FillRoundRect(scrollUi, delR, 8.0f, dBg);
            draw::DrawRoundRect(scrollUi, delR, 8.0f, dBd, 1.0f);
            DrawCloseGlyph(scrollUi, (delR.left + delR.right) * 0.5f, (delR.top + delR.bottom) * 0.5f, dFg);
        }

        // Col 3b: Action button (Áp dụng / Đang dùng / Đang lưu...)
        const D2D1_RECT_F btnR = ComputeDnsApplyBtnRect(rowR);
        const bool isApplyingThis = (!dnsApplyingId_.empty() && dnsApplyingId_ == entry.id);
        if (isApplyingThis) {
            draw::FillRoundRect(scrollUi, btnR, 8.0f, Theme::TURBO_PURGE_ICE_TOP);
            draw::DrawRoundRect(scrollUi, btnR, 8.0f, Theme::TURBO_PURGE_ICE_BORDER, 1.0f);
            draw::DrawTextClipped(
                scrollUi, L"Đang lưu...", scrollUi.fontBadge, btnR,
                Theme::WithAlpha(Theme::TURBO_PURGE_ICE_TEXT, 0.72f),
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        } else if (entry.isActive) {
            draw::FillRoundRect(scrollUi, btnR, 8.0f, Theme::RISK_SAFE_BG);
            draw::DrawRoundRect(scrollUi, btnR, 8.0f, Theme::TURBO_BANNER_BORDER, 1.0f);
            draw::DrawTextClipped(
                scrollUi, L"Đang dùng", scrollUi.fontBadge, btnR,
                Theme::RISK_SAFE_TEXT,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        } else {
            const bool bHov = !dnsBusy && (hover_.kind == HitKind::DnsRowApplyBtn && hover_.index == static_cast<int>(i));
            const bool bPrs = !dnsBusy && (pressed_.kind == HitKind::DnsRowApplyBtn && pressed_.index == static_cast<int>(i));
            D2D1_COLOR_F bFg = Theme::TURBO_PURGE_ICE_TEXT;
            if (dnsBusy) {
                draw::FillRoundRect(scrollUi, btnR, 8.0f, Theme::BG_SURFACE_SUBTLE);
                draw::DrawRoundRect(scrollUi, btnR, 8.0f, Theme::BORDER_DEFAULT, 1.0f);
                bFg = Theme::TEXT_MUTED;
            } else if (bPrs) {
                draw::FillRoundRect(scrollUi, btnR, 8.0f, Theme::TURBO_PURGE_ICE_PRESSED_BG);
                draw::DrawRoundRect(scrollUi, btnR, 8.0f, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.0f);
                bFg = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
            } else if (bHov) {
                FillRoundRectCached(scrollUi, brIceBtnHover_, btnR, 8.0f, Theme::TURBO_PURGE_ICE_HOVER_TOP);
                draw::DrawRoundRect(scrollUi, btnR, 8.0f, Theme::TURBO_PURGE_ICE_HOVER_BORDER, 1.0f);
                bFg = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
            } else {
                FillRoundRectCached(scrollUi, brIceBtn_, btnR, 8.0f, Theme::TURBO_PURGE_ICE_TOP);
                draw::DrawRoundRect(scrollUi, btnR, 8.0f, Theme::TURBO_PURGE_ICE_BORDER, 1.0f);
            }
            draw::DrawTextClipped(
                scrollUi, L"Áp dụng", scrollUi.fontBadge, btnR, bFg,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        }
    }
    }
    ui.rt->PopAxisAlignedClip();

    // Crisp outer border over table card
    draw::DrawRoundRect(ui, tc, 14.0f, Theme::BORDER_DEFAULT, 1.0f);
}

void TweaksView::RenderBottomFade(const UiResources& /*ui*/, const LayoutMetrics& /*m*/) const {
    // Bottom fade band removed so cards stay crisp above the compact BottomDock.
    return;
}

void TweaksView::RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const {
    (void)ui;
    (void)m;
    return;
}

void TweaksView::RenderRiskTooltip(const UiResources& ui,
                                   const D2D1_RECT_F& bounds,
                                   const LayoutMetrics& m) const {
    if (hover_.index < 0 || static_cast<size_t>(hover_.index) >= filteredIndices_.size()) {
        return;
    }
    const size_t pos = static_cast<size_t>(hover_.index);
    const TweakViewItem& item = items_[filteredIndices_[pos]];
    const D2D1_RECT_F cardR = ComputeCardRect(m, pos);
    const D2D1_RECT_F riskR = ComputeRiskPillRect(cardR, item);

    std::wstring_view tip = item.riskTooltip;
    if (tip.empty()) {
        if (item.risk == TweakRisk::Safe) {
            tip = L"An toàn — có thể hoàn tác nguyên bản bất cứ lúc nào";
        } else if (item.risk == TweakRisk::Caution) {
            tip = L"Cảnh báo — cân nhắc nhu cầu sử dụng trước khi bật";
        } else {
            tip = L"Rủi ro — tối ưu hóa chuyên sâu, cần xác nhận trước khi áp dụng";
        }
    }

    const float textW = draw::MeasureTextWidth(ui, tip, ui.fontBadge, 340.0f);
    const float tipW = (std::clamp)(textW + 20.0f, 120.0f, 360.0f);
    const float tipH = 26.0f;

    float left = riskR.left;
    if (left + tipW > bounds.right - 8.0f) {
        left = bounds.right - 8.0f - tipW;
    }
    left = (std::max)(bounds.left + 4.0f, left);

    float top = riskR.top - tipH - 6.0f;
    if (top < bounds.top + 4.0f) {
        top = riskR.bottom + 6.0f;
    }

    const D2D1_RECT_F tipRect = D2D1::RectF(left, top, left + tipW, top + tipH);
    draw::FillRoundRect(ui, tipRect, 8.0f, Theme::BG_CARD);
    draw::DrawRoundRect(ui, tipRect, 8.0f, Theme::BORDER_ACTIVE, 1.0f);
    draw::DrawTextEllipsis(
        ui,
        tip,
        ui.fontBadge,
        D2D1::RectF(tipRect.left + 8.0f, tipRect.top, tipRect.right - 8.0f, tipRect.bottom),
        Theme::TEXT_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
}

void TweaksView::RenderConfirmModal(const UiResources& ui,
                                    const D2D1_RECT_F& bounds,
                                    const LayoutMetrics& m) const {
    // Flat dimmed backdrop (#16263A @ 0.22, ZERO PushLayer!)
    const D2D1_COLOR_F dimCol = draw::ApplyContentAlpha(ui, Theme::WithAlpha(Theme::TEXT_PRIMARY, 0.22f));
    if (dimCol.a > 0.001f) {
        ui.brush->SetColor(dimCol);
        ui.rt->FillRectangle(bounds, ui.brush);
    }

    const D2D1_RECT_F& mr = m.modalRect;
    draw::FillRoundRect(ui, mr, 16.0f, Theme::BG_CARD);
    draw::DrawRoundRect(
        ui,
        mr,
        16.0f,
        confirmModal_.isRedRiskTweak ? Theme::RISK49_HIGH_BORDER : Theme::TOAST_BORDER,
        1.2f
    );

    const float ix = mr.left + 20.0f;
    const float ir = mr.right - 20.0f;
    float titleLeft = ix;

    if (confirmModal_.isRedRiskTweak) {
        const std::wstring_view badgeLbl = confirmModal_.isSecurityBypass ? L"Bỏ bảo mật" : L"Rủi ro cao";
        const float badgeW = confirmModal_.isSecurityBypass ? 104.0f : 96.0f;
        const D2D1_RECT_F badgeR = D2D1::RectF(ix, mr.top + 21.0f, ix + badgeW, mr.top + 43.0f);
        draw::FillRoundRect(ui, badgeR, 7.0f, Theme::RISK49_HIGH_BG);
        draw::DrawRoundRect(ui, badgeR, 7.0f, Theme::RISK49_HIGH_BORDER, 1.0f);
        const float bCy = (badgeR.top + badgeR.bottom) * 0.5f;
        const D2D1_RECT_F miniR = D2D1::RectF(badgeR.left + 6.0f, bCy - 5.5f, badgeR.left + 17.0f, bCy + 5.5f);
        icons::DrawShieldAlertMini(ui, miniR, Theme::RISK49_HIGH_ACCENT);
        draw::DrawTextClipped(
            ui,
            badgeLbl,
            ui.fontBadge,
            D2D1::RectF(miniR.right + 4.0f, badgeR.top, badgeR.right - 5.0f, badgeR.bottom),
            Theme::RISK49_HIGH_ACCENT,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
        titleLeft = badgeR.right + 10.0f;
    }

    draw::DrawTextEllipsis(
        ui,
        confirmModal_.title,
        ui.fontHeading,
        D2D1::RectF(titleLeft, mr.top + 20.0f, ir, mr.top + 44.0f),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    const float divY = mr.top + 54.0f;
    draw::DrawLine(ui, mr.left + 1.0f, divY, mr.right - 1.0f, divY, Theme::DIVIDER_SOFT, 1.0f);

    const float msgBottom = confirmModal_.isRedRiskTweak
        ? (m.modalVssCheckRect.top - 10.0f)
        : (m.modalCancelRect.top - 14.0f);
    draw::DrawTextClipped(
        ui,
        confirmModal_.message,
        ui.fontBody,
        D2D1::RectF(ix, divY + 12.0f, ir, msgBottom),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
        true
    );

    if (confirmModal_.isRedRiskTweak) {
        const D2D1_RECT_F& vr = m.modalVssCheckRect;
        const bool vssChecked = confirmModal_.createQuickVss;
        const bool vssHover = (hover_.kind == HitKind::ModalVssCheckbox);
        draw::FillRoundRect(
            ui,
            vr,
            10.0f,
            vssChecked ? Theme::RISK49_SAFE_BG : Theme::BG_SURFACE_SUBTLE
        );
        draw::DrawRoundRect(
            ui,
            vr,
            10.0f,
            vssHover
                ? Theme::ACCENT_PRIMARY
                : (vssChecked ? Theme::RISK49_SAFE_BORDER : Theme::BORDER_DEFAULT),
            1.0f
        );

        const float cy = (vr.top + vr.bottom) * 0.5f;
        const D2D1_RECT_F boxR = D2D1::RectF(vr.left + 12.0f, cy - 8.0f, vr.left + 28.0f, cy + 8.0f);
        if (vssChecked) {
            draw::FillRoundRect(ui, boxR, 5.0f, Theme::RISK49_SAFE_ACCENT);
            const D2D1_COLOR_F chkCol = draw::ApplyContentAlpha(ui, Theme::TEXT_ON_ACCENT);
            if (chkCol.a > 0.001f) {
                ui.brush->SetColor(chkCol);
                ui.rt->DrawLine(
                    D2D1::Point2F(boxR.left + 3.6f, cy + 0.2f),
                    D2D1::Point2F(boxR.left + 6.7f, cy + 3.4f),
                    ui.brush,
                    1.8f,
                    dnsStrokeRound_
                );
                ui.rt->DrawLine(
                    D2D1::Point2F(boxR.left + 6.7f, cy + 3.4f),
                    D2D1::Point2F(boxR.right - 3.3f, cy - 3.2f),
                    ui.brush,
                    1.8f,
                    dnsStrokeRound_
                );
            }
        } else {
            draw::FillRoundRect(ui, boxR, 5.0f, Theme::BG_CARD);
            draw::DrawRoundRect(ui, boxR, 5.0f, Theme::BORDER_DEFAULT, 1.2f);
        }

        draw::DrawTextEllipsis(
            ui,
            L"Tự tạo nhanh điểm khôi phục Sora + VSS trước khi áp dụng",
            ui.fontSmall,
            D2D1::RectF(boxR.right + 10.0f, vr.top, vr.right - 10.0f, vr.bottom),
            vssChecked ? Theme::RISK49_SAFE_ACCENT : Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // Cancel button: Hủy bỏ
    draw::DrawSecondaryButton(
        ui,
        m.modalCancelRect,
        L"Hủy bỏ",
        hover_.kind == HitKind::ModalCancel,
        pressed_.kind == HitKind::ModalCancel,
        10.0f
    );

    // Confirm button: danger pastel for RevertGroup, primary gradient for ON confirm
    if (confirmModal_.isRevertGroup) {
        const bool hovered = (hover_.kind == HitKind::ModalConfirm);
        const bool pressed = (pressed_.kind == HitKind::ModalConfirm);
        const D2D1_COLOR_F bg = pressed
            ? Theme::WithAlpha(Theme::DANGER_BTN_TEXT, 0.16f)
            : (hovered ? Theme::DANGER_BTN_BG : Theme::STATUS_ERROR_BG);
        const D2D1_COLOR_F bd = (hovered || pressed) ? Theme::DANGER_BTN_BORDER : Theme::DANGER_HOVER_BORDER;
        draw::FillRoundRect(ui, m.modalConfirmRect, 10.0f, bg);
        draw::DrawRoundRect(ui, m.modalConfirmRect, 10.0f, bd, 1.0f);
        draw::DrawTextClipped(
            ui,
            L"Xác nhận tắt",
            ui.fontSmall,
            m.modalConfirmRect,
            Theme::DANGER_BTN_TEXT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    } else {
        ID2D1LinearGradientBrush* btnBr = (pressed_.kind == HitKind::ModalConfirm)
            ? brPrimaryBtnPressed_
            : ((hover_.kind == HitKind::ModalConfirm) ? brPrimaryBtnHover_ : brPrimaryBtn_);
        FillRoundRectCached(ui, btnBr, m.modalConfirmRect, 10.0f, Theme::BTN_PRIMARY_TOP);
        draw::DrawTextClipped(
            ui,
            confirmModal_.isRestartWifi ? L"Thực hiện ngay" : L"Xác nhận bật",
            ui.fontSmall,
            m.modalConfirmRect,
            Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }
}

void TweaksView::RenderCustomDnsModal(const UiResources& ui,
                                      const D2D1_RECT_F& bounds,
                                      const LayoutMetrics& m) const {
    // Solid translucent scrim (Theme::MODAL_SCRIM_LIGHT, ZERO PushLayer!)
    const D2D1_COLOR_F scrimCol = draw::ApplyContentAlpha(ui, Theme::MODAL_SCRIM_LIGHT);
    if (scrimCol.a > 0.001f) {
        ui.brush->SetColor(scrimCol);
        ui.rt->FillRectangle(bounds, ui.brush);
    }

    const D2D1_RECT_F& mr = m.customDnsModalRect;
    draw::FillRoundRect(ui, mr, 16.0f, Theme::BG_CARD);
    draw::DrawRoundRect(ui, mr, 16.0f, Theme::TOAST_BORDER, 1.0f);

    const float ix = mr.left + 22.0f;
    const float ir = mr.right - 22.0f;

    draw::DrawTextClipped(
        ui,
        L"Thêm DNS tùy chỉnh",
        ui.fontHeading,
        D2D1::RectF(ix, mr.top + 16.0f, ir, mr.top + 38.0f),
        Theme::HEADER_TITLE_DEEP,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
    draw::DrawTextEllipsis(
        ui,
        L"Nhập tên gợi nhớ và địa chỉ máy chủ DNS IPv4 của bạn.",
        ui.fontSmall,
        D2D1::RectF(ix, mr.top + 38.0f, ir, mr.top + 56.0f),
        Theme::TEXT_SECONDARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
    draw::DrawLine(ui, mr.left + 1.0f, mr.top + 64.0f, mr.right - 1.0f, mr.top + 64.0f, Theme::DIVIDER_SOFT, 1.0f);

    static constexpr std::array<std::wstring_view, 3> kFieldLabels = {
        L"Tên hiển thị",
        L"DNS Chính (IPv4)",
        L"DNS Phụ (IPv4) — tùy chọn"
    };
    static constexpr std::array<std::wstring_view, 3> kFieldPlaceholders = {
        L"Ví dụ: NextDNS cá nhân",
        L"Ví dụ: 45.90.28.0",
        L"Ví dụ: 45.90.30.0 (có thể để trống)"
    };
    const std::array<const std::wstring*, 3> fieldVals = {
        &customDnsName_, &customDnsPrimary_, &customDnsSecondary_
    };

    for (int f = 0; f < 3; ++f) {
        const D2D1_RECT_F& fr = m.customDnsFieldRects[f];
        draw::DrawTextClipped(
            ui,
            kFieldLabels[f],
            ui.fontBadge,
            D2D1::RectF(fr.left, fr.top - 19.0f, fr.right, fr.top - 2.0f),
            Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );

        const bool focused = (customDnsFocusField_ == f);
        const bool hovered = (hover_.kind == HitKind::CustomDnsField && hover_.index == f);
        const D2D1_COLOR_F bd = focused
            ? Theme::ACCENT_PRIMARY
            : (hovered ? Theme::BORDER_ACTIVE : Theme::BORDER_DEFAULT);
        draw::FillRoundRect(ui, fr, 8.0f, Theme::BG_CARD);
        draw::DrawRoundRect(ui, fr, 8.0f, bd, focused ? 1.4f : 1.0f);

        const D2D1_RECT_F textR = D2D1::RectF(fr.left + 10.0f, fr.top, fr.right - 10.0f, fr.bottom);
        const std::wstring& val = *fieldVals[f];

        if (focused && customDnsSelectAll_ && !val.empty()) {
            const float selW = (std::min)(
                textR.right - textR.left,
                draw::MeasureTextWidth(ui, val, ui.fontBody, textR.right - textR.left) + 4.0f
            );
            draw::FillRoundRect(
                ui,
                D2D1::RectF(textR.left - 2.0f, fr.top + 6.0f, textR.left + selW, fr.bottom - 6.0f),
                4.0f,
                Theme::ACCENT_SOFT_BG
            );
        }

        if (val.empty()) {
            draw::DrawTextClipped(
                ui,
                kFieldPlaceholders[f],
                ui.fontSmall,
                textR,
                Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        } else {
            draw::DrawTextClipped(
                ui,
                val,
                ui.fontBody,
                textR,
                Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        }

        if (focused && !customDnsSelectAll_) {
            const float measured = val.empty()
                ? 0.0f
                : draw::MeasureTextWidth(ui, val, ui.fontBody, (std::max)(1.0f, textR.right - textR.left));
            const float caretX = (std::min)(textR.right - 2.0f, textR.left + measured + 1.0f);
            draw::DrawLine(ui, caretX, fr.top + 8.0f, caretX, fr.bottom - 8.0f, Theme::ACCENT_PRIMARY, 1.4f);
        }
    }

    // Live IPv4 validation status line
    std::wstring validHint;
    const bool valid = IsCustomDnsValid(&validHint);
    const float hintTop = m.customDnsFieldRects[2].bottom + 8.0f;
    draw::DrawTextEllipsis(
        ui,
        validHint,
        ui.fontBadge,
        D2D1::RectF(ix, hintTop, ir, hintTop + 18.0f),
        valid ? Theme::LOG_OK_TEXT : Theme::LOG_ERR_TEXT,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // Bottom 3 buttons: Hủy | Lưu vào danh sách | Lưu & Áp dụng ngay
    draw::DrawSecondaryButton(
        ui,
        m.customDnsCancelRect,
        L"Hủy",
        hover_.kind == HitKind::CustomDnsCancel,
        pressed_.kind == HitKind::CustomDnsCancel,
        9.0f
    );

    // Lưu vào danh sách (Ice-Blue tactile)
    {
        const D2D1_RECT_F& r = m.customDnsSaveOnlyRect;
        const bool hov = valid && (hover_.kind == HitKind::CustomDnsSaveOnly);
        const bool prs = valid && (pressed_.kind == HitKind::CustomDnsSaveOnly);
        D2D1_COLOR_F fg = Theme::TURBO_PURGE_ICE_TEXT;
        if (!valid) {
            draw::FillRoundRect(ui, r, 9.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, r, 9.0f, Theme::BORDER_DEFAULT, 1.0f);
            fg = Theme::TEXT_MUTED;
        } else if (prs) {
            draw::FillRoundRect(ui, r, 9.0f, Theme::TURBO_PURGE_ICE_PRESSED_BG);
            draw::DrawRoundRect(ui, r, 9.0f, Theme::TURBO_PURGE_ICE_PRESSED_BORDER, 1.0f);
            fg = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
        } else if (hov) {
            FillRoundRectCached(ui, brIceBtnHover_, r, 9.0f, Theme::TURBO_PURGE_ICE_HOVER_TOP);
            draw::DrawRoundRect(ui, r, 9.0f, Theme::TURBO_PURGE_ICE_HOVER_BORDER, 1.0f);
            fg = Theme::TURBO_PURGE_ICE_HOVER_TEXT;
        } else {
            FillRoundRectCached(ui, brIceBtn_, r, 9.0f, Theme::TURBO_PURGE_ICE_TOP);
            draw::DrawRoundRect(ui, r, 9.0f, Theme::TURBO_PURGE_ICE_BORDER, 1.0f);
        }
        draw::DrawTextClipped(
            ui, L"Lưu vào danh sách", ui.fontSmall, r, fg,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // Lưu & Áp dụng ngay (Primary gradient)
    {
        const D2D1_RECT_F& r = m.customDnsSaveApplyRect;
        if (!valid) {
            draw::FillRoundRect(ui, r, 9.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(ui, r, 9.0f, Theme::BORDER_DEFAULT, 1.0f);
            draw::DrawTextClipped(
                ui, L"Lưu & Áp dụng ngay", ui.fontSmall, r, Theme::TEXT_MUTED,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        } else {
            ID2D1LinearGradientBrush* btnBr = (pressed_.kind == HitKind::CustomDnsSaveApply)
                ? brPrimaryBtnPressed_
                : ((hover_.kind == HitKind::CustomDnsSaveApply) ? brPrimaryBtnHover_ : brPrimaryBtn_);
            FillRoundRectCached(ui, btnBr, r, 9.0f, Theme::BTN_PRIMARY_TOP);
            draw::DrawTextClipped(
                ui, L"Lưu & Áp dụng ngay", ui.fontSmall, r, Theme::TEXT_ON_ACCENT,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER
            );
        }
    }
}

bool TweaksView::OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) {
    lastBounds_ = bounds;
    hasLastBounds_ = true;
    lastMouseX_ = x;
    lastMouseY_ = y;

    const LayoutMetrics m = ComputeLayout(bounds);

    if (m.isSubViewMode && !confirmModal_.open && !customDnsModalOpen_) {
        bool dirty = false;
        if (IsActiveSubViewModalOrPopupOpen()) {
            if (hover_.kind != HitKind::None) {
                hover_ = {};
                dirty = true;
            }
            switch (activeSidebarIdx_) {
            case kSidebarHyperCoreIndex:  dirty = hyperCoreSubView_.OnMouseMove(x, y, m.subViewBounds) || dirty; break;
            case kSidebarAppsIndex:       dirty = appManagerSubView_.OnMouseMove(x, y, m.subViewBounds) || dirty; break;
            case kSidebarStartupIndex:  dirty = startupSubView_.OnMouseMove(x, y, m.subViewBounds) || dirty; break;
            case kSidebarPowerIndex:    dirty = powerSubView_.OnMouseMove(x, y, m.subViewBounds) || dirty; break;
            case kSidebarShutdownIndex: dirty = shutdownSubView_.OnMouseMove(x, y, m.subViewBounds) || dirty; break;
            case kSidebarProToolsIndex: dirty = proToolsSubView_.OnMouseMove(x, y, m.subViewBounds) || dirty; break;
            case kSidebarGameConfigIndex: dirty = gameConfigSubView_.OnMouseMove(x, y, m.subViewBounds) || dirty; break;
            case kSidebarInventoryIndex:  dirty = inventorySubView_.OnMouseMove(x, y, m.subViewBounds) || dirty; break;
            default: break;
            }
            return dirty;
        }

        const HitResult prev = hover_;
        hover_ = draw::PointInRect(x, y, m.sidebarCard) ? HitTest(x, y, m) : HitResult{};
        if (hover_.kind != prev.kind || hover_.index != prev.index) {
            dirty = true;
        }

        const float sx = (hover_.kind == HitKind::SidebarGroup || hover_.kind == HitKind::SidebarGroupHeader) ? -1.0f : x;
        const float sy = (hover_.kind == HitKind::SidebarGroup || hover_.kind == HitKind::SidebarGroupHeader) ? -1.0f : y;
        switch (activeSidebarIdx_) {
        case kSidebarHyperCoreIndex: dirty = hyperCoreSubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarSpeedTestIndex: dirty = speedTestSubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarCleanerIndex:   dirty = cleanerSubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarDuplicateFinderIndex: dirty = duplicateFinderSubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarDriverBackupIndex:    dirty = driverBackupSubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarKeyRemapIndex:        dirty = keyRemapSubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarAppsIndex:      dirty = appManagerSubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarStartupIndex:   dirty = startupSubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarPowerIndex:      dirty = powerSubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarShutdownIndex:   dirty = shutdownSubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarProToolsIndex:   dirty = proToolsSubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarGameConfigIndex: dirty = gameConfigSubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarHealthIndex:     dirty = healthCheckSubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarInventoryIndex:  dirty = inventorySubView_.OnMouseMove(sx, sy, m.subViewBounds) || dirty; break;
        case kSidebarAppOptimizerIndex: dirty = appOptimizerSubView_.OnMouseMove(sx, sy) || dirty; break;
        default: break;
        }
        return dirty;
    }

    scroll_.SetMaxScroll(m.maxScroll);

    if (draggingScrollbar_) {
        if (m.maxScroll > 0.5f) {
            const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
            const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
            const float travel = (std::max)(1.0f, trackH - thumbH);
            const float desiredTop = (std::clamp)(y - dragGrabOffsetY_, m.scrollTrackRect.top, m.scrollTrackRect.top + travel);
            const float desiredY = ((desiredTop - m.scrollTrackRect.top) / travel) * m.maxScroll;
            const float prevY = scroll_.CurrentY();
            scroll_.SetDragTarget(desiredY);
            return std::fabs(scroll_.CurrentY() - prevY) >= 0.1f;
        }
        return false;
    }

    const HitResult prev = hover_;
    if (draw::PointInRect(x, y, bounds)) {
        hover_ = HitTest(x, y, m);
    } else {
        hover_ = {};
    }
    return (hover_.kind != prev.kind) || (hover_.index != prev.index);
}

bool TweaksView::OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) {
    pressed_ = {};
    const LayoutMetrics m = ComputeLayout(bounds);

    if (m.isSubViewMode && !confirmModal_.open && !customDnsModalOpen_) {
        if (IsActiveSubViewModalOrPopupOpen()) {
            switch (activeSidebarIdx_) {
            case kSidebarHyperCoreIndex:  return hyperCoreSubView_.OnMouseDown(x, y, m.subViewBounds);
            case kSidebarAppsIndex:       return appManagerSubView_.OnMouseDown(x, y, m.subViewBounds);
            case kSidebarStartupIndex:  return startupSubView_.OnMouseDown(x, y, m.subViewBounds);
            case kSidebarPowerIndex:      return powerSubView_.OnMouseDown(x, y, m.subViewBounds);
            case kSidebarShutdownIndex:   return shutdownSubView_.OnMouseDown(x, y, m.subViewBounds);
            case kSidebarProToolsIndex:   return proToolsSubView_.OnMouseDown(x, y, m.subViewBounds);
            case kSidebarGameConfigIndex: return gameConfigSubView_.OnMouseDown(x, y, m.subViewBounds);
            case kSidebarInventoryIndex:  return inventorySubView_.OnMouseDown(x, y, m.subViewBounds);
            default: break;
            }
        }
        if (draw::PointInRect(x, y, m.sidebarCard)) {
            const HitResult h = HitTest(x, y, m);
            if (h.kind == HitKind::SidebarGroup || h.kind == HitKind::SidebarGroupHeader) {
                pressed_ = h;
                hover_ = h;
                return true;
            }
        }
        switch (activeSidebarIdx_) {
        case kSidebarHyperCoreIndex: return hyperCoreSubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarSpeedTestIndex: return speedTestSubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarCleanerIndex:   return cleanerSubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarDuplicateFinderIndex: return duplicateFinderSubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarDriverBackupIndex:    return driverBackupSubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarKeyRemapIndex:        return keyRemapSubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarAppsIndex:      return appManagerSubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarStartupIndex:   return startupSubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarPowerIndex:      return powerSubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarShutdownIndex:   return shutdownSubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarProToolsIndex:   return proToolsSubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarGameConfigIndex: return gameConfigSubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarHealthIndex:     return healthCheckSubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarInventoryIndex:  return inventorySubView_.OnMouseDown(x, y, m.subViewBounds);
        case kSidebarAppOptimizerIndex: return appOptimizerSubView_.OnMouseDown(x, y);
        default: return false;
        }
    }

    if (!draw::PointInRect(x, y, bounds)) {
        if (searchFocused_) {
            searchFocused_ = false;
            return true;
        }
        return false;
    }

    const HitResult h = HitTest(x, y, m);

    if (customDnsModalOpen_) {
        if (h.kind == HitKind::CustomDnsField && h.index >= 0 && h.index < 3) {
            customDnsFocusField_ = h.index;
            customDnsSelectAll_ = false;
        }
        pressed_ = h;
        hover_ = h;
        return true;
    }

    if (confirmModal_.open) {
        pressed_ = h;
        hover_ = h;
        return true;
    }

    const bool wantsFocus = (h.kind == HitKind::SearchBox);
    const bool dirty = (wantsFocus != searchFocused_);
    searchFocused_ = wantsFocus;

    if (h.kind == HitKind::ScrollbarThumb) {
        draggingScrollbar_ = true;
        dragGrabOffsetY_ = y - m.scrollThumbRect.top;
        pressed_ = h;
        hover_ = h;
        return true;
    }
    if (h.kind == HitKind::ScrollbarTrack && m.maxScroll > 0.5f) {
        scroll_.SetMaxScroll(m.maxScroll);
        const float trackH = m.scrollTrackRect.bottom - m.scrollTrackRect.top;
        const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float travel = (std::max)(1.0f, trackH - thumbH);
        const float desiredTop = (std::clamp)(y - thumbH * 0.5f, m.scrollTrackRect.top, m.scrollTrackRect.top + travel);
        const float desiredY = ((desiredTop - m.scrollTrackRect.top) / travel) * m.maxScroll;
        scroll_.SetDragTarget(desiredY);
        draggingScrollbar_ = true;
        dragGrabOffsetY_ = thumbH * 0.5f;
        return true;
    }

    if (h.kind != HitKind::None) {
        pressed_ = h;
        hover_ = h;
        return true;
    }
    return dirty;
}

bool TweaksView::OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) {
    const LayoutMetrics m = ComputeLayout(bounds);

    if (m.isSubViewMode && !confirmModal_.open && !customDnsModalOpen_ &&
        pressed_.kind != HitKind::SidebarGroup && pressed_.kind != HitKind::SidebarGroupHeader) {
        pressed_ = {};
        switch (activeSidebarIdx_) {
        case kSidebarHyperCoreIndex: return hyperCoreSubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarSpeedTestIndex: return speedTestSubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarCleanerIndex:   return cleanerSubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarDuplicateFinderIndex: return duplicateFinderSubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarDriverBackupIndex:    return driverBackupSubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarKeyRemapIndex:        return keyRemapSubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarAppsIndex:      return appManagerSubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarStartupIndex:   return startupSubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarPowerIndex:      return powerSubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarShutdownIndex:   return shutdownSubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarProToolsIndex:   return proToolsSubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarGameConfigIndex: return gameConfigSubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarHealthIndex:     return healthCheckSubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarInventoryIndex:  return inventorySubView_.OnMouseUp(x, y, m.subViewBounds);
        case kSidebarAppOptimizerIndex: return appOptimizerSubView_.OnMouseUp(x, y);
        default: return false;
        }
    }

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

    if (!draw::PointInRect(x, y, bounds)) {
        return true;
    }

    const HitResult nowHit = HitTest(x, y, m);
    if (nowHit.kind != wasPressed.kind || nowHit.index != wasPressed.index) {
        return true;
    }

    switch (wasPressed.kind) {
    case HitKind::CustomDnsCancel:
    case HitKind::CustomDnsBackdrop:
        customDnsModalOpen_ = false;
        break;
    case HitKind::CustomDnsSaveOnly:
        SubmitCustomDnsModal(false);
        break;
    case HitKind::CustomDnsSaveApply:
        SubmitCustomDnsModal(true);
        break;
    case HitKind::CustomDnsField:
        break;
    case HitKind::ModalCancel:
    case HitKind::ModalBackdrop:
        confirmModal_.open = false;
        break;
    case HitKind::ModalVssCheckbox:
        if (confirmModal_.isRedRiskTweak) {
            confirmModal_.createQuickVss = !confirmModal_.createQuickVss;
        }
        break;
    case HitKind::ModalConfirm:
        ExecuteConfirmedAction();
        break;
    case HitKind::SidebarGroupHeader:
        if (wasPressed.index >= 0 && wasPressed.index < kSidebarGroupCount) {
            const int g = wasPressed.index;
            sidebarGroupExpanded_[g] = !sidebarGroupExpanded_[g];
            sidebarGroupAnimStart_[g] = sidebarGroupProgress_[g];
            sidebarGroupAnimElapsed_[g] = 0.0f;
            sidebarGroupAnimating_[g] = true;
            sidebarScroll_.SetMaxScroll(ComputeLayout(bounds).sidebarMaxScroll);
        }
        break;
    case HitKind::SidebarGroup:
        if (wasPressed.index >= 0 && wasPressed.index < kSidebarCount && wasPressed.index != activeSidebarIdx_) {
            SelectSidebarSection(wasPressed.index);
        }
        break;
    case HitKind::DnsAddCustomBtn:
        if (!IsDnsActionBusy()) {
            OpenCustomDnsModal();
        }
        break;
    case HitKind::DnsBenchmarkBtn:
        if (!IsDnsActionBusy() && onDnsBenchmark_) {
            onDnsBenchmark_();
        }
        break;
    case HitKind::DnsResetDhcpBtn:
        if (!IsDnsActionBusy() && onDnsResetDhcp_) {
            onDnsResetDhcp_();
        }
        break;
    case HitKind::DnsRowDeleteBtn:
        if (!IsDnsActionBusy() && wasPressed.index >= 0 &&
            static_cast<size_t>(wasPressed.index) < dnsProviders_.size() && onDnsRemoveCustom_) {
            const DnsServerEntry& entry = dnsProviders_[static_cast<size_t>(wasPressed.index)];
            if (entry.isCustom) {
                onDnsRemoveCustom_(entry.id);
            }
        }
        break;
    case HitKind::DnsRowApplyBtn:
        if (!IsDnsActionBusy() && wasPressed.index >= 0 &&
            static_cast<size_t>(wasPressed.index) < dnsProviders_.size() && onDnsApply_) {
            const DnsServerEntry& entry = dnsProviders_[static_cast<size_t>(wasPressed.index)];
            if (!entry.isActive) {
                onDnsApply_(entry);
            }
        }
        break;
    case HitKind::RevertGroupBtn:
        if (!AreBulkButtonsDisabled()) {
            const int gIdx = (std::clamp)(static_cast<int>(activeGroup_), 0, kGroupCount - 1);
            const int activeInGroup = (std::max)(0, groupActive_[gIdx]);
            if (activeInGroup == 0) {
                if (onRevertGroup_) {
                    onRevertGroup_(activeGroup_);
                }
            } else {
                confirmModal_.open = true;
                confirmModal_.isRevertGroup = true;
                confirmModal_.isRestartWifi = false;
                confirmModal_.hasRestoreHint = false;
                confirmModal_.isRedRiskTweak = false;
                confirmModal_.isSecurityBypass = false;
                confirmModal_.createQuickVss = false;
                confirmModal_.revertGroup = activeGroup_;
                confirmModal_.tweakId.clear();
                confirmModal_.title = L"Khôi phục nhóm " + std::wstring(kGroupLabels[gIdx]) + L"?";
                confirmModal_.message =
                    L"Thao tác này sẽ tắt và đưa " + std::to_wstring(activeInGroup) +
                    L" tối ưu hóa đang bật trong mục này về mặc định ban đầu.";
            }
        }
        break;
    case HitKind::SubTab:
        if (m.hasSubTabs && wasPressed.index >= 0 && wasPressed.index < m.subTabCount &&
            wasPressed.index != GetActiveSubTabIndex()) {
            SetActiveSubTabIndex(wasPressed.index);
            StartSubTabAnimation(m, wasPressed.index);
            scroll_.ResetToTop();
            RebuildFilter();
            if (IsServicesSubTabActive() && onRefreshProcessBreakdown_) {
                onRefreshProcessBreakdown_();
            }
        }
        break;
    case HitKind::ProcRefreshBtn:
        if (onRefreshProcessBreakdown_) {
            onRefreshProcessBreakdown_();
        }
        break;
    case HitKind::SafetyNoticeActionBtn:
        if (onReviewLegacyRisky_) {
            onReviewLegacyRisky_();
        }
        break;
    case HitKind::SafetyNoticeDismissBtn:
        DismissSafetyNotice();
        break;
    case HitKind::BannerViewNewBtn:
        if (visibleNewTweakCount_ > 0) {
            newOnlyFilter_ = true;
            searchQuery_.clear();
            scroll_.ResetToTop();
            RebuildFilter();
        }
        break;
    case HitKind::BannerDismissBtn:
        showWhatsNewBanner_ = false;
        if (onDismissWhatsNewBanner_) {
            onDismissWhatsNewBanner_();
        }
        break;
    case HitKind::NewOnlyFilterBtn:
        if (visibleNewTweakCount_ > 0) {
            newOnlyFilter_ = !newOnlyFilter_;
            scroll_.ResetToTop();
            RebuildFilter();
        } else {
            newOnlyFilter_ = false;
        }
        break;
    case HitKind::MarkAllNewSeenBtn:
        newItemIds_.clear();
        totalNewCount_ = 0;
        newOnlyFilter_ = false;
        RecomputeNewCounts();
        scroll_.ResetToTop();
        RebuildFilter();
        if (onMarkAllNewSeen_) {
            onMarkAllNewSeen_();
        }
        break;
    case HitKind::OpenWinSecBtn:
        if (!compat::GetWindowsVersionQuick().isWin10Plus()) {
            if (onLockedTweakClicked_) {
                onLockedTweakClicked_(L"Trên Windows 7/8, hãy mở Control Panel → Windows Defender để tự chỉnh bảo vệ.");
            }
        } else {
            HINSTANCE rc = ::ShellExecuteW(nullptr, L"open", L"windowsdefender://threatsettings", nullptr, nullptr, SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(rc) <= 32) {
                rc = ::ShellExecuteW(nullptr, L"open", L"windowsdefender://", nullptr, nullptr, SW_SHOWNORMAL);
            }
            if (reinterpret_cast<INT_PTR>(rc) <= 32 && onLockedTweakClicked_) {
                onLockedTweakClicked_(L"Không thể mở Windows Security tự động — hãy mở từ Start Menu.");
            }
        }
        break;
    case HitKind::WifiApplyNowBtn:
        if (!AreBulkButtonsDisabled()) {
            confirmModal_.open = true;
            confirmModal_.isRevertGroup = false;
            confirmModal_.isRestartWifi = true;
            confirmModal_.hasRestoreHint = false;
            confirmModal_.isRedRiskTweak = false;
            confirmModal_.isSecurityBypass = false;
            confirmModal_.createQuickVss = false;
            confirmModal_.tweakId.clear();
            confirmModal_.title = L"Áp dụng Wi-Fi ngay (~2 giây)?";
            confirmModal_.message =
                L"Khởi động lại bộ điều hợp Wi-Fi sẽ làm rớt mạng khoảng 2 giây để áp dụng ngay các thuộc tính trình điều khiển mới. Bạn có muốn thực hiện ngay không?";
        }
        break;
    case HitKind::SearchClear:
        if (!searchQuery_.empty()) {
            searchQuery_.clear();
            scroll_.ResetToTop();
            RebuildFilter();
        }
        searchFocused_ = true;
        break;
    case HitKind::CardBody:
    case HitKind::CardRiskPill:
        if (wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < filteredIndices_.size()) {
            const TweakViewItem& item = items_[filteredIndices_[static_cast<size_t>(wasPressed.index)]];
            if (IsItemNewQualifying(item)) {
                const std::string seenId = item.id;
                MarkLocalItemSeen(seenId);
            }
        }
        break;
    case HitKind::CardLocked:
        if (wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < filteredIndices_.size()) {
            const TweakViewItem& item = items_[filteredIndices_[static_cast<size_t>(wasPressed.index)]];
            const std::string seenId = IsItemNewQualifying(item) ? item.id : std::string();
            if (onLockedTweakClicked_) {
                const std::wstring reason = item.hardwareLockReason.empty()
                    ? L"Đã khóa trên Laptop/Wi-Fi để chống mất mạng và lỗi Driver"
                    : item.hardwareLockReason;
                onLockedTweakClicked_(reason);
            }
            if (!seenId.empty()) {
                MarkLocalItemSeen(seenId);
            }
        }
        break;
    case HitKind::CardToggle:
        if (!busy_ && wasPressed.index >= 0 && static_cast<size_t>(wasPressed.index) < filteredIndices_.size()) {
            const TweakViewItem& item = items_[filteredIndices_[static_cast<size_t>(wasPressed.index)]];
            const std::string seenId = IsItemNewQualifying(item) ? item.id : std::string();
            if (item.lockedOnCurrentHardware) {
                if (onLockedTweakClicked_) {
                    const std::wstring reason = item.hardwareLockReason.empty()
                        ? L"Đã khóa trên Laptop/Wi-Fi để chống mất mạng và lỗi Driver"
                        : item.hardwareLockReason;
                    onLockedTweakClicked_(reason);
                }
                if (!seenId.empty()) {
                    MarkLocalItemSeen(seenId);
                }
                break;
            }
            if (!item.applicable || IsTweakPending(item.id)) {
                break;
            }
            const bool targetEnable = !item.active;
            const bool needsConfirm = targetEnable &&
                (item.risk == TweakRisk::Advanced || item.warnLowRam || item.optInOnly || !item.confirmPrompt.empty());
            if (needsConfirm) {
                confirmModal_.open = true;
                confirmModal_.isRevertGroup = false;
                confirmModal_.isRestartWifi = false;
                confirmModal_.isRedRiskTweak = (item.risk == TweakRisk::Advanced);
                confirmModal_.isSecurityBypass = IsSecurityBypassTweakId(item.id);
                confirmModal_.createQuickVss = true;
                confirmModal_.tweakId = item.id;
                confirmModal_.targetEnable = true;
                confirmModal_.title = item.title;
                confirmModal_.message = item.confirmPrompt.empty()
                    ? L"Tối ưu hóa này thuộc nhóm rủi ro hoặc cần lưu ý và có thể ảnh hưởng tới tính năng bạn đang dùng. Bạn có chắc chắn muốn bật?"
                    : item.confirmPrompt;
                confirmModal_.hasRestoreHint = (!confirmModal_.isRedRiskTweak && warnRestorePointBeforeRisky_);
            } else if (onToggleTweak_) {
                onToggleTweak_(item.id, targetEnable);
            }
            if (!seenId.empty()) {
                MarkLocalItemSeen(seenId);
            }
        }
        break;
    default:
        break;
    }

    return true;
}

bool TweaksView::OnMouseWheel(float delta, const D2D1_RECT_F& bounds) {
    if (confirmModal_.open || customDnsModalOpen_) {
        return false;
    }
    lastBounds_ = bounds;
    hasLastBounds_ = true;

    const LayoutMetrics m = ComputeLayout(bounds);

    // When pointer is over the left sidebar viewport, ONLY scroll the sidebar
    if (draw::PointInRect(lastMouseX_, lastMouseY_, m.sidebarScrollViewport)) {
        sidebarScroll_.SetMaxScroll(m.sidebarMaxScroll);
        if (m.sidebarMaxScroll <= 0.5f) {
            if (sidebarScroll_.CurrentY() > 0.0f || sidebarScroll_.IsAnimating()) {
                sidebarScroll_.ResetToTop();
                return true;
            }
            return true;
        }
        const float prevTarget = sidebarScroll_.TargetY();
        sidebarScroll_.OnWheelDelta(delta);
        return sidebarScroll_.IsAnimating() || (std::fabs(sidebarScroll_.TargetY() - prevTarget) >= 0.25f);
    }

    if (m.isSubViewMode) {
        switch (activeSidebarIdx_) {
        case kSidebarHyperCoreIndex: return hyperCoreSubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarSpeedTestIndex: return speedTestSubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarCleanerIndex:   return cleanerSubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarDuplicateFinderIndex: return duplicateFinderSubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarDriverBackupIndex:    return driverBackupSubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarKeyRemapIndex:        return keyRemapSubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarAppsIndex:      return appManagerSubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarStartupIndex:   return startupSubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarPowerIndex:      return powerSubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarShutdownIndex:   return shutdownSubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarProToolsIndex:   return proToolsSubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarGameConfigIndex: return gameConfigSubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarHealthIndex:     return healthCheckSubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarInventoryIndex:  return inventorySubView_.OnMouseWheel(delta, m.subViewBounds);
        case kSidebarAppOptimizerIndex: return appOptimizerSubView_.OnMouseWheel(m.subViewBounds.left + 1.0f, m.subViewBounds.top + 1.0f, delta);
        default: return false;
        }
    }

    scroll_.SetMaxScroll(m.maxScroll);
    if (m.maxScroll <= 0.5f) {
        if (scroll_.CurrentY() > 0.0f || scroll_.IsAnimating()) {
            scroll_.ResetToTop();
            return true;
        }
        return false;
    }

    const float prevTarget = scroll_.TargetY();
    scroll_.OnWheelDelta(delta);
    return scroll_.IsAnimating() || (std::fabs(scroll_.TargetY() - prevTarget) >= 0.25f);
}

bool TweaksView::OnChar(wchar_t ch) {
    if (customDnsModalOpen_) {
        if (ch < 0x20 || ch == 0x7F) {
            return false;
        }
        std::wstring& field = ActiveCustomDnsFieldText();
        const bool isIpField = (customDnsFocusField_ == 1 || customDnsFocusField_ == 2);
        if (isIpField && !((ch >= L'0' && ch <= L'9') || ch == L'.')) {
            return false;
        }
        if (customDnsSelectAll_) {
            field.clear();
            customDnsSelectAll_ = false;
        }
        const size_t maxLen = isIpField ? 15u : 36u;
        if (field.size() >= maxLen) {
            return false;
        }
        field.push_back(ch);
        return true;
    }

    if (confirmModal_.open) {
        return false;
    }

    if (IsSubViewSectionActive()) {
        if (activeSidebarIdx_ == kSidebarAppsIndex) {
            return appManagerSubView_.OnChar(ch);
        }
        if (activeSidebarIdx_ == kSidebarStartupIndex) {
            return startupSubView_.OnChar(ch);
        }
        return false;
    }

    if (!searchFocused_) {
        return false;
    }
    if (ch < 0x20 || ch == 0x7F) {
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

bool TweaksView::OnKeyDown(WPARAM vk) {
    if (customDnsModalOpen_) {
        if (vk == VK_ESCAPE) {
            customDnsModalOpen_ = false;
            return true;
        }
        if (vk == VK_TAB) {
            const bool shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            customDnsFocusField_ = shift ? ((customDnsFocusField_ + 2) % 3) : ((customDnsFocusField_ + 1) % 3);
            customDnsSelectAll_ = false;
            return true;
        }
        if (vk == VK_RETURN) {
            if (IsCustomDnsValid(nullptr)) {
                SubmitCustomDnsModal(true);
            } else {
                customDnsFocusField_ = (customDnsFocusField_ + 1) % 3;
                customDnsSelectAll_ = false;
            }
            return true;
        }
        if (vk == VK_BACK || vk == VK_DELETE) {
            std::wstring& field = ActiveCustomDnsFieldText();
            if (customDnsSelectAll_) {
                field.clear();
                customDnsSelectAll_ = false;
                return true;
            }
            if (!field.empty()) {
                field.pop_back();
                return true;
            }
            return false;
        }
        const bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (ctrl && vk == 'A') {
            customDnsSelectAll_ = !ActiveCustomDnsFieldText().empty();
            return true;
        }
        if (ctrl && vk == 'V') {
            PasteClipboardIntoCustomDnsField();
            return true;
        }
        return false;
    }

    if (confirmModal_.open) {
        if (vk == VK_ESCAPE) {
            confirmModal_.open = false;
            return true;
        }
        if (vk == VK_RETURN) {
            ExecuteConfirmedAction();
            return true;
        }
        return false;
    }

    if (IsSubViewSectionActive()) {
        if (activeSidebarIdx_ == kSidebarHyperCoreIndex) {
            return hyperCoreSubView_.OnKeyDown(vk);
        }
        if (activeSidebarIdx_ == kSidebarAppsIndex) {
            return appManagerSubView_.OnKeyDown(vk);
        }
        if (activeSidebarIdx_ == kSidebarStartupIndex) {
            return startupSubView_.OnKeyDown(vk);
        }
        if (activeSidebarIdx_ == kSidebarPowerIndex) {
            return powerSubView_.OnKeyDown(vk);
        }
        if (activeSidebarIdx_ == kSidebarShutdownIndex) {
            return shutdownSubView_.OnKeyDown(vk);
        }
        if (activeSidebarIdx_ == kSidebarProToolsIndex) {
            return proToolsSubView_.OnKeyDown(vk);
        }
        if (activeSidebarIdx_ == kSidebarGameConfigIndex) {
            return gameConfigSubView_.OnKeyDown(vk);
        }
        if (activeSidebarIdx_ == kSidebarHealthIndex) {
            return healthCheckSubView_.OnKeyDown(vk);
        }
        if (activeSidebarIdx_ == kSidebarInventoryIndex) {
            return inventorySubView_.OnKeyDown(vk);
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
            searchQuery_.pop_back();
            scroll_.ResetToTop();
            RebuildFilter();
            return true;
        }
        return false;
    }

    const bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (ctrl && vk == 'V') {
        PasteClipboardIntoSearch();
        return true;
    }

    return false;
}

bool TweaksView::OnKeyUp(WPARAM vk) {
    if (confirmModal_.open || customDnsModalOpen_) {
        return false;
    }
    if (IsSubViewSectionActive()) {
        if (activeSidebarIdx_ == kSidebarHyperCoreIndex) {
            return hyperCoreSubView_.OnKeyUp(vk);
        }
        if (activeSidebarIdx_ == kSidebarInventoryIndex) {
            return inventorySubView_.OnKeyUp(vk);
        }
    }
    return false;
}

void TweaksView::OnDeactivate() {
    searchFocused_ = false;
    draggingScrollbar_ = false;
    confirmModal_.open = false;
    customDnsModalOpen_ = false;
    scroll_.JumpTo(scroll_.CurrentY());
    sidebarScroll_.JumpTo(sidebarScroll_.CurrentY());
    for (int g = 0; g < kSidebarGroupCount; ++g) {
        if (sidebarGroupAnimating_[g]) {
            sidebarGroupProgress_[g] = sidebarGroupExpanded_[g] ? 1.0f : 0.0f;
            sidebarGroupAnimating_[g] = false;
        }
    }
    if (sidebarAnimating_) {
        sidebarPillCurrentY_ = sidebarPillTargetY_;
        sidebarAnimating_ = false;
    }
    ClearIconBitmaps();
    hyperCoreSubView_.OnDeactivate();
    speedTestSubView_.OnDeactivate();
    cleanerSubView_.OnDeactivate();
    appManagerSubView_.OnDeactivate();
    startupSubView_.OnDeactivate();
    powerSubView_.OnDeactivate();
    shutdownSubView_.OnDeactivate();
    proToolsSubView_.OnDeactivate();
    gameConfigSubView_.OnDeactivate();
    healthCheckSubView_.OnDeactivate();
    inventorySubView_.OnDeactivate();
    appOptimizerSubView_.OnDeactivate();
    InvalidateCardLayoutCache();
    lastMouseX_ = -1.0f;
    lastMouseY_ = -1.0f;
    hover_ = {};
    pressed_ = {};
}

void TweaksView::OnDiscardDeviceResources() noexcept {
    ClearIconBitmaps();
    hyperCoreSubView_.OnDiscardDeviceResources();
    speedTestSubView_.OnDiscardDeviceResources();
    cleanerSubView_.OnDiscardDeviceResources();
    duplicateFinderSubView_.OnDiscardDeviceResources();
    driverBackupSubView_.OnDiscardDeviceResources();
    keyRemapSubView_.OnDiscardDeviceResources();
    appManagerSubView_.OnDiscardDeviceResources();
    startupSubView_.OnDiscardDeviceResources();
    powerSubView_.OnDiscardDeviceResources();
    shutdownSubView_.OnDiscardDeviceResources();
    proToolsSubView_.OnDiscardDeviceResources();
    gameConfigSubView_.OnDiscardDeviceResources();
    healthCheckSubView_.OnDiscardDeviceResources();
    inventorySubView_.OnDiscardDeviceResources();
    appOptimizerSubView_.OnDiscardDeviceResources();
    InvalidateCardLayoutCache();
    ReleaseCachedBrushes();
}

bool TweaksView::WantsHandCursor() const noexcept {
    if (draggingScrollbar_) {
        return true;
    }
    if (IsSubViewSectionActive() && !confirmModal_.open && !customDnsModalOpen_) {
        if (hover_.kind == HitKind::SidebarGroup || hover_.kind == HitKind::SidebarGroupHeader) {
            return true;
        }
        switch (activeSidebarIdx_) {
        case kSidebarHyperCoreIndex: return hyperCoreSubView_.WantsHandCursor();
        case kSidebarSpeedTestIndex: return speedTestSubView_.WantsHandCursor();
        case kSidebarCleanerIndex:   return cleanerSubView_.WantsHandCursor();
        case kSidebarDuplicateFinderIndex: return duplicateFinderSubView_.WantsHandCursor();
        case kSidebarDriverBackupIndex:    return driverBackupSubView_.WantsHandCursor();
        case kSidebarKeyRemapIndex:        return keyRemapSubView_.WantsHandCursor();
        case kSidebarAppsIndex:      return appManagerSubView_.WantsHandCursor();
        case kSidebarStartupIndex:   return startupSubView_.WantsHandCursor();
        case kSidebarPowerIndex:      return powerSubView_.WantsHandCursor();
        case kSidebarShutdownIndex:   return shutdownSubView_.WantsHandCursor();
        case kSidebarProToolsIndex:   return proToolsSubView_.WantsHandCursor();
        case kSidebarGameConfigIndex: return gameConfigSubView_.WantsHandCursor();
        case kSidebarHealthIndex:     return healthCheckSubView_.WantsHandCursor();
        case kSidebarInventoryIndex:  return inventorySubView_.WantsHandCursor();
        case kSidebarAppOptimizerIndex: return appOptimizerSubView_.GetDesiredCursor() == UiCursor::Hand;
        default: break;
        }
    }
    switch (hover_.kind) {
    case HitKind::SidebarGroupHeader:
    case HitKind::SidebarGroup:
    case HitKind::SearchClear:
    case HitKind::RevertGroupBtn:
    case HitKind::SubTab:
    case HitKind::ProcRefreshBtn:
    case HitKind::SafetyNoticeActionBtn:
    case HitKind::SafetyNoticeDismissBtn:
    case HitKind::BannerViewNewBtn:
    case HitKind::BannerDismissBtn:
    case HitKind::NewOnlyFilterBtn:
    case HitKind::MarkAllNewSeenBtn:
    case HitKind::WifiApplyNowBtn:
    case HitKind::OpenWinSecBtn:
    case HitKind::CardRiskPill:
    case HitKind::CardToggle:
    case HitKind::CardLocked:
        return true;
    case HitKind::CardBody:
        if (hover_.index >= 0 && static_cast<size_t>(hover_.index) < filteredIndices_.size()) {
            return IsItemNewQualifying(items_[filteredIndices_[static_cast<size_t>(hover_.index)]]);
        }
        return false;
    case HitKind::DnsAddCustomBtn:
    case HitKind::DnsResetDhcpBtn:
    case HitKind::DnsBenchmarkBtn:
    case HitKind::DnsRowApplyBtn:
    case HitKind::DnsRowDeleteBtn:
    case HitKind::ScrollbarThumb:
    case HitKind::ScrollbarTrack:
    case HitKind::ModalCancel:
    case HitKind::ModalConfirm:
    case HitKind::ModalVssCheckbox:
    case HitKind::CustomDnsCancel:
        return true;
    case HitKind::CustomDnsSaveOnly:
    case HitKind::CustomDnsSaveApply:
        return IsCustomDnsValid(nullptr);
    default:
        return false;
    }
}

UiCursor TweaksView::GetDesiredCursor() const noexcept {
    if (draggingScrollbar_) {
        return UiCursor::Hand;
    }
    if (customDnsModalOpen_) {
        if (hover_.kind == HitKind::CustomDnsField) {
            return UiCursor::IBeam;
        }
        return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
    }
    if (confirmModal_.open) {
        return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
    }
    if (IsSubViewSectionActive()) {
        if (hover_.kind == HitKind::SidebarGroup) {
            return UiCursor::Hand;
        }
        switch (activeSidebarIdx_) {
        case kSidebarAppsIndex:
            return appManagerSubView_.GetDesiredCursor();
        case kSidebarStartupIndex:
            return startupSubView_.GetDesiredCursor();
        case kSidebarHyperCoreIndex:
            return hyperCoreSubView_.GetDesiredCursor();
        case kSidebarSpeedTestIndex:
            return speedTestSubView_.WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
        case kSidebarCleanerIndex:
            return cleanerSubView_.WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
        case kSidebarDuplicateFinderIndex:
            return duplicateFinderSubView_.WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
        case kSidebarDriverBackupIndex:
            return driverBackupSubView_.WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
        case kSidebarKeyRemapIndex:
            return keyRemapSubView_.WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
        case kSidebarPowerIndex:
            return powerSubView_.WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
        case kSidebarShutdownIndex:
            return shutdownSubView_.WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
        case kSidebarProToolsIndex:
            return proToolsSubView_.GetDesiredCursor();
        case kSidebarGameConfigIndex:
            return gameConfigSubView_.GetDesiredCursor();
        case kSidebarHealthIndex:
            return healthCheckSubView_.GetDesiredCursor();
        case kSidebarInventoryIndex:
            return inventorySubView_.GetDesiredCursor();
        case kSidebarAppOptimizerIndex:
            return appOptimizerSubView_.GetDesiredCursor();
        default:
            return UiCursor::Arrow;
        }
    }
    if (hover_.kind == HitKind::SearchBox) {
        return UiCursor::IBeam;
    }
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

bool TweaksView::HasOpenDropdown() const noexcept {
    if (activeSidebarIdx_ == kSidebarHyperCoreIndex) {
        return hyperCoreSubView_.HasOpenDropdown();
    }
    if (activeSidebarIdx_ == kSidebarPowerIndex) {
        return powerSubView_.HasOpenDropdown();
    }
    if (activeSidebarIdx_ == kSidebarShutdownIndex) {
        return shutdownSubView_.HasOpenDropdown();
    }
    return false;
}

bool TweaksView::CloseOpenDropdown() noexcept {
    if (activeSidebarIdx_ == kSidebarHyperCoreIndex) {
        return hyperCoreSubView_.CloseOpenDropdown();
    }
    if (activeSidebarIdx_ == kSidebarPowerIndex) {
        return powerSubView_.CloseOpenDropdown();
    }
    if (activeSidebarIdx_ == kSidebarShutdownIndex) {
        return shutdownSubView_.CloseOpenDropdown();
    }
    return false;
}

bool TweaksView::HasFocusedSearch() const noexcept {
    if (confirmModal_.open || customDnsModalOpen_) {
        return false;
    }
    if (IsSubViewSectionActive()) {
        if (activeSidebarIdx_ == kSidebarAppsIndex) {
            return appManagerSubView_.HasFocusedSearch();
        }
        if (activeSidebarIdx_ == kSidebarStartupIndex) {
            return startupSubView_.HasFocusedSearch();
        }
        return false;
    }
    if (IsDnsSectionActive()) {
        return false;
    }
    return searchFocused_;
}

bool TweaksView::BlurFocusedSearch() noexcept {
    if (IsSubViewSectionActive()) {
        if (activeSidebarIdx_ == kSidebarAppsIndex) {
            return appManagerSubView_.BlurFocusedSearch();
        }
        if (activeSidebarIdx_ == kSidebarStartupIndex) {
            return startupSubView_.BlurFocusedSearch();
        }
        return false;
    }
    if (!searchFocused_) {
        return false;
    }
    searchFocused_ = false;
    return true;
}

bool TweaksView::UpdateAnimation(float dtSeconds) {
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    bool anyActive = false;

    const bool scrollMoved = scroll_.Update(dt);
    if (scrollMoved) {
        anyActive = true;
        if (!scroll_.IsAnimating() && hasLastBounds_ && !draggingScrollbar_ && !confirmModal_.open &&
            !customDnsModalOpen_ && !IsSubViewSectionActive() &&
            draw::PointInRect(lastMouseX_, lastMouseY_, lastBounds_)) {
            const LayoutMetrics m = ComputeLayout(lastBounds_);
            hover_ = HitTest(lastMouseX_, lastMouseY_, m);
        }
    }
    if (scroll_.IsAnimating()) {
        anyActive = true;
    }

    if (sidebarScroll_.Update(dt) || sidebarScroll_.IsAnimating()) {
        anyActive = true;
    }

    for (int g = 0; g < kSidebarGroupCount; ++g) {
        if (!sidebarGroupAnimating_[g]) {
            continue;
        }
        sidebarGroupAnimElapsed_[g] += dt;
        const float target = sidebarGroupExpanded_[g] ? 1.0f : 0.0f;
        const float t = sidebarGroupAnimElapsed_[g] / kSidebarGroupAnimSec;
        if (t >= 1.0f) {
            sidebarGroupProgress_[g] = target;
            sidebarGroupAnimating_[g] = false;
            anyActive = true;
        } else {
            const float k = EaseOutCubic(t);
            sidebarGroupProgress_[g] = sidebarGroupAnimStart_[g] + (target - sidebarGroupAnimStart_[g]) * k;
            anyActive = true;
        }
    }
    if (hasLastBounds_ && anyActive) {
        const LayoutMetrics m = ComputeLayout(lastBounds_);
        sidebarScroll_.SetMaxScroll(m.sidebarMaxScroll);
    }

    if (sidebarAnimating_) {
        sidebarAnimElapsed_ += dt;
        const float t = sidebarAnimElapsed_ / kSidebarAnimSec;
        if (t >= 1.0f) {
            sidebarPillCurrentY_ = sidebarPillTargetY_;
            sidebarAnimating_ = false;
            anyActive = true;
        } else {
            const float k = EaseOutCubic(t);
            sidebarPillCurrentY_ = sidebarPillStartY_ + (sidebarPillTargetY_ - sidebarPillStartY_) * k;
            anyActive = true;
        }
    }

    if (subTabAnimating_) {
        subTabElapsed_ += dt;
        const float t = subTabElapsed_ / kSubTabAnimSec;
        if (t >= 1.0f) {
            subTabCurX_ = subTabTargetX_;
            subTabCurW_ = subTabTargetW_;
            subTabAnimating_ = false;
            anyActive = true;
        } else {
            const float k = EaseOutCubic(t);
            subTabCurX_ = subTabStartX_ + (subTabTargetX_ - subTabStartX_) * k;
            subTabCurW_ = subTabStartW_ + (subTabTargetW_ - subTabStartW_) * k;
            anyActive = true;
        }
    }

    for (auto& kv : toggleAnims_) {
        ToggleAnimState& st = kv.second;
        if (!st.animating) {
            continue;
        }
        st.elapsed += dt;
        const float t = st.elapsed / kToggleAnimSec;
        if (t >= 1.0f) {
            st.pos = st.targetPos;
            st.animating = false;
            anyActive = true;
        } else {
            const float k = EaseOutCubic(t);
            st.pos = st.startPos + (st.targetPos - st.startPos) * k;
            anyActive = true;
        }
    }

    if (IsSubViewSectionActive()) {
        switch (activeSidebarIdx_) {
        case kSidebarHyperCoreIndex: anyActive = hyperCoreSubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarSpeedTestIndex: anyActive = speedTestSubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarCleanerIndex:   anyActive = cleanerSubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarDuplicateFinderIndex: anyActive = duplicateFinderSubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarDriverBackupIndex:    anyActive = driverBackupSubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarKeyRemapIndex:        anyActive = keyRemapSubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarAppsIndex:      anyActive = appManagerSubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarStartupIndex:   anyActive = startupSubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarPowerIndex:      anyActive = powerSubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarShutdownIndex:   anyActive = shutdownSubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarProToolsIndex:   anyActive = proToolsSubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarGameConfigIndex: anyActive = gameConfigSubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarHealthIndex:     anyActive = healthCheckSubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarInventoryIndex:  anyActive = inventorySubView_.UpdateAnimation(dt) || anyActive; break;
        case kSidebarAppOptimizerIndex: anyActive = appOptimizerSubView_.UpdateAnimation(dt) || anyActive; break;
        default: break;
        }
    }

    return anyActive;
}

bool TweaksView::NeedsAnimation() const noexcept {
    if (scroll_.IsAnimating() || sidebarScroll_.IsAnimating() || sidebarAnimating_ || subTabAnimating_) {
        return true;
    }
    for (int g = 0; g < kSidebarGroupCount; ++g) {
        if (sidebarGroupAnimating_[g]) {
            return true;
        }
    }
    for (const auto& kv : toggleAnims_) {
        if (kv.second.animating) {
            return true;
        }
    }
    if (IsSubViewSectionActive()) {
        switch (activeSidebarIdx_) {
        case kSidebarHyperCoreIndex: return hyperCoreSubView_.NeedsAnimation();
        case kSidebarSpeedTestIndex: return speedTestSubView_.NeedsAnimation();
        case kSidebarCleanerIndex:   return cleanerSubView_.NeedsAnimation();
        case kSidebarDuplicateFinderIndex: return duplicateFinderSubView_.NeedsAnimation();
        case kSidebarDriverBackupIndex:    return driverBackupSubView_.NeedsAnimation();
        case kSidebarKeyRemapIndex:        return keyRemapSubView_.NeedsAnimation();
        case kSidebarAppsIndex:      return appManagerSubView_.NeedsAnimation();
        case kSidebarStartupIndex:   return startupSubView_.NeedsAnimation();
        case kSidebarPowerIndex:      return powerSubView_.NeedsAnimation();
        case kSidebarShutdownIndex:   return shutdownSubView_.NeedsAnimation();
        case kSidebarProToolsIndex:   return proToolsSubView_.NeedsAnimation();
        case kSidebarGameConfigIndex: return gameConfigSubView_.NeedsAnimation();
        case kSidebarHealthIndex:     return healthCheckSubView_.NeedsAnimation();
        case kSidebarInventoryIndex:  return inventorySubView_.NeedsAnimation();
        case kSidebarAppOptimizerIndex: return appOptimizerSubView_.NeedsAnimation();
        default: break;
        }
    }
    return false;
}

void TweaksView::OpenCustomDnsModal() {
    customDnsModalOpen_ = true;
    customDnsFocusField_ = 0;
    customDnsSelectAll_ = false;
    customDnsName_.clear();
    customDnsPrimary_.clear();
    customDnsSecondary_.clear();
    pressed_ = {};
}

bool TweaksView::IsCustomDnsValid(std::wstring* outHint) const {
    const std::wstring nameTrim = TrimWhitespaceSimple(customDnsName_);
    const std::wstring priTrim = TrimWhitespaceSimple(customDnsPrimary_);
    const std::wstring secTrim = TrimWhitespaceSimple(customDnsSecondary_);

    if (priTrim.empty()) {
        if (outHint) {
            *outHint = L"Nhập địa chỉ DNS Chính dạng IPv4 (ví dụ: 1.1.1.1)";
        }
        return false;
    }
    if (!DnsOptimizer::ValidateIpv4(priTrim)) {
        if (outHint) {
            *outHint = L"Địa chỉ DNS Chính không đúng định dạng IPv4";
        }
        return false;
    }
    if (!secTrim.empty() && !DnsOptimizer::ValidateIpv4(secTrim)) {
        if (outHint) {
            *outHint = L"Địa chỉ DNS Phụ không đúng định dạng IPv4";
        }
        return false;
    }
    if (nameTrim.empty()) {
        if (outHint) {
            *outHint = L"Vui lòng nhập tên hiển thị cho máy chủ DNS";
        }
        return false;
    }
    if (outHint) {
        *outHint = L"✓ Địa chỉ IPv4 hợp lệ";
    }
    return true;
}

std::wstring& TweaksView::ActiveCustomDnsFieldText() noexcept {
    if (customDnsFocusField_ == 1) {
        return customDnsPrimary_;
    }
    if (customDnsFocusField_ == 2) {
        return customDnsSecondary_;
    }
    return customDnsName_;
}

void TweaksView::SubmitCustomDnsModal(bool applyNow) {
    if (!IsCustomDnsValid(nullptr)) {
        return;
    }
    const std::wstring nameTrim = TrimWhitespaceSimple(customDnsName_);
    const std::wstring priTrim = TrimWhitespaceSimple(customDnsPrimary_);
    const std::wstring secTrim = TrimWhitespaceSimple(customDnsSecondary_);
    customDnsModalOpen_ = false;
    if (onDnsAddCustom_) {
        onDnsAddCustom_(nameTrim, priTrim, secTrim, applyNow);
    }
}

void TweaksView::PasteClipboardIntoCustomDnsField() {
    if (!::OpenClipboard(nullptr)) {
        return;
    }
    HANDLE hData = ::GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const auto* raw = static_cast<const wchar_t*>(::GlobalLock(hData));
        if (raw) {
            std::wstring& field = ActiveCustomDnsFieldText();
            const bool isIpField = (customDnsFocusField_ == 1 || customDnsFocusField_ == 2);
            const size_t maxLen = isIpField ? 15u : 36u;
            if (customDnsSelectAll_) {
                field.clear();
                customDnsSelectAll_ = false;
            }
            for (const wchar_t* p = raw; *p != L'\0' && field.size() < maxLen; ++p) {
                const wchar_t ch = *p;
                if (ch < 0x20 || ch == 0x7F) {
                    continue;
                }
                if (isIpField && !((ch >= L'0' && ch <= L'9') || ch == L'.')) {
                    continue;
                }
                field.push_back(ch);
            }
            ::GlobalUnlock(hData);
        }
    }
    ::CloseClipboard();
}

void TweaksView::ExecuteConfirmedAction() {
    const bool isRevert = confirmModal_.isRevertGroup;
    const bool isRestartWifi = confirmModal_.isRestartWifi;
    const bool isRedRisk = confirmModal_.isRedRiskTweak;
    const bool createVss = confirmModal_.createQuickVss;
    const TweakMainGroup group = confirmModal_.revertGroup;
    const std::string tweakId = confirmModal_.tweakId;
    const bool targetEnable = confirmModal_.targetEnable;
    confirmModal_.open = false;
    confirmModal_.isRestartWifi = false;

    if (busy_) {
        return;
    }
    if (isRestartWifi) {
        if (onRestartWifiAdapter_) {
            onRestartWifiAdapter_();
        }
    } else if (isRevert) {
        if (pendingIds_.empty() && onRevertGroup_) {
            onRevertGroup_(group);
        }
    } else if (!tweakId.empty() && !IsTweakPending(tweakId)) {
        if (isRedRisk && onToggleTweakWithVss_) {
            onToggleTweakWithVss_(tweakId, targetEnable, createVss);
        } else if (onToggleTweak_) {
            onToggleTweak_(tweakId, targetEnable);
        }
    }
}

void TweaksView::PasteClipboardIntoSearch() {
    if (!::OpenClipboard(nullptr)) {
        return;
    }
    HANDLE hData = ::GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const auto* raw = static_cast<const wchar_t*>(::GlobalLock(hData));
        if (raw) {
            for (const wchar_t* p = raw; *p != L'\0' && searchQuery_.size() < kMaxSearchLen; ++p) {
                if (*p >= 0x20 && *p != 0x7F) {
                    searchQuery_.push_back(*p);
                }
            }
            ::GlobalUnlock(hData);
            scroll_.ResetToTop();
            RebuildFilter();
        }
    }
    ::CloseClipboard();
}

} // namespace volt
