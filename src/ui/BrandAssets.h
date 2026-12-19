#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include "views/ViewBase.h"

namespace volt {

class BrandAssets {
public:
    BrandAssets() noexcept = default;
    ~BrandAssets() noexcept;

    BrandAssets(const BrandAssets&) = delete;
    BrandAssets& operator=(const BrandAssets&) = delete;

    // Loads HICON from embedded IDI_APP_ICON (IDI_VOLT_ICON) at sizePx x sizePx,
    // with fallback to PrivateExtractIconsW from current executable path.
    // Caller owns returned HICON and must call ::DestroyIcon if non-null.
    static HICON LoadAppIcon(HINSTANCE hInst, int sizePx) noexcept;

    // Loads 64x64 Taskbar icon -> WIC 32bppPBGRA -> cached ID2D1Bitmap once per render target.
    bool EnsureDeviceResources(ID2D1RenderTarget* rt, HINSTANCE hInst = nullptr) noexcept;
    void DiscardDeviceResources() noexcept;

    ID2D1Bitmap* GetLogoBitmap() const noexcept { return logoBitmap_; }
    bool HasWicLogoBitmap() const noexcept { return logoBitmap_ != nullptr; }

    // Draws cached Taskbar icon bitmap snapped to integer coords with LINEAR interpolation.
    // Fallback (only if ui.appLogoBitmap == nullptr): dark titanium rounded badge (#0F172A -> #1E293B,
    // 1px #334155 border) with centered crisp bold white "VOLT".
    static void DrawLogo(
        const UiResources& ui,
        const D2D1_RECT_F& rect,
        float fallbackRadius = 7.0f
    ) noexcept;

private:
    ID2D1RenderTarget* cachedRt_   = nullptr;
    ID2D1Bitmap*       logoBitmap_ = nullptr;
};

} // namespace volt
