#include "ui/AssistantPopup.h"

#include <shobjidl.h>
#include <wincodec.h>
#include <winhttp.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "core/AppVersion.h"
#include "core/BackupManager.h"
#include "core/WinCompat.h"
#include "ui/Theme.h"

#if __has_include("engine/AuthDefaults.local.h")
#include "engine/AuthDefaults.local.h"
#endif

namespace volt {
namespace {

constexpr float kBotBtnDiam = 38.0f;
constexpr float kBotGapFromAccount = 8.0f;
constexpr float kPopupW = 324.0f;
constexpr float kPopupH = 420.0f;
constexpr float kOpenAnimSec = 0.18f;
constexpr float kTabAnimSec = 0.18f;
constexpr float kPi = 3.14159265358979323846f;
constexpr ULONGLONG kFeedbackCooldownMs = 60000ULL;
constexpr uint64_t kMaxFeedbackImageBytes = 8ULL * 1024ULL * 1024ULL;

struct ScopedWinHttp {
    HINTERNET h = nullptr;
    ~ScopedWinHttp() noexcept { if (h) ::WinHttpCloseHandle(h); }
};

std::string DetectImageMime(const std::wstring& path) {
    std::wstring low = path;
    ::CharLowerBuffW(low.data(), static_cast<DWORD>(low.size()));
    auto endsWith = [&](const wchar_t* ext) {
        const size_t n = std::wcslen(ext);
        return low.size() >= n && low.compare(low.size() - n, n, ext) == 0;
    };
    if (endsWith(L".jpg") || endsWith(L".jpeg")) return "image/jpeg";
    if (endsWith(L".bmp")) return "image/bmp";
    if (endsWith(L".webp")) return "image/webp";
    return "image/png";
}

std::string ExtractFilenameUtf8(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    const std::wstring fn = (slash == std::wstring::npos) ? path : path.substr(slash + 1);
    return WideToUtf8(fn.empty() ? L"attachment.png" : fn);
}

std::string ReadJsonStringField(const std::string& json, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    const size_t pos = json.find(needle);
    if (pos == std::string::npos) return {};
    const size_t colon = json.find(':', pos + needle.size());
    if (colon == std::string::npos) return {};
    const size_t q1 = json.find('"', colon + 1);
    if (q1 == std::string::npos) return {};
    std::string out;
    for (size_t i = q1 + 1; i < json.size(); ++i) {
        if (json[i] == '\\' && i + 1 < json.size()) {
            out.push_back(json[++i]);
        } else if (json[i] == '"') {
            break;
        } else {
            out.push_back(json[i]);
        }
    }
    return out;
}

std::string QueryWindowsVersionSimple() {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    HMODULE hNt = ::GetModuleHandleW(L"ntdll.dll");
    auto fn = hNt ? reinterpret_cast<RtlGetVersionFn>(::GetProcAddress(hNt, "RtlGetVersion")) : nullptr;
    OSVERSIONINFOW vi{};
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (fn && fn(&vi) == 0) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "Windows %lu.%lu (Build %lu)",
                      vi.dwMajorVersion, vi.dwMinorVersion, vi.dwBuildNumber);
        return buf;
    }
    return "Windows";
}

bool PostDiscordWebhookMultipart(const std::wstring& webhookUrl,
                                 const std::string& payloadJson,
                                 const std::wstring& imagePath,
                                 DWORD& outHttpStatus) {
    outHttpStatus = 0;
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t path[1024]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = static_cast<DWORD>(_countof(host));
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = static_cast<DWORD>(_countof(path));
    if (!::WinHttpCrackUrl(webhookUrl.c_str(), 0, 0, &uc)) return false;
    if (uc.nScheme != INTERNET_SCHEME_HTTPS) return false;

    std::string imgBytes;
    std::string imgName;
    std::string imgMime;
    if (!imagePath.empty()) {
        std::ifstream ifs(imagePath, std::ios::binary | std::ios::ate);
        if (ifs) {
            const std::streamsize sz = ifs.tellg();
            if (sz > 0 && static_cast<uint64_t>(sz) <= kMaxFeedbackImageBytes) {
                ifs.seekg(0, std::ios::beg);
                imgBytes.resize(static_cast<size_t>(sz));
                if (ifs.read(imgBytes.data(), sz)) {
                    imgName = ExtractFilenameUtf8(imagePath);
                    imgMime = DetectImageMime(imagePath);
                } else {
                    imgBytes.clear();
                }
            }
        }
    }

    const std::string boundary = "----SoraFeedbackBoundary9x7k";
    std::string body;
    body.reserve(payloadJson.size() + imgBytes.size() + 512);
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"payload_json\"\r\n";
    body += "Content-Type: application/json; charset=utf-8\r\n\r\n";
    body += payloadJson + "\r\n";
    if (!imgBytes.empty()) {
        body += "--" + boundary + "\r\n";
        body += "Content-Disposition: form-data; name=\"files[0]\"; filename=\"" + imgName + "\"\r\n";
        body += "Content-Type: " + imgMime + "\r\n\r\n";
        body.append(imgBytes);
        body += "\r\n";
    }
    body += "--" + boundary + "--\r\n";

    ScopedWinHttp hSes{::WinHttpOpen(L"SoraUtility-Feedback/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!hSes.h) return false;
    (void)compat::EnableWinHttpTls12Safe(hSes.h);
    ::WinHttpSetTimeouts(hSes.h, 5000, 5000, 10000, 15000);
    ScopedWinHttp hConn{::WinHttpConnect(hSes.h, host, uc.nPort, 0)};
    if (!hConn.h) return false;
    ScopedWinHttp hReq{::WinHttpOpenRequest(hConn.h, L"POST", path, nullptr, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    if (!hReq.h) return false;
    const std::wstring hdr = L"Content-Type: multipart/form-data; boundary=" + Utf8ToWide(boundary) + L"\r\n";
    const BOOL sent = ::WinHttpSendRequest(hReq.h, hdr.c_str(), static_cast<DWORD>(hdr.size()),
                                           body.data(), static_cast<DWORD>(body.size()),
                                           static_cast<DWORD>(body.size()), 0);
    if (!sent || !::WinHttpReceiveResponse(hReq.h, nullptr)) return false;
    DWORD code = 0, cb = sizeof(code);
    if (::WinHttpQueryHeaders(hReq.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                              WINHTTP_HEADER_NAME_BY_INDEX, &code, &cb, WINHTTP_NO_HEADER_INDEX)) {
        outHttpStatus = code;
        return code >= 200 && code < 300;
    }
    return false;
}

constexpr std::array<const wchar_t*, 6> kQuickChips = {
    L"Bot là ai?",
    L"Overdrive khác gì HYPERCORE?",
    L"Xả RAM sâu có hại máy không?",
    L"Làm sao hoàn tác về gốc?",
    L"Đổi phím nhanh dùng sao?",
    L"Tải nhanh hỗ trợ link nào?"
};

constexpr std::array<const wchar_t*, 6> kStarLabels = {
    L"Chọn số sao để đánh giá",
    L"1/5 — Cần cải thiện",
    L"2/5 — Tạm ổn",
    L"3/5 — Khá tốt",
    L"4/5 — Rất thích",
    L"5/5 — Tuyệt vời!"
};

float EaseOutCubic(float t) noexcept {
    const float u = 1.0f - (std::clamp)(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

std::wstring ToLowerSimple(std::wstring s) {
    if (!s.empty()) {
        ::CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
    }
    return s;
}

std::string JsonEscape(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 8);
    for (unsigned char c : in) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20u) {
                    char buf[8]{};
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

} // namespace

AssistantPopup::AssistantPopup() {
    messages_.push_back({
        true,
        L"Chào bạn! Mình là Sora Bot — trợ lý nội bộ của Sora Utility, giúp giải đáp nhanh về tối ưu máy, Overdrive, HYPERCORE, Tải nhanh, Đổi phím và Khôi phục an toàn (chạy ngoại tuyến 0% CPU)."
    });
}

AssistantPopup::~AssistantPopup() noexcept {
    {
        std::lock_guard<std::mutex> lk(sendMutex_);
        if (sendWorker_.joinable()) {
            sendWorker_.join();
        }
    }
    DiscardDeviceResources();
}

void AssistantPopup::SetCallbacks(AssistantPopupCallbacks cb) {
    cb_ = std::move(cb);
}

void AssistantPopup::SetDisplayName(std::wstring name) {
    displayName_ = std::move(name);
}

void AssistantPopup::OnFeedbackSendCompleted(bool ok, const std::wstring& message) {
    feedbackResultMsg_ = message;
    feedbackSubmitted_ = true;
    if (ok) {
        feedbackInput_.clear();
        ClearFeedbackImage();
    }
    if (cb_.onInfoToast) {
        cb_.onInfoToast(message);
    }
}

void AssistantPopup::DiscardDeviceResources() noexcept {
    if (fontTitle_) { fontTitle_->Release(); fontTitle_ = nullptr; }
    if (fontBody_)  { fontBody_->Release();  fontBody_ = nullptr; }
    if (fontSmall_) { fontSmall_->Release(); fontSmall_ = nullptr; }
    if (fontBadge_) { fontBadge_->Release(); fontBadge_ = nullptr; }
    if (starUnitGeo_) { starUnitGeo_->Release(); starUnitGeo_ = nullptr; }
    if (thumbBitmap_) { thumbBitmap_->Release(); thumbBitmap_ = nullptr; }
    if (!feedbackImagePath_.empty()) thumbDirty_ = true;
}

void AssistantPopup::ClearFeedbackImage() noexcept {
    feedbackImagePath_.clear();
    thumbDirty_ = false;
    if (thumbBitmap_) {
        thumbBitmap_->Release();
        thumbBitmap_ = nullptr;
    }
}

void AssistantPopup::PickFeedbackImage() {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) || !dlg) {
        return;
    }
    DWORD opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts))) {
        (void)dlg->SetOptions(opts | FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR);
    }
    static constexpr COMDLG_FILTERSPEC kFilters[] = {
        {L"Ảnh (PNG, JPG, BMP, WebP)", L"*.png;*.jpg;*.jpeg;*.bmp;*.webp"},
    };
    (void)dlg->SetFileTypes(1, kFilters);
    (void)dlg->SetTitle(L"Chọn ảnh minh họa góp ý (tối đa 8 MB)");
    if (SUCCEEDED(dlg->Show(nullptr))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && item) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                WIN32_FILE_ATTRIBUTE_DATA fad{};
                if (::GetFileAttributesExW(path, GetFileExInfoStandard, &fad)) {
                    const uint64_t sz = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
                    if (sz > 0 && sz <= kMaxFeedbackImageBytes) {
                        feedbackImagePath_ = path;
                        thumbDirty_ = true;
                        feedbackSubmitted_ = false;
                    } else if (cb_.onInfoToast) {
                        cb_.onInfoToast(L"Ảnh vượt quá giới hạn 8 MB.");
                    }
                }
                ::CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dlg->Release();
}

