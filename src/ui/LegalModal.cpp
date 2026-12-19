#include "ui/LegalModal.h"

#include "core/AppBrand.h"
#include "ui/BrandAssets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>

namespace volt {
namespace {

struct LegalSectionDef {
    std::wstring_view num;
    std::wstring_view title;
    std::wstring body;
};

const std::array<LegalSectionDef, 6>& GetTermsSections() {
    static const std::array<LegalSectionDef, 6> kSections = {{
        {
            L"01",
            L"Phạm vi tối ưu hệ thống, Overdrive & HYPERCORE EXTREME",
            std::wstring(kAppFullTitle) + L" tối ưu Windows 10 và Windows 11 (64-bit) trực tiếp bằng API thuần Win32, Registry, Power Plan và quản lý tiến trình. Chế độ Overdrive hoạt động tạm thời trong phiên chơi game và tự động hoàn tác sạch khi tắt hoặc khi tắt máy Windows; các gói HYPERCORE EXTREME và 173 tinh chỉnh chuyên sâu cho phép tối ưu bền vững kèm cơ chế sao lưu trạng thái gốc lần chạm đầu tiên."
        },
        {
            L"02",
            L"Khuyến nghị tạo điểm khôi phục Windows (VSS)",
            L"Trước khi bật HYPERCORE Cấp Cao, chạy gỡ ứng dụng mặc định (Microsoft Debloat) hoặc thực hiện chia/gộp phân vùng ổ đĩa, bạn nên tạo một điểm khôi phục Windows hợp lệ (trạng thái \"Hợp lệ (VSS OK)\") trong mục Cài đặt → Sao lưu. Điều này đảm bảo bạn luôn có thể khôi phục toàn diện hệ thống nếu thay đổi cấu hình không phù hợp với phần mềm chuyên biệt."
        },
        {
            L"03",
            L"Cơ chế khóa bảo vệ Wi-Fi & Driver tự động theo phần cứng",
            L"Sora Utility tự động nhận diện thiết bị là Laptop hay PC Desktop (qua ACPI, SMBIOS và trạng thái card mạng thực). Trên Laptop hoặc máy chỉ dùng Wi-Fi, các tinh chỉnh can thiệp sâu vào driver card mạng, NIC MSI Mode và nguồn điện Wi-Fi sẽ tự động bị khóa an toàn để chống mất mạng. Các dịch vụ lõi (WlanSvc, RmSvc, NlaSvc, Dhcp, Dnscache, Ndu, VSS, swprv) luôn được bảo vệ tuyệt đối; mọi thay đổi DNS đều được kiểm chứng sống trong 2 giây và tự hoàn tác về DHCP nếu nhà mạng chặn."
        },
        {
            L"04",
            L"Minh bạch việc tự tải & thực thi công cụ trong thư mục tools/",
            L"Để cung cấp đầy đủ tính năng nâng cao mà vẫn giữ lõi ứng dụng gọn nhẹ, Sora Utility quản lý danh mục công cụ chính chủ trong tệp config/tools_manifest.json gồm: adb.exe (Google Android Platform-Tools), RAMMap64.exe, sync64.exe và autorunsc64.exe (Microsoft Sysinternals). Ứng dụng chỉ kiểm tra chữ ký đầu tệp thực thi PE (MZ), hàm băm SHA-256 (nếu khai báo), lưu tập trung trong thư mục tools/ và chỉ chạy ẩn hoàn toàn khi bạn sử dụng tính năng tương ứng."
        },
        {
            L"05",
            L"Quyền chủ động với mô-đun gỡ lớp bảo mật (VBS / Spectre / Defender)",
            L"Các tùy chọn giảm tải lớp bảo mật hệ thống trong HYPERCORE EXTREME (VBS/HVCI, Spectre/Meltdown, SmartScreen và chính sách Windows Defender) mặc định luôn ở trạng thái TẮT ở mức Cơ bản và Trung bình. Việc bật các mô-đun này hoàn toàn do người dùng tự quyết định (tôn trọng cơ chế Windows Tamper Protection, không vô hiệu hóa tường lửa BFE/MpsSvc) và có thể hoàn tác về nguyên bản bất cứ lúc nào."
        },
        {
            L"06",
            L"Bản quyền phần mềm & hỗ trợ cộng đồng Discord",
            std::wstring(kAppFullTitle) + L" được phát hành miễn phí cho mục đích tối ưu máy tính cá nhân. Người dùng không được phép đóng gói lại, can thiệp mã nhị phân hoặc phân phối dưới tên thương hiệu sai lệch. Nếu gặp lỗi hệ thống, cần tư vấn cấu hình hoặc báo cáo sự cố, hãy tham gia máy chủ Discord chính thức của cộng đồng Sora Utility để được hỗ trợ nhanh chóng."
        }
    }};
    return kSections;
}

const std::array<LegalSectionDef, 5>& GetPrivacySections() {
    static const std::array<LegalSectionDef, 5> kSections = {{
        {
            L"01",
            L"Lưu trữ cục bộ 100% — Mật khẩu băm SHA-256 + Salt (Windows CNG)",
            L"Toàn bộ cấu hình ứng dụng (config/*.json), bản sao lưu nguyên bản Registry/Dịch vụ/Power Plan, nhật ký kiểm toán và danh sách tài khoản cục bộ (local_accounts.json) được lưu trữ 100% ngay trên máy tính của bạn bằng cơ chế ghi nguyên tử an toàn. Mật khẩu tài khoản cục bộ tuyệt đối KHÔNG bao giờ lưu dạng văn bản thô — ứng dụng sinh muối ngẫu nhiên 16 byte và băm SHA-256 trực tiếp qua thư viện mật mã Windows CNG (bcrypt.lib)."
        },
        {
            L"02",
            L"Không thu thập tệp cá nhân, lịch sử trình duyệt hay telemetry ẩn",
            L"Sora Utility cam kết không đọc, không thu thập và không gửi ra ngoài bất kỳ tài liệu cá nhân, hình ảnh, lịch sử duyệt web, mật khẩu, nội dung clipboard hay dữ liệu theo dõi hành vi ngầm nào. Mọi quá trình quét rác hoặc tối ưu bộ nhớ chỉ xử lý siêu dữ liệu tạm của hệ điều hành ngay tại máy."
        },
        {
            L"03",
            L"Minh bạch 100% các kết nối mạng chủ động",
            L"Ứng dụng chỉ khởi tạo kết nối mạng khi có nhu cầu rõ ràng: (1) đồng bộ công cụ chính chủ từ dl.google.com và download.sysinternals.com vào thư mục tools/; (2) đo tốc độ mạng qua Cloudflare Edge (speed.cloudflare.com) khi bạn bấm Kiểm tra tốc độ; (3) kiểm chứng phân giải DNS sống (www.google.com, one.one.one.one) khi đổi DNS; và (4) đăng nhập OAuth Discord/Google qua trình duyệt mặc định với cổng nội bộ 127.0.0.1 khi bạn chủ động chọn."
        },
        {
            L"04",
            L"Mục đích yêu cầu quyền Quản trị viên (Administrator)",
            L"Windows bắt buộc quyền Administrator để đọc và điều chỉnh các thiết lập cấp hệ thống gồm: gói điện năng (Power Plan), khóa tối ưu HKLM Registry, dịch vụ hệ thống và lịch trình nền (Task Scheduler), tạo/khôi phục điểm khôi phục VSS, xả bộ nhớ đệm Standby RAM và quản lý phân vùng ổ đĩa."
        },
        {
            L"05",
            L"Quyền xóa tài khoản cục bộ & hoàn tác 100% mọi thay đổi",
            L"Bạn luôn nắm toàn quyền kiểm soát dữ liệu của mình: có thể đăng xuất (xóa ngay phiên auth_session.json), xóa tài khoản cục bộ, khôi phục toàn bộ tinh chỉnh về trạng thái nguyên bản của Windows bằng nút \"Đặt lại mặc định\" / \"Hoàn tác HYPERCORE\", hoặc xóa hoàn toàn thư mục config/ và tools/ bất cứ lúc nào mà không để lại dữ liệu đám mây."
        }
    }};
    return kSections;
}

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

ID2D1LinearGradientBrush* CreateHorizGradBrush(ID2D1RenderTarget* rt,
                                               const D2D1_COLOR_F& c0,
                                               const D2D1_COLOR_F& c1) noexcept {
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
        D2D1::Point2F(1.0f, 0.0f));
    if (FAILED(rt->CreateLinearGradientBrush(props, sc.ptr, &br))) {
        return nullptr;
    }
    return br;
}

IDWriteTextFormat* CreateTextFmt(IDWriteFactory* dw,
                                 float size,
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
        size,
        L"vi-VN",
        &fmt);
    if (FAILED(hr) || !fmt) {
        hr = dw->CreateTextFormat(
            Theme::FONT_FAMILY_FALLBACK,
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            size,
            L"vi-VN",
            &fmt);
    }
    return SUCCEEDED(hr) ? fmt : nullptr;
}

} // namespace

