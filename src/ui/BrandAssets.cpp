#include "ui/BrandAssets.h"

#include "core/AppBrand.h"
#include "core/Win32Guards.h"
#include "resource.h"
#include "ui/Theme.h"

#include <objbase.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>

namespace volt {

namespace {

template <typename T>
struct ScopedComPtr {
    T* ptr = nullptr;

    ScopedComPtr() noexcept = default;
    ~ScopedComPtr() noexcept {
        if (ptr != nullptr) {
            ptr->Release();
            ptr = nullptr;
        }
    }

    ScopedComPtr(const ScopedComPtr&) = delete;
    ScopedComPtr& operator=(const ScopedComPtr&) = delete;
};

struct ScopedComInit {
    bool shouldUninit = false;

    ScopedComInit() noexcept {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        shouldUninit = SUCCEEDED(hr);
    }

    ~ScopedComInit() noexcept {
        if (shouldUninit) {
            ::CoUninitialize();
            shouldUninit = false;
        }
    }

    ScopedComInit(const ScopedComInit&) = delete;
    ScopedComInit& operator=(const ScopedComInit&) = delete;
};

} // namespace

BrandAssets::~BrandAssets() noexcept {
    DiscardDeviceResources();
}

HICON BrandAssets::LoadAppIcon(HINSTANCE hInst, int sizePx) noexcept {
    const int targetPx = (sizePx > 0) ? sizePx : 32;
    HINSTANCE mod = (hInst != nullptr) ? hInst : ::GetModuleHandleW(nullptr);

    HICON icon = static_cast<HICON>(::LoadImageW(
        mod,
        MAKEINTRESOURCEW(IDI_APP_ICON),
        IMAGE_ICON,
        targetPx,
        targetPx,
        LR_DEFAULTCOLOR
    ));
    if (icon != nullptr) {
        return icon;
    }

    // Fallback: extract embedded icon directly from the running executable path
    wchar_t exePath[MAX_PATH]{};
    const DWORD pathLen = ::GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (pathLen == 0 || pathLen >= MAX_PATH) {
        return nullptr;
    }

    UINT iconId = 0;
    ScopedIcon extracted;
    const UINT count = ::PrivateExtractIconsW(
        exePath,
        0,
        targetPx,
        targetPx,
        extracted.Put(),
        &iconId,
        1,
        LR_DEFAULTCOLOR
    );
    if (count == 0 || count == static_cast<UINT>(-1) || !extracted) {
        return nullptr;
    }
    return extracted.Release();
}

bool BrandAssets::EnsureDeviceResources(ID2D1RenderTarget* rt, HINSTANCE hInst) noexcept {
    if (rt == nullptr) {
        return false;
    }
    if (cachedRt_ == rt && logoBitmap_ != nullptr) {
        return true;
    }
    if (cachedRt_ != rt) {
        DiscardDeviceResources();
    }

    ScopedIcon icon(LoadAppIcon(hInst, 64));
    if (!icon) {
        return false;
    }

    ScopedComInit comInit;

    ScopedComPtr<IWICImagingFactory> wicFactory;
    HRESULT hr = ::CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&wicFactory.ptr)
    );
    if (FAILED(hr) || wicFactory.ptr == nullptr) {
        return false;
    }

    ScopedComPtr<IWICBitmap> wicBitmap;
    hr = wicFactory.ptr->CreateBitmapFromHICON(icon.Get(), &wicBitmap.ptr);
    if (FAILED(hr) || wicBitmap.ptr == nullptr) {
        return false;
    }

    ScopedComPtr<IWICFormatConverter> converter;
    hr = wicFactory.ptr->CreateFormatConverter(&converter.ptr);
    if (FAILED(hr) || converter.ptr == nullptr) {
        return false;
    }

    hr = converter.ptr->Initialize(
        wicBitmap.ptr,
        GUID_WICPixelFormat32bppPBGRA,
        WICBitmapDitherTypeNone,
        nullptr,
        0.0,
        WICBitmapPaletteTypeMedianCut
    );
    if (FAILED(hr)) {
        return false;
    }

    ID2D1Bitmap* d2dBitmap = nullptr;
    hr = rt->CreateBitmapFromWicBitmap(converter.ptr, nullptr, &d2dBitmap);
    if (FAILED(hr) || d2dBitmap == nullptr) {
        return false;
    }

    logoBitmap_ = d2dBitmap;
    cachedRt_   = rt;
    return true;
}