void AssistantPopup::EnsureThumbBitmap(ID2D1RenderTarget* rt) noexcept {
    if (!rt || !thumbDirty_) return;
    thumbDirty_ = false;
    if (thumbBitmap_) { thumbBitmap_->Release(); thumbBitmap_ = nullptr; }
    if (feedbackImagePath_.empty()) return;

    IWICImagingFactory* wic = nullptr;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) || !wic) return;
    IWICBitmapDecoder* dec = nullptr;
    if (SUCCEEDED(wic->CreateDecoderFromFilename(feedbackImagePath_.c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnDemand, &dec)) && dec) {
        IWICBitmapFrameDecode* frame = nullptr;
        if (SUCCEEDED(dec->GetFrame(0, &frame)) && frame) {
            IWICFormatConverter* conv = nullptr;
            if (SUCCEEDED(wic->CreateFormatConverter(&conv)) && conv) {
                if (SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppPBGRA,
                                               WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                    (void)rt->CreateBitmapFromWicBitmap(conv, nullptr, &thumbBitmap_);
                }
                conv->Release();
            }
            frame->Release();
        }
        dec->Release();
    }
    wic->Release();
}

std::wstring AssistantPopup::ResolveFeedbackWebhookUrl() const {
#if defined(SORA_FEEDBACK_ENDPOINT_URL)
    {
        std::wstring macroUrl = SORA_FEEDBACK_ENDPOINT_URL;
        if (macroUrl.rfind(L"https://", 0) == 0) return macroUrl;
    }
#endif
#if __has_include("engine/AuthDefaults.local.h")
    {
        // Compile-time override if defined in AuthDefaults.local.h (gitignored)
        // Expected constant: namespace volt::auth_defaults { kFeedbackEndpointUrl }
        // Optional fallback to config\feedback_config.json when empty.
    }
#endif
    const std::wstring cfgPath = BackupManager::Instance().GetConfigDir() + L"\\feedback_config.json";
    std::ifstream ifs(cfgPath, std::ios::binary);
    if (ifs) {
        std::ostringstream oss;
        oss << ifs.rdbuf();
        const std::string urlUtf8 = ReadJsonStringField(oss.str(), "webhookUrl");
        const std::wstring url = Utf8ToWide(urlUtf8);
        if (url.rfind(L"https://", 0) == 0) return url;
    }
    return {};
}