LegalModal::~LegalModal() noexcept {
    ReleaseSectionLayouts();
    ReleaseDeviceResources();
    ReleaseIndependentResources();
}

void LegalModal::Open(LegalTab tab, bool fromRegisterFlow) noexcept {
    open_ = true;
    activeTab_ = tab;
    fromRegisterFlow_ = fromRegisterFlow;
    scroll_.ResetToTop();
    draggingScrollbar_ = false;
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
    layoutDirty_ = true;
}

void LegalModal::Close() noexcept {
    open_ = false;
    draggingScrollbar_ = false;
    hover_ = HitKind::None;
    pressed_ = HitKind::None;
    scroll_.ResetToTop();
}

void LegalModal::SetOnAccept(std::function<void(bool fromRegisterFlow)> cb) {
    onAccept_ = std::move(cb);
}

void LegalModal::SetOnClose(std::function<void()> cb) {
    onClose_ = std::move(cb);
}

void LegalModal::EnsureDeviceResources(const UiResources& ui) noexcept {
    if (!ui.rt) {
        return;
    }
    if (cachedRt_ != ui.rt) {
        ReleaseDeviceResources();
        cachedRt_ = ui.rt;
    }
    if (!brAcceptBtn_) {
        brAcceptBtn_ = CreateHorizGradBrush(ui.rt, Theme::AUTH36_BTN_GRAD_START, Theme::AUTH36_BTN_GRAD_END);
    }
    if (!brAcceptBtnHover_) {
        brAcceptBtnHover_ = CreateHorizGradBrush(ui.rt, Theme::BTN_PRIMARY_HOVER_TOP, Theme::AUTH36_BTN_GRAD_START);
    }
}