void BrandAssets::DiscardDeviceResources() noexcept {
    if (logoBitmap_ != nullptr) {
        logoBitmap_->Release();
        logoBitmap_ = nullptr;
    }
    cachedRt_ = nullptr;
}

void BrandAssets::DrawLogo(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    float fallbackRadius) noexcept {
    if (ui.rt == nullptr || rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }

    const float alpha = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (alpha <= 0.001f) {
        return;
    }

    const float x = std::roundf(rect.left);
    const float y = std::roundf(rect.top);
    const float w = (std::max)(1.0f, std::roundf(rect.right - rect.left));
    const float h = (std::max)(1.0f, std::roundf(rect.bottom - rect.top));
    const D2D1_RECT_F snapped = D2D1::RectF(x, y, x + w, y + h);

    // Hot path: draw cached 64x64 Taskbar WIC -> ID2D1Bitmap with zero allocations
    if (ui.appLogoBitmap != nullptr) {
        ui.rt->DrawBitmap(
            ui.appLogoBitmap,
            snapped,
            alpha,
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
        );
        return;
    }

    // Fallback path (only when WIC bitmap is unavailable):
    // Dark titanium rounded badge (#0F172A -> #1E293B, 1px #334155 border) + centered bold white "VOLT"
    const float radius = (std::clamp)(fallbackRadius, 0.0f, (std::min)(w, h) * 0.5f);
    const D2D1_COLOR_F cTop = draw::ApplyContentAlpha(ui, Theme::BRAND34_FALLBACK_TOP);
    const D2D1_COLOR_F cBot = draw::ApplyContentAlpha(ui, Theme::BRAND34_FALLBACK_BOT);

    bool filledGradient = false;
    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, cTop},
        {1.0f, cBot}
    };
    ScopedComPtr<ID2D1GradientStopCollection> stopCol;
    if (SUCCEEDED(ui.rt->CreateGradientStopCollection(stops, 2, &stopCol.ptr)) && stopCol.ptr != nullptr) {
        ScopedComPtr<ID2D1LinearGradientBrush> gradBrush;
        const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
            D2D1::Point2F(snapped.left, snapped.top),
            D2D1::Point2F(snapped.left, snapped.bottom)
        );
        if (SUCCEEDED(ui.rt->CreateLinearGradientBrush(props, stopCol.ptr, &gradBrush.ptr)) && gradBrush.ptr != nullptr) {
            ui.rt->FillRoundedRectangle(D2D1::RoundedRect(snapped, radius, radius), gradBrush.ptr);
            filledGradient = true;
        }
    }
    if (!filledGradient) {
        draw::FillRoundRect(ui, snapped, radius, Theme::BRAND34_FALLBACK_TOP);
    }

    draw::DrawRoundRect(ui, snapped, radius, Theme::BRAND34_FALLBACK_BORDER, 1.0f);

    if (ui.brush == nullptr) {
        return;
    }

    const float fontSize = (std::clamp)((std::min)(w, h) * 0.30f, 7.0f, 16.0f);
    ScopedComPtr<IDWriteTextFormat> fallbackFmt;
    if (ui.dw != nullptr) {
        HRESULT hr = ui.dw->CreateTextFormat(
            Theme::FONT_FAMILY,
            nullptr,
            DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            fontSize,
            L"en-US",
            &fallbackFmt.ptr
        );
        if (FAILED(hr) || fallbackFmt.ptr == nullptr) {
            (void)ui.dw->CreateTextFormat(
                Theme::FONT_FAMILY_FALLBACK,
                nullptr,
                DWRITE_FONT_WEIGHT_BOLD,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                fontSize,
                L"en-US",
                &fallbackFmt.ptr
            );
        }
    }

    IDWriteTextFormat* fmt = (fallbackFmt.ptr != nullptr) ? fallbackFmt.ptr : ui.fontBadge;
    if (fmt != nullptr) {
        draw::DrawTextClipped(
            ui,
            kAppBrandShort,
            fmt,
            snapped,
            Theme::BRAND34_FALLBACK_TEXT,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            false
        );
    }
}

} // namespace volt