void AssistantPopup::SubmitFeedbackAsync(int stars, std::wstring comment, std::wstring imagePath) {
    if (feedbackSending_.exchange(true, std::memory_order_acq_rel)) return;
    const std::wstring webhook = ResolveFeedbackWebhookUrl();
    const std::wstring cleanName = displayName_.empty() ? L"Người dùng Sora" : displayName_;
    {
        std::lock_guard<std::mutex> lk(sendMutex_);
        if (sendWorker_.joinable()) sendWorker_.join();
        sendWorker_ = std::thread([this, stars, comment = std::move(comment), imagePath = std::move(imagePath), webhook, cleanName]() {
            ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            const bool savedLocal = SaveFeedbackAtomic(stars, comment, imagePath);
            bool sentRemote = false;
            DWORD httpStatus = 0;
            if (!webhook.empty()) {
                std::string starsBar;
                for (int i = 0; i < 5; ++i) starsBar += (i < stars) ? "★" : "☆";
                const std::string osVer = QueryWindowsVersionSimple();
                std::string embed;
                embed += "{\"embeds\":[{";
                embed += "\"title\":\"Đánh giá Sora Utility " + std::string(kVoltVersionString) + "\",";
                embed += "\"color\":3706600,";
                embed += "\"description\":\"" + JsonEscape(comment.empty() ? "(Không có ghi chú thêm)" : WideToUtf8(comment)) + "\",";
                embed += "\"fields\":[";
                embed += "{\"name\":\"Số sao\",\"value\":\"" + starsBar + " (" + std::to_string(stars) + "/5)\",\"inline\":true},";
                embed += "{\"name\":\"Người gửi\",\"value\":\"" + JsonEscape(WideToUtf8(cleanName)) + "\",\"inline\":true},";
                embed += "{\"name\":\"Hệ điều hành\",\"value\":\"" + JsonEscape(osVer) + "\",\"inline\":false}";
                embed += "]}]}";
                sentRemote = PostDiscordWebhookMultipart(webhook, embed, imagePath, httpStatus);
            }

            std::wstring msg;
            if (sentRemote) {
                msg = L"Đã gửi đánh giá tới Discord — cảm ơn bạn rất nhiều!";
            } else if (!webhook.empty()) {
                msg = savedLocal
                    ? (L"Không gửi được Discord (HTTP " + std::to_wstring(httpStatus) + L") — đã lưu trên máy.")
                    : L"Gửi đánh giá thất bại — vui lòng thử lại sau.";
            } else {
                msg = L"Đã lưu đánh giá trên máy (chưa cấu hình kênh Discord nhận góp ý).";
            }

            feedbackSending_.store(false, std::memory_order_release);
            if (cb_.onFeedbackSentAsync) {
                cb_.onFeedbackSentAsync(sentRemote || savedLocal, msg);
            }
        });
    }
}

void AssistantPopup::EnsureResources(const UiResources& ui) noexcept {
    if (!ui.dw) return;
    if (!fontTitle_) {
        (void)ui.dw->CreateTextFormat(Theme::FONT_FAMILY_FALLBACK, nullptr,
            DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            13.5f, L"vi-VN", &fontTitle_);
    }
    if (!fontBody_) {
        (void)ui.dw->CreateTextFormat(Theme::FONT_FAMILY_FALLBACK, nullptr,
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            12.0f, L"vi-VN", &fontBody_);
    }
    if (!fontSmall_) {
        (void)ui.dw->CreateTextFormat(Theme::FONT_FAMILY_FALLBACK, nullptr,
            DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            11.2f, L"vi-VN", &fontSmall_);
    }
    if (!fontBadge_) {
        (void)ui.dw->CreateTextFormat(Theme::FONT_FAMILY_FALLBACK, nullptr,
            DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            10.5f, L"vi-VN", &fontBadge_);
    }
    if (!starUnitGeo_ && ui.factory) {
        ID2D1PathGeometry* geo = nullptr;
        if (SUCCEEDED(ui.factory->CreatePathGeometry(&geo)) && geo) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(geo->Open(&sink)) && sink) {
                constexpr float kInner = 0.46f;
                for (int i = 0; i < 10; ++i) {
                    const float angle = -kPi * 0.5f + static_cast<float>(i) * (kPi / 5.0f);
                    const float rad = (i % 2 == 0) ? 1.0f : kInner;
                    const D2D1_POINT_2F pt = D2D1::Point2F(std::cos(angle) * rad, std::sin(angle) * rad);
                    if (i == 0) sink->BeginFigure(pt, D2D1_FIGURE_BEGIN_FILLED);
                    else sink->AddLine(pt);
                }
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                if (SUCCEEDED(sink->Close())) {
                    starUnitGeo_ = geo;
                    geo = nullptr;
                }
                sink->Release();
            }
            if (geo) geo->Release();
        }
    }
}

D2D1_RECT_F AssistantPopup::GetButtonRect(const D2D1_RECT_F& accountCardRect) const noexcept {
    const float cy = (accountCardRect.top + accountCardRect.bottom) * 0.5f;
    const float left = accountCardRect.right + kBotGapFromAccount;
    return D2D1::RectF(left, cy - kBotBtnDiam * 0.5f, left + kBotBtnDiam, cy + kBotBtnDiam * 0.5f);
}

D2D1_RECT_F AssistantPopup::GetPopupRect(const D2D1_RECT_F& btnRect, float clientW, float clientH) const noexcept {
    float left = btnRect.left - 196.0f;
    left = (std::clamp)(left, 16.0f, (std::max)(16.0f, clientW - kPopupW - 16.0f));
    const float bottom = (std::min)(btnRect.top - 10.0f, clientH - 84.0f);
    const float top = (std::max)(54.0f, bottom - kPopupH);
    return D2D1::RectF(left, top, left + kPopupW, top + kPopupH);
}

AssistantPopup::Layout AssistantPopup::ComputeLayout(const D2D1_RECT_F& p) const noexcept {
    Layout lo{};
    lo.popup = p;
    lo.header = D2D1::RectF(p.left, p.top, p.right, p.top + 52.0f);
    lo.closeBtn = D2D1::RectF(p.right - 38.0f, p.top + 12.0f, p.right - 10.0f, p.top + 40.0f);

    lo.segWrap = D2D1::RectF(p.left + 14.0f, p.top + 56.0f, p.right - 14.0f, p.top + 90.0f);
    const float segMid = (lo.segWrap.left + lo.segWrap.right) * 0.5f;
    lo.tabChat = D2D1::RectF(lo.segWrap.left + 3.0f, lo.segWrap.top + 3.0f, segMid - 1.5f, lo.segWrap.bottom - 3.0f);
    lo.tabFeedback = D2D1::RectF(segMid + 1.5f, lo.segWrap.top + 3.0f, lo.segWrap.right - 3.0f, lo.segWrap.bottom - 3.0f);

    // Chat tab
    lo.chatInput = D2D1::RectF(p.left + 14.0f, p.bottom - 48.0f, p.right - 56.0f, p.bottom - 14.0f);
    lo.sendBtn = D2D1::RectF(p.right - 48.0f, p.bottom - 48.0f, p.right - 14.0f, p.bottom - 14.0f);
    lo.chatViewport = D2D1::RectF(p.left + 12.0f, lo.segWrap.bottom + 8.0f, p.right - 12.0f, lo.chatInput.top - 8.0f);

    // Feedback tab
    const float starsY = lo.segWrap.bottom + 42.0f;
    const float starGap = 42.0f;
    const float starsStartX = (p.left + p.right) * 0.5f - starGap * 2.0f;
    for (int i = 0; i < 5; ++i) {
        const float cx = starsStartX + static_cast<float>(i) * starGap;
        lo.stars[static_cast<size_t>(i)] = D2D1::RectF(cx - 18.0f, starsY - 18.0f, cx + 18.0f, starsY + 18.0f);
    }
    lo.ratingLabel = D2D1::RectF(p.left + 14.0f, starsY + 22.0f, p.right - 14.0f, starsY + 42.0f);
    lo.fbInput = D2D1::RectF(p.left + 14.0f, starsY + 50.0f, p.right - 14.0f, starsY + 132.0f);
    lo.attachBtn = D2D1::RectF(p.left + 14.0f, lo.fbInput.bottom + 8.0f, p.left + 124.0f, lo.fbInput.bottom + 36.0f);
    lo.thumbRect = D2D1::RectF(lo.attachBtn.right + 10.0f, lo.fbInput.bottom + 4.0f, lo.attachBtn.right + 56.0f, lo.fbInput.bottom + 40.0f);
    lo.removeImgBtn = D2D1::RectF(lo.thumbRect.right - 10.0f, lo.thumbRect.top - 5.0f, lo.thumbRect.right + 6.0f, lo.thumbRect.top + 11.0f);
    lo.submitBtn = D2D1::RectF(p.left + 14.0f, lo.fbInput.bottom + 46.0f, p.right - 14.0f, lo.fbInput.bottom + 82.0f);
    lo.discordBtn = D2D1::RectF(p.left + 14.0f, lo.submitBtn.bottom + 8.0f, p.right - 14.0f, lo.submitBtn.bottom + 40.0f);
    lo.thanksBanner = D2D1::RectF(p.left + 14.0f, lo.fbInput.top, p.right - 14.0f, lo.submitBtn.bottom);
    return lo;
}