void LegalModal::EnsureIndependentResources(const UiResources& ui) noexcept {
    if (ui.factory && cachedFactory_ != ui.factory) {
        SafeRelease(roundStrokeStyle_);
        cachedFactory_ = ui.factory;
    }
    if (ui.factory && !roundStrokeStyle_) {
        const auto props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
        ui.factory->CreateStrokeStyle(props, nullptr, 0, &roundStrokeStyle_);
    }

    if (ui.dw && cachedDw_ != ui.dw) {
        ReleaseSectionLayouts();
        SafeRelease(fontTabSemi_);
        SafeRelease(fontSecTitle_);
        SafeRelease(fontSecNum_);
        SafeRelease(fontSecBody_);
        SafeRelease(fontBtnSemi_);
        cachedDw_ = ui.dw;
        layoutDirty_ = true;
    }
    if (ui.dw) {
        if (!fontTabSemi_) {
            fontTabSemi_ = CreateTextFmt(ui.dw, 12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        }
        if (!fontSecTitle_) {
            fontSecTitle_ = CreateTextFmt(ui.dw, 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        }
        if (!fontSecNum_) {
            fontSecNum_ = CreateTextFmt(ui.dw, 11.0f, DWRITE_FONT_WEIGHT_BOLD);
        }
        if (!fontSecBody_) {
            fontSecBody_ = CreateTextFmt(ui.dw, 12.5f, DWRITE_FONT_WEIGHT_REGULAR);
            if (fontSecBody_) {
                fontSecBody_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                fontSecBody_->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, 19.0f, 15.0f);
            }
        }
        if (!fontBtnSemi_) {
            fontBtnSemi_ = CreateTextFmt(ui.dw, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        }
    }
}

void LegalModal::ReleaseSectionLayouts() const noexcept {
    for (auto& item : sectionLayouts_) {
        SafeRelease(item.bodyLayout);
    }
    sectionLayouts_.clear();
    cachedLayoutWidth_ = 0.0f;
    cachedContentHeight_ = 0.0f;
    layoutDirty_ = true;
}

void LegalModal::ReleaseDeviceResources() noexcept {
    cachedRt_ = nullptr;
    SafeRelease(brAcceptBtn_);
    SafeRelease(brAcceptBtnHover_);
}

void LegalModal::ReleaseIndependentResources() noexcept {
    cachedFactory_ = nullptr;
    SafeRelease(roundStrokeStyle_);

    cachedDw_ = nullptr;
    SafeRelease(fontTabSemi_);
    SafeRelease(fontSecTitle_);
    SafeRelease(fontSecNum_);
    SafeRelease(fontSecBody_);
    SafeRelease(fontBtnSemi_);
}

void LegalModal::OnDiscardDeviceResources() noexcept {
    ReleaseDeviceResources();
}

void LegalModal::RebuildSectionLayoutsIfNeeded(IDWriteFactory* dw, float bodyInnerWidth) const noexcept {
    if (!dw || !fontSecBody_) {
        return;
    }
    const float textW = (std::max)(220.0f, bodyInnerWidth - 32.0f);
    if (!layoutDirty_ &&
        cachedLayoutTab_ == activeTab_ &&
        std::fabs(cachedLayoutWidth_ - textW) < 0.5f &&
        !sectionLayouts_.empty()) {
        return;
    }

    ReleaseSectionLayouts();
    cachedLayoutTab_ = activeTab_;
    cachedLayoutWidth_ = textW;
    layoutDirty_ = false;

    const auto& termsSections = GetTermsSections();
    const auto& privacySections = GetPrivacySections();
    const LegalSectionDef* defs = (activeTab_ == LegalTab::Terms)
        ? termsSections.data()
        : privacySections.data();
    const size_t count = (activeTab_ == LegalTab::Terms)
        ? termsSections.size()
        : privacySections.size();

    sectionLayouts_.reserve(count);

    // Top summary banner (h = 34px) + 12px gap
    float curY = 14.0f + 34.0f + 12.0f;
    constexpr float kCardPadTop = 13.0f;
    constexpr float kTitleRowH = 24.0f;
    constexpr float kTitleBodyGap = 7.0f;
    constexpr float kCardPadBot = 14.0f;
    constexpr float kCardGap = 11.0f;

    for (size_t i = 0; i < count; ++i) {
        CachedSectionLayout entry{};
        IDWriteTextLayout* layout = nullptr;
        const HRESULT hr = dw->CreateTextLayout(
            defs[i].body.data(),
            static_cast<UINT32>(defs[i].body.size()),
            fontSecBody_,
            textW,
            2000.0f,
            &layout);
        if (SUCCEEDED(hr) && layout) {
            layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            DWRITE_TEXT_METRICS metrics{};
            if (SUCCEEDED(layout->GetMetrics(&metrics))) {
                entry.bodyHeight = std::ceil((std::max)(20.0f, metrics.height));
            } else {
                entry.bodyHeight = 60.0f;
            }
            entry.bodyLayout = layout;
        } else {
            entry.bodyHeight = 60.0f;
        }

        entry.cardTop = curY;
        entry.cardHeight = kCardPadTop + kTitleRowH + kTitleBodyGap + entry.bodyHeight + kCardPadBot;
        curY += entry.cardHeight + kCardGap;
        sectionLayouts_.push_back(entry);
    }

    cachedContentHeight_ = curY + 6.0f;
}

LegalModal::LayoutMetrics LegalModal::ComputeLayout(float clientW, float clientH) const noexcept {
    LayoutMetrics m{};
    const float w = (std::max)(320.0f, clientW);
    const float h = (std::max)(320.0f, clientH);
    m.fullRect = D2D1::RectF(0.0f, 0.0f, w, h);

    const float modalW = (std::min)(840.0f, (std::max)(520.0f, w - 48.0f));
    const float modalH = (std::min)(580.0f, (std::max)(400.0f, h - 48.0f));
    const float ml = std::floor((w - modalW) * 0.5f);
    const float mt = std::floor((h - modalH) * 0.5f);
    m.modalRect = D2D1::RectF(ml, mt, ml + modalW, mt + modalH);

    // Header (64px)
    constexpr float kHeaderH = 64.0f;
    m.headerRect = D2D1::RectF(ml, mt, ml + modalW, mt + kHeaderH);
    const float hdrCy = mt + kHeaderH * 0.5f;
    m.logoRect = D2D1::RectF(ml + 22.0f, std::floor(hdrCy - 12.0f), ml + 46.0f, std::floor(hdrCy + 12.0f));

    // Close X button (30x30) + version pill right-aligned
    m.btnCloseXRect = D2D1::RectF(m.modalRect.right - 20.0f - 30.0f, std::floor(hdrCy - 15.0f),
                                  m.modalRect.right - 20.0f, std::floor(hdrCy + 15.0f));
    m.verPillRect = D2D1::RectF(m.btnCloseXRect.left - 10.0f - 40.0f, std::floor(hdrCy - 11.0f),
                                m.btnCloseXRect.left - 10.0f, std::floor(hdrCy + 11.0f));

    // Segmented tab switcher centered between logo and version pill
    const float segH = 36.0f;
    const float segMaxW = (std::max)(260.0f, m.verPillRect.left - m.logoRect.right - 28.0f);
    const float segW = (std::min)(356.0f, segMaxW);
    const float segL = m.logoRect.right + 14.0f;
    const float segT = std::floor(hdrCy - segH * 0.5f);
    m.segWrapRect = D2D1::RectF(segL, segT, segL + segW, segT + segH);
    const float halfTabW = std::floor((segW - 6.0f) * 0.5f);
    m.tabTermsRect = D2D1::RectF(segL + 3.0f, segT + 3.0f, segL + 3.0f + halfTabW, segT + segH - 3.0f);
    m.tabPrivacyRect = D2D1::RectF(m.tabTermsRect.right, segT + 3.0f, segL + segW - 3.0f, segT + segH - 3.0f);

    // Footer (64px)
    constexpr float kFooterH = 64.0f;
    m.footerRect = D2D1::RectF(ml, m.modalRect.bottom - kFooterH, ml + modalW, m.modalRect.bottom);
    const float ftCy = m.footerRect.top + kFooterH * 0.5f;
    constexpr float kBtnH = 38.0f;
    constexpr float kAcceptW = 192.0f;
    constexpr float kCloseW = 92.0f;
    const float btnT = std::floor(ftCy - kBtnH * 0.5f);

    m.btnAcceptRect = D2D1::RectF(m.modalRect.right - 22.0f - kAcceptW, btnT,
                                  m.modalRect.right - 22.0f, btnT + kBtnH);
    m.btnCloseFooterRect = D2D1::RectF(m.btnAcceptRect.left - 10.0f - kCloseW, btnT,
                                       m.btnAcceptRect.left - 10.0f, btnT + kBtnH);
    m.footerHintRect = D2D1::RectF(ml + 22.0f, m.footerRect.top + 8.0f,
                                   m.btnCloseFooterRect.left - 14.0f, m.footerRect.bottom - 8.0f);

    // Scrollable Body Viewport
    constexpr float kScrollW = 6.0f;
    m.bodyViewport = D2D1::RectF(ml + 22.0f, m.headerRect.bottom + 1.0f,
                                 m.modalRect.right - 28.0f, m.footerRect.top - 1.0f);
    m.scrollTrackRect = D2D1::RectF(m.modalRect.right - 16.0f, m.bodyViewport.top + 10.0f,
                                    m.modalRect.right - 16.0f + kScrollW, m.bodyViewport.bottom - 10.0f);

    const float viewH = (std::max)(1.0f, m.bodyViewport.bottom - m.bodyViewport.top);
    m.contentHeight = (cachedContentHeight_ > 0.0f) ? cachedContentHeight_ : viewH;
    m.maxScroll = (std::max)(0.0f, m.contentHeight - viewH);

    if (m.maxScroll > 0.5f) {
        const float trackH = (std::max)(24.0f, m.scrollTrackRect.bottom - m.scrollTrackRect.top);
        const float ratio = (std::clamp)(viewH / (std::max)(viewH, m.contentHeight), 0.16f, 1.0f);
        const float thumbH = (std::max)(28.0f, trackH * ratio);
        const float frac = (std::clamp)(scroll_.CurrentY() / m.maxScroll, 0.0f, 1.0f);
        const float thumbTop = m.scrollTrackRect.top + (trackH - thumbH) * frac;
        m.scrollThumbRect = D2D1::RectF(m.scrollTrackRect.left, thumbTop,
                                        m.scrollTrackRect.right, thumbTop + thumbH);
    }

    return m;
}

LegalModal::HitKind LegalModal::HitTest(float x, float y, const LayoutMetrics& m) const noexcept {
    if (!open_) {
        return HitKind::None;
    }
    if (!draw::PointInRect(x, y, m.modalRect)) {
        return HitKind::Backdrop;
    }
    if (draw::PointInRect(x, y, m.btnCloseXRect)) {
        return HitKind::BtnCloseX;
    }
    if (draw::PointInRect(x, y, m.tabTermsRect)) {
        return HitKind::TabTerms;
    }
    if (draw::PointInRect(x, y, m.tabPrivacyRect)) {
        return HitKind::TabPrivacy;
    }
    if (draw::PointInRect(x, y, m.btnAcceptRect)) {
        return HitKind::BtnAccept;
    }
    if (draw::PointInRect(x, y, m.btnCloseFooterRect)) {
        return HitKind::BtnCloseFooter;
    }
    if (m.maxScroll > 0.5f) {
        D2D1_RECT_F hitThumb = m.scrollThumbRect;
        hitThumb.left -= 5.0f;
        hitThumb.right += 5.0f;
        if (draw::PointInRect(x, y, hitThumb)) {
            return HitKind::ScrollbarThumb;
        }
        D2D1_RECT_F hitTrack = m.scrollTrackRect;
        hitTrack.left -= 5.0f;
        hitTrack.right += 5.0f;
        if (draw::PointInRect(x, y, hitTrack)) {
            return HitKind::ScrollbarTrack;
        }
    }
    return HitKind::None;
}

void LegalModal::Render(const UiResources& ui, float clientW, float clientH) {
    if (!open_ || !ui.rt || !ui.brush) {
        return;
    }
    EnsureDeviceResources(ui);
    EnsureIndependentResources(ui);

    // Pre-compute layout with current viewport width so section heights & scrollbar are exact
    LayoutMetrics m = ComputeLayout(clientW, clientH);
    RebuildSectionLayoutsIfNeeded(ui.dw, m.bodyViewport.right - m.bodyViewport.left);
    m = ComputeLayout(clientW, clientH);
    scroll_.SetMaxScroll(m.maxScroll);

    const float op = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (op <= 0.001f) {
        return;
    }

    // 1. Translucent dark slate backdrop (ZERO PushLayer)
    ui.brush->SetColor(Theme::WithAlpha(Theme::LEGAL36_BACKDROP, Theme::LEGAL36_BACKDROP.a * op));
    ui.rt->FillRectangle(m.fullRect, ui.brush);

    // 2. Centered 840x580 modal surface + crisp soft elevation strokes
    constexpr float kModalR = 16.0f;
    {
        const D2D1_COLOR_F s2 = Theme::WithAlpha(Theme::TOAST31_SHADOW_2, Theme::TOAST31_SHADOW_2.a * op);
        ui.brush->SetColor(s2);
        const D2D1_RECT_F r2 = D2D1::RectF(m.modalRect.left, m.modalRect.top + 4.0f,
                                           m.modalRect.right, m.modalRect.bottom + 4.0f);
        ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(r2, kModalR, kModalR), ui.brush, 4.0f);

        const D2D1_COLOR_F s1 = Theme::WithAlpha(Theme::AUTH36_FORM_SHADOW, Theme::AUTH36_FORM_SHADOW.a * op);
        ui.brush->SetColor(s1);
        const D2D1_RECT_F r1 = D2D1::RectF(m.modalRect.left, m.modalRect.top + 2.0f,
                                           m.modalRect.right, m.modalRect.bottom + 2.0f);
        ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(r1, kModalR, kModalR), ui.brush, 2.0f);
    }
    draw::FillRoundRect(ui, m.modalRect, kModalR, Theme::BG_CARD);
    draw::DrawRoundRect(ui, m.modalRect, kModalR, Theme::BORDER_DEFAULT, 1.0f);
    draw::DrawLine(ui, m.modalRect.left + kModalR, m.modalRect.top + 1.0f,
                   m.modalRect.right - kModalR, m.modalRect.top + 1.0f,
                   Theme::TURBO_CARD_TOP_HIGHLIGHT, 1.0f);

    // 3. Header: 24x24 Taskbar logo + Segmented Tab + kAppVersion pill + X close button
    BrandAssets::DrawLogo(ui, m.logoRect, 6.0f);

    draw::FillRoundRect(ui, m.segWrapRect, 10.0f, Theme::AUTH36_SEG_BG);
    draw::DrawRoundRect(ui, m.segWrapRect, 10.0f, Theme::BORDER_DEFAULT, 1.0f);

    IDWriteTextFormat* tabFmt = fontTabSemi_ ? fontTabSemi_ : ui.fontSmall;
    const auto drawSegTab = [&](const D2D1_RECT_F& r, std::wstring_view label, bool active, bool hov) {
        if (active) {
            draw::FillRoundRect(ui, r, 7.5f, Theme::BG_CARD);
            draw::DrawRoundRect(ui, r, 7.5f, Theme::SEG_ACTIVE_BORDER, 1.0f);
        } else if (hov) {
            draw::FillRoundRect(ui, r, 7.5f, Theme::WithAlpha(Theme::BG_CARD, 0.55f));
        }
        draw::DrawTextEllipsis(
            ui, label, tabFmt,
            D2D1::RectF(r.left + 8.0f, r.top, r.right - 8.0f, r.bottom),
            active ? Theme::BRAND34_TITLE_ACCENT : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    };
    drawSegTab(m.tabTermsRect, L"Điều khoản sử dụng", activeTab_ == LegalTab::Terms, hover_ == HitKind::TabTerms);
    drawSegTab(m.tabPrivacyRect, L"Chính sách bảo mật", activeTab_ == LegalTab::Privacy, hover_ == HitKind::TabPrivacy);

    draw::DrawPastelBadge(
        ui, m.verPillRect, kAppVersion,
        Theme::HEADER_PILL_BG, Theme::PILL_HW_BORDER, Theme::PILL_HW_TEXT, 7.0f);

    // Crisp X close button
    {
        const bool xHov = (hover_ == HitKind::BtnCloseX);
        const bool xPrs = (pressed_ == HitKind::BtnCloseX);
        draw::FillRoundRect(ui, m.btnCloseXRect, 8.0f,
                            (xHov || xPrs) ? Theme::WINBTN_CLOSE_BG : Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(ui, m.btnCloseXRect, 8.0f,
                            (xHov || xPrs) ? Theme::WINBTN_CLOSE_BORDER : Theme::BORDER_DEFAULT, 1.0f);
        const float cx = (m.btnCloseXRect.left + m.btnCloseXRect.right) * 0.5f;
        const float cy = (m.btnCloseXRect.top + m.btnCloseXRect.bottom) * 0.5f;
        const D2D1_COLOR_F xCol = draw::ApplyContentAlpha(
            ui, (xHov || xPrs) ? Theme::WINBTN_CLOSE_ICON : Theme::TEXT_SECONDARY);
        if (xCol.a > 0.001f) {
            ui.brush->SetColor(xCol);
            ui.rt->DrawLine(D2D1::Point2F(cx - 4.5f, cy - 4.5f), D2D1::Point2F(cx + 4.5f, cy + 4.5f),
                            ui.brush, 1.65f, roundStrokeStyle_);
            ui.rt->DrawLine(D2D1::Point2F(cx + 4.5f, cy - 4.5f), D2D1::Point2F(cx - 4.5f, cy + 4.5f),
                            ui.brush, 1.65f, roundStrokeStyle_);
        }
    }

    draw::DrawLine(ui, m.modalRect.left + 1.0f, m.headerRect.bottom,
                   m.modalRect.right - 1.0f, m.headerRect.bottom,
                   Theme::DIVIDER_SOFT, 1.0f);

    // 4. Scrollable Body (PushAxisAlignedClip ONLY, ZERO PushLayer)
    ui.rt->PushAxisAlignedClip(m.bodyViewport, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    {
        const float scrollY = scroll_.CurrentY();
        const float bx0 = m.bodyViewport.left;
        const float bx1 = m.bodyViewport.right;

        // Top subtle banner inside scroll content
        const D2D1_RECT_F infoBanner = D2D1::RectF(
            bx0, m.bodyViewport.top + 14.0f - scrollY,
            bx1, m.bodyViewport.top + 48.0f - scrollY);
        if (infoBanner.bottom >= m.bodyViewport.top && infoBanner.top <= m.bodyViewport.bottom) {
            draw::FillRoundRect(ui, infoBanner, 9.0f, Theme::HEADER_PILL_BG);
            draw::DrawRoundRect(ui, infoBanner, 9.0f, Theme::PILL_HW_BORDER, 1.0f);
            const std::wstring bannerText = (activeTab_ == LegalTab::Terms)
                ? (std::wstring(kAppFullTitle) + L" — Điều khoản sử dụng minh bạch • Bảo vệ phần cứng & hoàn tác an toàn")
                : (std::wstring(kAppFullTitle) + L" — Cam kết lưu trữ cục bộ 100% • Không thu thập dữ liệu cá nhân");
            draw::DrawTextEllipsis(
                ui, bannerText, ui.fontBadge,
                D2D1::RectF(infoBanner.left + 12.0f, infoBanner.top, infoBanner.right - 12.0f, infoBanner.bottom),
                Theme::PILL_HW_TEXT, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        const auto& termsSections = GetTermsSections();
        const auto& privacySections = GetPrivacySections();
        const LegalSectionDef* defs = (activeTab_ == LegalTab::Terms)
            ? termsSections.data()
            : privacySections.data();
        const size_t count = (std::min)(
            sectionLayouts_.size(),
            (activeTab_ == LegalTab::Terms) ? termsSections.size() : privacySections.size());

        IDWriteTextFormat* titleFmt = fontSecTitle_ ? fontSecTitle_ : ui.fontCardTitle;
        IDWriteTextFormat* numFmt = fontSecNum_ ? fontSecNum_ : ui.fontBadge;

        for (size_t i = 0; i < count; ++i) {
            const CachedSectionLayout& sl = sectionLayouts_[i];
            const float top = m.bodyViewport.top + sl.cardTop - scrollY;
            const float bot = top + sl.cardHeight;
            if (bot < m.bodyViewport.top - 4.0f || top > m.bodyViewport.bottom + 4.0f) {
                continue;
            }

            const D2D1_RECT_F cardR = D2D1::RectF(bx0, top, bx1, bot);
            draw::FillRoundRect(ui, cardR, 11.0f, Theme::BG_CARD_TINT);
            draw::DrawRoundRect(ui, cardR, 11.0f, Theme::BORDER_DEFAULT, 1.0f);

            const D2D1_RECT_F numR = D2D1::RectF(cardR.left + 14.0f, cardR.top + 14.0f,
                                                 cardR.left + 40.0f, cardR.top + 36.0f);
            draw::FillRoundRect(ui, numR, 6.0f, Theme::HEADER_PILL_BG);
            draw::DrawTextClipped(
                ui, defs[i].num, numFmt, numR,
                Theme::BRAND34_TITLE_ACCENT,
                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            draw::DrawTextEllipsis(
                ui, defs[i].title, titleFmt,
                D2D1::RectF(numR.right + 10.0f, cardR.top + 13.0f, cardR.right - 14.0f, cardR.top + 37.0f),
                Theme::TITLE_GENZ, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            if (sl.bodyLayout) {
                const D2D1_COLOR_F bodyCol = draw::ApplyContentAlpha(ui, Theme::TEXT_SECONDARY);
                if (bodyCol.a > 0.001f) {
                    ui.brush->SetColor(bodyCol);
                    ui.rt->DrawTextLayout(
                        D2D1::Point2F(cardR.left + 16.0f, cardR.top + 44.0f),
                        sl.bodyLayout,
                        ui.brush,
                        D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
            }
        }
    }
    ui.rt->PopAxisAlignedClip();

    // Vertical Scrollbar
    if (m.maxScroll > 0.5f) {
        draw::FillRoundRect(ui, m.scrollTrackRect, 3.0f, Theme::BG_SURFACE_SUBTLE);
        const D2D1_COLOR_F thumbCol = draggingScrollbar_
            ? Theme::SCROLL_THUMB_DRAG
            : ((hover_ == HitKind::ScrollbarThumb) ? Theme::SCROLL_THUMB_HOVER : Theme::SCROLL_THUMB);
        draw::FillRoundRect(ui, m.scrollThumbRect, 3.0f, thumbCol);
    }

    // 5. Footer: Divider + Hint + Secondary "Đóng" + Primary Gradient "Tôi đã đọc và đồng ý"
    draw::DrawLine(ui, m.modalRect.left + 1.0f, m.footerRect.top,
                   m.modalRect.right - 1.0f, m.footerRect.top,
                   Theme::DIVIDER_SOFT, 1.0f);

    draw::DrawTextEllipsis(
        ui,
        L"Nhấn \"Tôi đã đọc và đồng ý\" để xác nhận bạn đã hiểu rõ điều khoản & chính sách bảo mật.",
        ui.fontSmall, m.footerHintRect, Theme::TEXT_MUTED,
        DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    IDWriteTextFormat* btnFmt = fontBtnSemi_ ? fontBtnSemi_ : ui.fontSmall;

    // Secondary "Đóng" button
    {
        const bool hov = (hover_ == HitKind::BtnCloseFooter);
        const bool prs = (pressed_ == HitKind::BtnCloseFooter);
        draw::FillRoundRect(ui, m.btnCloseFooterRect, 9.0f,
                            prs ? Theme::ACCENT_SOFT_BG : (hov ? Theme::BTN_SEC_HOVER_BG : Theme::BTN_SEC_BG));
        draw::DrawRoundRect(ui, m.btnCloseFooterRect, 9.0f,
                            (hov || prs) ? Theme::BORDER_ACTIVE : Theme::BTN_SEC_BORDER, 1.0f);
        draw::DrawTextClipped(
            ui, L"Đóng", btnFmt, m.btnCloseFooterRect, Theme::BTN_SEC_TEXT,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Primary Gradient "Tôi đã đọc và đồng ý" button
    {
        const bool hov = (hover_ == HitKind::BtnAccept);
        const bool prs = (pressed_ == HitKind::BtnAccept);
        ID2D1LinearGradientBrush* grad = (hov || prs) ? brAcceptBtnHover_ : brAcceptBtn_;
        if (grad) {
            grad->SetStartPoint(D2D1::Point2F(m.btnAcceptRect.left, m.btnAcceptRect.top));
            grad->SetEndPoint(D2D1::Point2F(m.btnAcceptRect.right, m.btnAcceptRect.top));
            grad->SetOpacity(op);
            ui.rt->FillRoundedRectangle(D2D1::RoundedRect(m.btnAcceptRect, 9.0f, 9.0f), grad);
        } else {
            draw::FillRoundRect(ui, m.btnAcceptRect, 9.0f, Theme::AUTH36_BTN_GRAD_START);
        }
        draw::DrawTextClipped(
            ui, L"Tôi đã đọc và đồng ý", btnFmt, m.btnAcceptRect, Theme::TEXT_ON_ACCENT,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

bool LegalModal::OnMouseMove(float x, float y, float clientW, float clientH) {
    if (!open_) {
        return false;
    }
    const LayoutMetrics m = ComputeLayout(clientW, clientH);
    scroll_.SetMaxScroll(m.maxScroll);

    if (draggingScrollbar_ && m.maxScroll > 0.5f) {
        const float trackH = (std::max)(1.0f, m.scrollTrackRect.bottom - m.scrollTrackRect.top);
        const float thumbH = m.scrollThumbRect.bottom - m.scrollThumbRect.top;
        const float usable = (std::max)(1.0f, trackH - thumbH);
        const float frac = (std::clamp)((y - scrollbarDragOffsetY_ - m.scrollTrackRect.top) / usable, 0.0f, 1.0f);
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

bool LegalModal::OnMouseDown(float x, float y, float clientW, float clientH) {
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
        const float frac = (std::clamp)((y - m.scrollTrackRect.top - thumbH * 0.5f) / usable, 0.0f, 1.0f);
        scroll_.JumpTo(frac * m.maxScroll);
        return true;
    }
    return true; // Modal consumes all clicks while open
}

bool LegalModal::OnMouseUp(float x, float y, float clientW, float clientH) {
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
        case HitKind::TabTerms:
            if (activeTab_ != LegalTab::Terms) {
                activeTab_ = LegalTab::Terms;
                scroll_.ResetToTop();
                layoutDirty_ = true;
            }
            return true;

        case HitKind::TabPrivacy:
            if (activeTab_ != LegalTab::Privacy) {
                activeTab_ = LegalTab::Privacy;
                scroll_.ResetToTop();
                layoutDirty_ = true;
            }
            return true;

        case HitKind::BtnAccept: {
            const bool fromReg = fromRegisterFlow_;
            Close();
            if (onAccept_) {
                onAccept_(fromReg);
            }
            return true;
        }

        case HitKind::BtnCloseX:
        case HitKind::BtnCloseFooter:
        case HitKind::Backdrop:
            Close();
            if (onClose_) {
                onClose_();
            }
            return true;

        default:
            return true;
    }
}

bool LegalModal::OnMouseWheel(float delta, float clientW, float clientH) {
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

bool LegalModal::OnKeyDown(WPARAM vk) {
    if (!open_) {
        return false;
    }
    if (vk == VK_ESCAPE) {
        Close();
        if (onClose_) {
            onClose_();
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
    if (vk == VK_NEXT) {
        scroll_.OnWheelNotches(-3.0f);
        return true;
    }
    if (vk == VK_PRIOR) {
        scroll_.OnWheelNotches(3.0f);
        return true;
    }
    return false;
}

bool LegalModal::UpdateAnimation(float dtSeconds) {
    if (!open_) {
        return false;
    }
    return scroll_.Update(dtSeconds);
}

bool LegalModal::NeedsAnimation() const noexcept {
    return open_ && scroll_.IsAnimating();
}

bool LegalModal::WantsHandCursor() const noexcept {
    if (!open_) {
        return false;
    }
    if (draggingScrollbar_) {
        return true;
    }
    return hover_ == HitKind::TabTerms ||
           hover_ == HitKind::TabPrivacy ||
           hover_ == HitKind::BtnCloseX ||
           hover_ == HitKind::BtnAccept ||
           hover_ == HitKind::BtnCloseFooter ||
           hover_ == HitKind::ScrollbarThumb ||
           hover_ == HitKind::ScrollbarTrack;
}

} // namespace volt