bool AssistantPopup::NeedsAnimation() const noexcept {
    if (open_ && openProgress_ < 0.999f) return true;
    if (!open_ && openProgress_ > 0.001f) return true;
    if (tabAnimating_) return true;
    if (chatScroll_.IsAnimating()) return true;
    return false;
}

bool AssistantPopup::WantsHandCursor() const noexcept {
    if (hoverBtn_) return true;
    if (!open_) return false;
    return hover_.kind != HitKind::None && hover_.kind != HitKind::ChatInput && hover_.kind != HitKind::FeedbackInput;
}

UiCursor AssistantPopup::GetDesiredCursor() const noexcept {
    if (open_ && (hover_.kind == HitKind::ChatInput || hover_.kind == HitKind::FeedbackInput)) {
        return UiCursor::IBeam;
    }
    return WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
}

void AssistantPopup::Toggle() noexcept {
    open_ = !open_;
    if (!open_) {
        chatFocused_ = false;
        feedbackFocused_ = false;
    }
}

void AssistantPopup::Close() noexcept {
    open_ = false;
    chatFocused_ = false;
    feedbackFocused_ = false;
}

bool AssistantPopup::UpdateAnimation(float dtSeconds) noexcept {
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.033f);
    bool active = false;
    const float target = open_ ? 1.0f : 0.0f;
    if (std::fabs(openProgress_ - target) > 0.001f) {
        const float step = dt / kOpenAnimSec;
        openProgress_ = open_ ? (std::min)(1.0f, openProgress_ + step) : (std::max)(0.0f, openProgress_ - step);
        active = true;
    } else {
        openProgress_ = target;
    }
    if (tabAnimating_) {
        tabAnimElapsed_ += dt;
        const float t = (std::clamp)(tabAnimElapsed_ / kTabAnimSec, 0.0f, 1.0f);
        tabAnimPos_ = tabAnimStart_ + (tabAnimTarget_ - tabAnimStart_) * EaseOutCubic(t);
        if (t >= 1.0f) {
            tabAnimPos_ = tabAnimTarget_;
            tabAnimating_ = false;
        }
        active = true;
    }
    if (chatScroll_.Update(dt)) {
        active = true;
    }
    return active;
}

void AssistantPopup::DrawBotIcon(const UiResources& ui, float cx, float cy, float size, const D2D1_COLOR_F& col) const noexcept {
    if (!ui.rt || !ui.brush) return;
    const float r = size * 0.5f;
    const D2D1_COLOR_F c = draw::ApplyContentAlpha(ui, col);
    ui.brush->SetColor(c);
    // Cute robot antennas
    ui.rt->DrawLine(D2D1::Point2F(cx - r * 0.35f, cy - r * 0.45f), D2D1::Point2F(cx - r * 0.50f, cy - r * 0.88f), ui.brush, 1.5f);
    ui.rt->DrawLine(D2D1::Point2F(cx + r * 0.35f, cy - r * 0.45f), D2D1::Point2F(cx + r * 0.50f, cy - r * 0.88f), ui.brush, 1.5f);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - r * 0.50f, cy - r * 0.90f), 1.6f, 1.6f), ui.brush);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + r * 0.50f, cy - r * 0.90f), 1.6f, 1.6f), ui.brush);
    // Rounded head outline
    const D2D1_RECT_F head = D2D1::RectF(cx - r * 0.78f, cy - r * 0.45f, cx + r * 0.78f, cy + r * 0.68f);
    ui.rt->DrawRoundedRectangle(D2D1::RoundedRect(head, r * 0.36f, r * 0.36f), ui.brush, 1.6f);
    // Eyes & tiny smile
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - r * 0.30f, cy + r * 0.04f), 1.7f, 1.7f), ui.brush);
    ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + r * 0.30f, cy + r * 0.04f), 1.7f, 1.7f), ui.brush);
    ui.rt->DrawLine(D2D1::Point2F(cx - r * 0.22f, cy + r * 0.36f), D2D1::Point2F(cx + r * 0.22f, cy + r * 0.36f), ui.brush, 1.3f);
}

void AssistantPopup::DrawStarVector(const UiResources& ui, float cx, float cy, float outerR, bool filled, const D2D1_COLOR_F& col) const noexcept {
    if (!ui.rt || !ui.brush || !starUnitGeo_ || outerR <= 0.1f) return;
    D2D1_MATRIX_3X2_F prevXf{};
    ui.rt->GetTransform(&prevXf);
    const D2D1_MATRIX_3X2_F xf =
        D2D1::Matrix3x2F::Scale(outerR, outerR) *
        D2D1::Matrix3x2F::Translation(cx, cy) *
        prevXf;
    ui.rt->SetTransform(xf);
    ui.brush->SetColor(draw::ApplyContentAlpha(ui, col));
    if (filled) ui.rt->FillGeometry(starUnitGeo_, ui.brush);
    else ui.rt->DrawGeometry(starUnitGeo_, ui.brush, 1.5f / outerR);
    ui.rt->SetTransform(prevXf);
}

void AssistantPopup::RenderButton(const UiResources& ui, const D2D1_RECT_F& accountCardRect) {
    if (!ui.rt || !ui.brush) return;
    EnsureResources(ui);
    const auto& pal = Theme::GetActiveTheme();
    const D2D1_RECT_F br = GetButtonRect(accountCardRect);
    const float cx = (br.left + br.right) * 0.5f;
    const float cy = (br.top + br.bottom) * 0.5f;
    const float rad = kBotBtnDiam * 0.5f;

    if (open_) {
        draw::FillCircle(ui, cx, cy, rad, pal.accent);
        DrawBotIcon(ui, cx, cy + 1.0f, 19.0f, pal.onAccentText);
    } else {
        draw::FillCircle(ui, cx, cy, rad, hoverBtn_ ? pal.accentSoftBg : Theme::BG_CARD_TOP);
        draw::DrawCircle(ui, cx, cy, rad, hoverBtn_ ? pal.accent : pal.cardBorder, 1.2f);
        DrawBotIcon(ui, cx, cy + 1.0f, 19.0f, hoverBtn_ ? pal.accent : pal.accentText);
    }

    if (hoverBtn_ && !open_) {
        const D2D1_RECT_F tip = D2D1::RectF(cx - 56.0f, br.top - 28.0f, cx + 56.0f, br.top - 6.0f);
        draw::FillRoundRect(ui, tip, 7.0f, Theme::WithAlpha(Theme::TEXT_PRIMARY, 0.94f));
        draw::DrawTextEllipsis(ui, L"Trợ lý & Đánh giá", fontBadge_ ? fontBadge_ : ui.fontBadge, tip,
            Theme::BG_CARD_TOP, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

void AssistantPopup::RenderPopup(const UiResources& ui, const D2D1_RECT_F& accountCardRect, float clientW, float clientH) {
    if (!IsOpen() || !ui.rt || !ui.brush) return;
    EnsureResources(ui);
    const auto& pal = Theme::GetActiveTheme();
    const float eased = EaseOutCubic(openProgress_);
    const float slideY = (1.0f - eased) * 10.0f;

    const D2D1_RECT_F btn = GetButtonRect(accountCardRect);
    D2D1_RECT_F pop = GetPopupRect(btn, clientW, clientH);
    pop.top += slideY;
    pop.bottom += slideY;
    const Layout lo = ComputeLayout(pop);

    UiResources pUi = ui;
    pUi.contentAlpha *= eased;

    // Soft outer border frame (0 PushLayer)
    draw::FillRoundRect(pUi, D2D1::RectF(pop.left - 1.0f, pop.top + 3.0f, pop.right + 1.0f, pop.bottom + 5.0f), 17.0f, Theme::HexColor(0x0F172A, 0.08f));
    draw::FillRoundRect(pUi, pop, 16.0f, Theme::BG_CARD_TOP);
    draw::DrawRoundRect(pUi, pop, 16.0f, pal.cardBorder, 1.2f);

    // Header
    const float avCx = pop.left + 28.0f;
    const float avCy = pop.top + 26.0f;
    draw::FillCircle(pUi, avCx, avCy, 14.0f, pal.accentSoftBg);
    DrawBotIcon(pUi, avCx, avCy + 0.5f, 16.0f, pal.accent);
    draw::DrawTextEllipsis(pUi, L"Sora Bot", fontTitle_ ? fontTitle_ : ui.fontCardTitle,
        D2D1::RectF(pop.left + 49.0f, pop.top + 10.0f, lo.closeBtn.left - 6.0f, pop.top + 29.0f),
        Theme::TEXT_PRIMARY, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextEllipsis(pUi, L"Trợ lý & Góp ý • 0% CPU", fontBadge_ ? fontBadge_ : ui.fontBadge,
        D2D1::RectF(pop.left + 49.0f, pop.top + 28.0f, lo.closeBtn.left - 6.0f, pop.top + 44.0f),
        Theme::TEXT_MUTED, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Close button
    const bool closeHov = (hover_.kind == HitKind::CloseBtn);
    if (closeHov) draw::FillRoundRect(pUi, lo.closeBtn, 8.0f, Theme::BG_SURFACE_HOVER);
    const float ccx = (lo.closeBtn.left + lo.closeBtn.right) * 0.5f;
    const float ccy = (lo.closeBtn.top + lo.closeBtn.bottom) * 0.5f;
    pUi.brush->SetColor(draw::ApplyContentAlpha(pUi, closeHov ? Theme::TEXT_PRIMARY : Theme::TEXT_SECONDARY));
    pUi.rt->DrawLine(D2D1::Point2F(ccx - 4.0f, ccy - 4.0f), D2D1::Point2F(ccx + 4.0f, ccy + 4.0f), pUi.brush, 1.5f);
    pUi.rt->DrawLine(D2D1::Point2F(ccx + 4.0f, ccy - 4.0f), D2D1::Point2F(ccx - 4.0f, ccy + 4.0f), pUi.brush, 1.5f);

    // Segmented 2-tab switcher with sliding indicator
    draw::FillRoundRect(pUi, lo.segWrap, 9.0f, Theme::BG_SURFACE_SUBTLE);
    const float tabW = lo.tabChat.right - lo.tabChat.left;
    const float indLeft = lo.tabChat.left + tabAnimPos_ * (tabW + 3.0f);
    draw::FillRoundRect(pUi, D2D1::RectF(indLeft, lo.tabChat.top, indLeft + tabW, lo.tabChat.bottom), 7.0f, Theme::BG_CARD_TOP);
    draw::DrawRoundRect(pUi, D2D1::RectF(indLeft, lo.tabChat.top, indLeft + tabW, lo.tabChat.bottom), 7.0f, pal.cardBorder, 0.8f);
    draw::DrawTextEllipsis(pUi, L"Trò chuyện", fontSmall_ ? fontSmall_ : ui.fontSmall, lo.tabChat,
        activeTab_ == 0 ? pal.accentText : Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    draw::DrawTextEllipsis(pUi, L"Đánh giá", fontSmall_ ? fontSmall_ : ui.fontSmall, lo.tabFeedback,
        activeTab_ == 1 ? pal.accentText : Theme::TEXT_SECONDARY, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    if (activeTab_ == 0) {
        // Chat tab
        pUi.rt->PushAxisAlignedClip(lo.chatViewport, D2D1_ANTIALIAS_MODE_ALIASED);
        float y = lo.chatViewport.top + 4.0f - chatScroll_.SnappedY(pUi.dpiScale);
        const float maxBubbleW = (lo.chatViewport.right - lo.chatViewport.left) - 24.0f;
        for (const auto& msg : messages_) {
            const float lineEst = std::ceil(static_cast<float>(msg.text.size()) / 38.0f);
            const float bh = (std::max)(34.0f, lineEst * 16.5f + 16.0f);
            const D2D1_RECT_F br = msg.fromBot
                ? D2D1::RectF(lo.chatViewport.left + 2.0f, y, lo.chatViewport.left + 2.0f + maxBubbleW, y + bh)
                : D2D1::RectF(lo.chatViewport.right - 2.0f - maxBubbleW * 0.86f, y, lo.chatViewport.right - 2.0f, y + bh);
            draw::FillRoundRect(pUi, br, 10.0f, msg.fromBot ? pal.accentSoftBg : pal.accent);
            draw::DrawTextClipped(pUi, msg.text, fontBody_ ? fontBody_ : ui.fontSmall,
                D2D1::RectF(br.left + 10.0f, br.top + 7.0f, br.right - 10.0f, br.bottom - 7.0f),
                msg.fromBot ? Theme::TEXT_PRIMARY : pal.onAccentText,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);
            y += bh + 8.0f;
        }
        // Quick question chips
        for (size_t i = 0; i < kQuickChips.size(); ++i) {
            const float ch = 26.0f;
            const D2D1_RECT_F cr = D2D1::RectF(lo.chatViewport.left + 2.0f, y, lo.chatViewport.right - 2.0f, y + ch);
            const bool hov = (hover_.kind == HitKind::Chip && hover_.index == static_cast<int>(i));
            draw::FillRoundRect(pUi, cr, 8.0f, hov ? pal.accentSoftBg : Theme::BG_CARD_TOP);
            draw::DrawRoundRect(pUi, cr, 8.0f, hov ? pal.accent : pal.cardBorder, 1.0f);
            draw::DrawTextEllipsis(pUi, kQuickChips[i], fontSmall_ ? fontSmall_ : ui.fontSmall,
                D2D1::RectF(cr.left + 10.0f, cr.top, cr.right - 10.0f, cr.bottom),
                pal.accentText, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            y += ch + 5.0f;
        }
        const float totalH = (y + chatScroll_.SnappedY(pUi.dpiScale)) - lo.chatViewport.top + 8.0f;
        const float vpH = lo.chatViewport.bottom - lo.chatViewport.top;
        const_cast<SmoothScrollController&>(chatScroll_).SetMaxScroll((std::max)(0.0f, totalH - vpH));
        pUi.rt->PopAxisAlignedClip();

        // Input box
        draw::FillRoundRect(pUi, lo.chatInput, 9.0f, Theme::BG_SURFACE_SUBTLE);
        draw::DrawRoundRect(pUi, lo.chatInput, 9.0f, chatFocused_ ? pal.accent : Theme::BORDER_DEFAULT, chatFocused_ ? 1.4f : 1.0f);
        draw::DrawTextEllipsis(pUi, chatInput_.empty() ? L"Hỏi Sora Bot..." : chatInput_,
            fontBody_ ? fontBody_ : ui.fontSmall,
            D2D1::RectF(lo.chatInput.left + 10.0f, lo.chatInput.top, lo.chatInput.right - 8.0f, lo.chatInput.bottom),
            chatInput_.empty() ? Theme::TEXT_MUTED : Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Send button (paper plane vector)
        const bool sHov = (hover_.kind == HitKind::SendBtn);
        draw::FillRoundRect(pUi, lo.sendBtn, 9.0f, sHov ? pal.accentHover : pal.accent);
        const float scx = (lo.sendBtn.left + lo.sendBtn.right) * 0.5f;
        const float scy = (lo.sendBtn.top + lo.sendBtn.bottom) * 0.5f;
        pUi.brush->SetColor(draw::ApplyContentAlpha(pUi, pal.onAccentText));
        pUi.rt->DrawLine(D2D1::Point2F(scx - 5.0f, scy), D2D1::Point2F(scx + 5.0f, scy), pUi.brush, 1.7f);
        pUi.rt->DrawLine(D2D1::Point2F(scx + 1.0f, scy - 4.0f), D2D1::Point2F(scx + 5.0f, scy), pUi.brush, 1.7f);
        pUi.rt->DrawLine(D2D1::Point2F(scx + 1.0f, scy + 4.0f), D2D1::Point2F(scx + 5.0f, scy), pUi.brush, 1.7f);
    } else {
        // Feedback tab (1-5 stars)
        const int activeStars = (hoverStar_ > 0) ? hoverStar_ : selectedStars_;
        const D2D1_COLOR_F gold = Theme::HexColor(0xF59E0B);
        for (int i = 0; i < 5; ++i) {
            const D2D1_RECT_F& sr = lo.stars[static_cast<size_t>(i)];
            const bool fill = (i + 1 <= activeStars);
            DrawStarVector(pUi, (sr.left + sr.right) * 0.5f, (sr.top + sr.bottom) * 0.5f, 14.0f, fill, fill ? gold : Theme::BORDER_ACTIVE);
        }
        draw::DrawTextEllipsis(pUi, kStarLabels[static_cast<size_t>((std::clamp)(activeStars, 0, 5))],
            fontSmall_ ? fontSmall_ : ui.fontSmall, lo.ratingLabel,
            activeStars > 0 ? Theme::STATUS_WARN : Theme::TEXT_SECONDARY,
            DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        if (feedbackSubmitted_) {
            draw::FillRoundRect(pUi, lo.thanksBanner, 12.0f, Theme::STATUS_OK_BG);
            draw::DrawRoundRect(pUi, lo.thanksBanner, 12.0f, Theme::HexColor(0xBBF7D0), 1.0f);
            const std::wstring thanksTxt = feedbackResultMsg_.empty()
                ? L"Cảm ơn bạn rất nhiều!\nĐã lưu đánh giá trên máy (config\\feedback.json)."
                : feedbackResultMsg_;
            draw::DrawTextClipped(pUi,
                thanksTxt,
                fontBody_ ? fontBody_ : ui.fontSmall,
                D2D1::RectF(lo.thanksBanner.left + 14.0f, lo.thanksBanner.top + 16.0f, lo.thanksBanner.right - 14.0f, lo.thanksBanner.bottom - 16.0f),
                Theme::STATUS_OK, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, true);
        } else {
            draw::FillRoundRect(pUi, lo.fbInput, 10.0f, Theme::BG_SURFACE_SUBTLE);
            draw::DrawRoundRect(pUi, lo.fbInput, 10.0f, feedbackFocused_ ? pal.accent : Theme::BORDER_DEFAULT, feedbackFocused_ ? 1.4f : 1.0f);
            draw::DrawTextClipped(pUi,
                feedbackInput_.empty() ? L"Góp ý thêm để Sora tốt hơn..." : feedbackInput_,
                fontBody_ ? fontBody_ : ui.fontSmall,
                D2D1::RectF(lo.fbInput.left + 10.0f, lo.fbInput.top + 10.0f, lo.fbInput.right - 10.0f, lo.fbInput.bottom - 10.0f),
                feedbackInput_.empty() ? Theme::TEXT_MUTED : Theme::TEXT_PRIMARY,
                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, true);

            // Attach image button + rounded thumbnail preview with remove X
            const bool attHov = (hover_.kind == HitKind::AttachImageBtn);
            draw::FillRoundRect(pUi, lo.attachBtn, 8.0f, attHov ? pal.accentSoftBg : Theme::BTN_SEC_BG);
            draw::DrawRoundRect(pUi, lo.attachBtn, 8.0f, attHov ? pal.accent : pal.cardBorder, 1.0f);
            draw::DrawTextEllipsis(pUi, feedbackImagePath_.empty() ? L"+ Thêm ảnh" : L"Đổi ảnh",
                fontSmall_ ? fontSmall_ : ui.fontSmall, lo.attachBtn,
                pal.accentText, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

            if (!feedbackImagePath_.empty()) {
                EnsureThumbBitmap(pUi.rt);
                if (thumbBitmap_) {
                    pUi.rt->DrawBitmap(thumbBitmap_, lo.thumbRect, (std::clamp)(pUi.contentAlpha, 0.0f, 1.0f),
                                       D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                } else {
                    draw::FillRoundRect(pUi, lo.thumbRect, 6.0f, Theme::BG_SURFACE_SUBTLE);
                }
                draw::DrawRoundRect(pUi, lo.thumbRect, 6.0f, pal.cardBorder, 1.0f);
                const float rx = (lo.removeImgBtn.left + lo.removeImgBtn.right) * 0.5f;
                const float ry = (lo.removeImgBtn.top + lo.removeImgBtn.bottom) * 0.5f;
                draw::FillCircle(pUi, rx, ry, 7.5f, Theme::STATUS_ERROR);
                pUi.brush->SetColor(draw::ApplyContentAlpha(pUi, pal.onAccentText));
                pUi.rt->DrawLine(D2D1::Point2F(rx - 2.6f, ry - 2.6f), D2D1::Point2F(rx + 2.6f, ry + 2.6f), pUi.brush, 1.5f);
                pUi.rt->DrawLine(D2D1::Point2F(rx + 2.6f, ry - 2.6f), D2D1::Point2F(rx - 2.6f, ry + 2.6f), pUi.brush, 1.5f);
            }

            const bool isSending = feedbackSending_.load(std::memory_order_acquire);
            const bool subHov = (!isSending && hover_.kind == HitKind::SubmitFeedback);
            draw::FillRoundRect(pUi, lo.submitBtn, 9.0f,
                isSending ? Theme::WithAlpha(pal.accent, 0.55f) : (subHov ? pal.accentHover : pal.accent));
            draw::DrawTextEllipsis(pUi, isSending ? L"Đang gửi..." : L"Gửi đánh giá",
                fontTitle_ ? fontTitle_ : ui.fontBody, lo.submitBtn,
                pal.onAccentText, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        const bool disHov = (hover_.kind == HitKind::DiscordBtn);
        draw::FillRoundRect(pUi, lo.discordBtn, 8.0f, disHov ? pal.accentSoftBg : Theme::BTN_SEC_BG);
        draw::DrawRoundRect(pUi, lo.discordBtn, 8.0f, disHov ? pal.accent : pal.cardBorder, 1.0f);
        draw::DrawTextEllipsis(pUi, L"Góp ý qua Discord", fontSmall_ ? fontSmall_ : ui.fontSmall, lo.discordBtn,
            pal.accentText, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

AssistantPopup::HitResult AssistantPopup::HitTestPopup(float x, float y, const Layout& lo) const noexcept {
    if (draw::PointInRect(x, y, lo.closeBtn)) return {HitKind::CloseBtn, 0};
    if (draw::PointInRect(x, y, lo.tabChat)) return {HitKind::TabChat, 0};
    if (draw::PointInRect(x, y, lo.tabFeedback)) return {HitKind::TabFeedback, 0};
    if (activeTab_ == 0) {
        if (draw::PointInRect(x, y, lo.chatInput)) return {HitKind::ChatInput, 0};
        if (draw::PointInRect(x, y, lo.sendBtn)) return {HitKind::SendBtn, 0};
        if (draw::PointInRect(x, y, lo.chatViewport)) {
            float cy = lo.chatViewport.top + 4.0f - chatScroll_.CurrentY();
            for (const auto& msg : messages_) {
                const float lineEst = std::ceil(static_cast<float>(msg.text.size()) / 38.0f);
                const float bh = (std::max)(34.0f, lineEst * 16.5f + 16.0f);
                cy += bh + 8.0f;
            }
            for (size_t i = 0; i < kQuickChips.size(); ++i) {
                const D2D1_RECT_F cr = D2D1::RectF(lo.chatViewport.left + 2.0f, cy, lo.chatViewport.right - 2.0f, cy + 26.0f);
                if (draw::PointInRect(x, y, cr)) return {HitKind::Chip, static_cast<int>(i)};
                cy += 31.0f;
            }
        }
    } else {
        for (int i = 0; i < 5; ++i) {
            if (draw::PointInRect(x, y, lo.stars[static_cast<size_t>(i)])) return {HitKind::Star, i + 1};
        }
        if (!feedbackSubmitted_) {
            if (!feedbackImagePath_.empty() && draw::PointInRect(x, y, lo.removeImgBtn)) return {HitKind::RemoveImageBtn, 0};
            if (draw::PointInRect(x, y, lo.attachBtn)) return {HitKind::AttachImageBtn, 0};
            if (draw::PointInRect(x, y, lo.fbInput)) return {HitKind::FeedbackInput, 0};
            if (draw::PointInRect(x, y, lo.submitBtn)) return {HitKind::SubmitFeedback, 0};
        }
        if (draw::PointInRect(x, y, lo.discordBtn)) return {HitKind::DiscordBtn, 0};
    }
    return {};
}

bool AssistantPopup::OnMouseMove(float x, float y, const D2D1_RECT_F& accountCardRect, float clientW, float clientH) {
    const D2D1_RECT_F btn = GetButtonRect(accountCardRect);
    const bool newHoverBtn = draw::PointInRect(x, y, btn);
    bool changed = (newHoverBtn != hoverBtn_);
    hoverBtn_ = newHoverBtn;
    if (!open_) {
        if (hover_.kind != HitKind::None || hoverStar_ != 0) {
            hover_ = {};
            hoverStar_ = 0;
            changed = true;
        }
        return changed;
    }
    const Layout lo = ComputeLayout(GetPopupRect(btn, clientW, clientH));
    const HitResult nh = HitTestPopup(x, y, lo);
    const int ns = (nh.kind == HitKind::Star) ? nh.index : 0;
    if (nh != hover_ || ns != hoverStar_) {
        hover_ = nh;
        hoverStar_ = ns;
        changed = true;
    }
    return changed;
}

bool AssistantPopup::OnMouseDown(float x, float y, const D2D1_RECT_F& accountCardRect, float clientW, float clientH) {
    const D2D1_RECT_F btn = GetButtonRect(accountCardRect);
    if (draw::PointInRect(x, y, btn)) return true;
    if (!open_) return false;
    const D2D1_RECT_F pop = GetPopupRect(btn, clientW, clientH);
    return draw::PointInRect(x, y, pop);
}

bool AssistantPopup::OnMouseUp(float x, float y, const D2D1_RECT_F& accountCardRect, float clientW, float clientH) {
    const D2D1_RECT_F btn = GetButtonRect(accountCardRect);
    if (draw::PointInRect(x, y, btn)) {
        Toggle();
        return true;
    }
    if (!open_) return false;
    const D2D1_RECT_F pop = GetPopupRect(btn, clientW, clientH);
    if (!draw::PointInRect(x, y, pop)) {
        Close();
        return true;
    }
    const Layout lo = ComputeLayout(pop);
    const HitResult hit = HitTestPopup(x, y, lo);
    switch (hit.kind) {
        case HitKind::CloseBtn:
            Close();
            return true;
        case HitKind::TabChat:
        case HitKind::TabFeedback: {
            const int nt = (hit.kind == HitKind::TabChat) ? 0 : 1;
            if (activeTab_ != nt) {
                activeTab_ = nt;
                tabAnimStart_ = tabAnimPos_;
                tabAnimTarget_ = static_cast<float>(nt);
                tabAnimElapsed_ = 0.0f;
                tabAnimating_ = true;
                chatFocused_ = false;
                feedbackFocused_ = false;
            }
            return true;
        }
        case HitKind::Chip:
            if (hit.index >= 0 && hit.index < static_cast<int>(kQuickChips.size())) {
                AskBot(kQuickChips[static_cast<size_t>(hit.index)]);
            }
            return true;
        case HitKind::ChatInput:
            chatFocused_ = true;
            feedbackFocused_ = false;
            return true;
        case HitKind::SendBtn:
            if (!chatInput_.empty()) {
                AskBot(chatInput_);
                chatInput_.clear();
            }
            return true;
        case HitKind::Star:
            selectedStars_ = hit.index;
            feedbackSubmitted_ = false;
            return true;
        case HitKind::FeedbackInput:
            feedbackFocused_ = true;
            chatFocused_ = false;
            return true;
        case HitKind::AttachImageBtn:
            if (!feedbackSending_.load(std::memory_order_acquire)) {
                PickFeedbackImage();
            }
            return true;
        case HitKind::RemoveImageBtn:
            ClearFeedbackImage();
            return true;
        case HitKind::SubmitFeedback: {
            if (feedbackSending_.load(std::memory_order_acquire)) return true;
            const ULONGLONG nowMs = ::GetTickCount64();
            if (lastFeedbackTickMs_ != 0 && (nowMs - lastFeedbackTickMs_) < kFeedbackCooldownMs) {
                const ULONGLONG waitSec = (kFeedbackCooldownMs - (nowMs - lastFeedbackTickMs_) + 999ULL) / 1000ULL;
                if (cb_.onInfoToast) {
                    cb_.onInfoToast(L"Vui lòng chờ " + std::to_wstring(waitSec) + L" giây trước khi gửi đánh giá tiếp.");
                }
                return true;
            }
            const int stars = (selectedStars_ > 0) ? selectedStars_ : 5;
            lastFeedbackTickMs_ = nowMs;
            SubmitFeedbackAsync(stars, feedbackInput_, feedbackImagePath_);
            return true;
        }
        case HitKind::DiscordBtn:
            if (cb_.onOpenDiscord) cb_.onOpenDiscord();
            return true;
        default:
            return true;
    }
}

bool AssistantPopup::OnMouseWheel(float delta, const D2D1_RECT_F& accountCardRect, float clientW, float clientH) {
    if (!open_ || activeTab_ != 0) return false;
    const Layout lo = ComputeLayout(GetPopupRect(GetButtonRect(accountCardRect), clientW, clientH));
    chatScroll_.OnWheelDelta(delta);
    (void)lo;
    return true;
}

bool AssistantPopup::OnChar(wchar_t ch) {
    if (!open_ || ch < 0x20 || ch == 0x7F) return false;
    if (chatFocused_ && activeTab_ == 0 && chatInput_.size() < 160u) {
        chatInput_.push_back(ch);
        return true;
    }
    if (feedbackFocused_ && activeTab_ == 1 && !feedbackSubmitted_ && feedbackInput_.size() < 400u) {
        feedbackInput_.push_back(ch);
        return true;
    }
    return false;
}

bool AssistantPopup::OnKeyDown(WPARAM vk) {
    if (!open_) return false;
    if (vk == VK_ESCAPE) {
        Close();
        return true;
    }
    if (chatFocused_ && activeTab_ == 0) {
        if (vk == VK_BACK && !chatInput_.empty()) { chatInput_.pop_back(); return true; }
        if (vk == VK_RETURN && !chatInput_.empty()) { AskBot(chatInput_); chatInput_.clear(); return true; }
    }
    if (feedbackFocused_ && activeTab_ == 1 && !feedbackSubmitted_) {
        if (vk == VK_BACK && !feedbackInput_.empty()) { feedbackInput_.pop_back(); return true; }
    }
    return false;
}

void AssistantPopup::AskBot(const std::wstring& question) {
    messages_.push_back({false, question});
    messages_.push_back({true, BuildBotReply(question)});
    chatScroll_.JumpTo(9999.0f);
}

std::wstring AssistantPopup::BuildBotReply(const std::wstring& question) const {
    const std::wstring q = ToLowerSimple(question);
    if (q.find(L"bot") != std::wstring::npos || q.find(L"là ai") != std::wstring::npos) {
        return L"Mình là Sora Bot — trợ lý nội bộ ngoại tuyến của Sora Utility (0% CPU nền), giúp bạn tra nhanh cách dùng các công cụ trong app.";
    }
    if (q.find(L"overdrive") != std::wstring::npos || q.find(L"hypercore") != std::wstring::npos) {
        return L"Overdrive là tăng tốc tạm thời theo phiên (tắt là hoàn tác ngay). HYPERCORE là tinh chỉnh sâu bền vững hơn nhưng vẫn có sao lưu gốc & bảo vệ Wi-Fi/VSS.";
    }
    if (q.find(L"xả ram") != std::wstring::npos || q.find(L"ram") != std::wstring::npos) {
        return L"Xả RAM sâu chỉ xả danh sách chờ & working set nền (loại trừ Sora, DWM, game đang chạy và không dùng RAMMap -Ew). Máy có thể khựng 1–2s rồi mượt hơn.";
    }
    if (q.find(L"hoàn tác") != std::wstring::npos || q.find(L"về gốc") != std::wstring::npos) {
        return L"Vào tab Khôi phục & Sửa lỗi để chọn mốc Sora + VSS hoặc bấm Về gốc 100%. Mọi thay đổi đều được BackupManager lưu giá trị gốc.";
    }
    if (q.find(L"đổi phím") != std::wstring::npos || q.find(L"phím") != std::wstring::npos) {
        return L"Mở Tối ưu hóa → Đổi phím nhanh, thêm quy tắc rồi bấm Áp dụng vào Windows (ghi Scancode Map thật, có nút Khôi phục gốc).";
    }
    if (q.find(L"tải nhanh") != std::wstring::npos || q.find(L"link") != std::wstring::npos) {
        return L"Tải nhanh hỗ trợ đa luồng HTTP Range (tự giảm luồng khi CDN giới hạn), tải tốt link trực tiếp HTTPS, GitHub, MediaFire và tự phát hiện lỗi rõ ràng.";
    }
    return L"Cảm ơn bạn đã hỏi! Bạn thử bấm các gợi ý bên dưới (Overdrive, HYPERCORE, Xả RAM, Hoàn tác, Đổi phím, Tải nhanh) hoặc góp ý trong tab Đánh giá nha.";
}

bool AssistantPopup::SaveFeedbackAtomic(int stars, const std::wstring& comment, const std::wstring& imagePath) const {
    const std::wstring dir = BackupManager::Instance().GetConfigDir();
    ::CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring path = dir + L"\\feedback.json";
    const std::wstring tmpPath = path + L".tmp";

    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    char tsBuf[64]{};
    std::snprintf(tsBuf, sizeof(tsBuf), "%04u-%02u-%02u %02u:%02u:%02u",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

    std::string json;
    json += "{\n";
    json += "  \"timestamp\": \"" + std::string(tsBuf) + "\",\n";
    json += "  \"version\": \"" + std::string(kVoltVersionString) + "\",\n";
    json += "  \"stars\": " + std::to_string((std::clamp)(stars, 1, 5)) + ",\n";
    json += "  \"comment\": \"" + JsonEscape(WideToUtf8(comment)) + "\",\n";
    json += "  \"imagePath\": \"" + JsonEscape(WideToUtf8(imagePath)) + "\"\n";
    json += "}\n";

    HANDLE h = ::CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = ::WriteFile(h, json.data(), static_cast<DWORD>(json.size()), &written, nullptr);
    ::CloseHandle(h);
    if (!ok || written != json.size()) {
        ::DeleteFileW(tmpPath.c_str());
        return false;
    }
    return ::MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
}

} // namespace volt
