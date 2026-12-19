#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include "core/AppVersion.h"
#include "engine/AutoUpdateEngine.h"
#include "ui/SmoothScrollController.h"
#include "ui/Theme.h"
#include "views/ViewBase.h"

#include <functional>
#include <string>
#include <vector>

namespace volt {

struct UpdateModalCallbacks {
    std::function<void(const UpdateReleaseInfo& info)> onStartDownload;
    std::function<void()> onCancelDownload;
    std::function<void(const std::string& version)> onSkipVersion;
    std::function<void()> onRemindLater;
};

// Centered 500px VOLT Aero-Tech Auto-Update Modal (Obsidian-Steel Header + Porcelain Body,
// Smooth-Scroll Changelog, Live Download/SHA-256 Progress, ZERO PushLayer, 0.0% CPU idle).
class UpdateModal {
public:
    UpdateModal() noexcept = default;
    ~UpdateModal() noexcept;

    UpdateModal(const UpdateModal&) = delete;
    UpdateModal& operator=(const UpdateModal&) = delete;

    void SetCallbacks(UpdateModalCallbacks cb);
    void Open(const UpdateReleaseInfo& info) noexcept;
    void Close() noexcept;
    bool IsOpen() const noexcept;
    bool IsDownloading() const noexcept;
    void SetProgress(const UpdateDownloadProgress& progress) noexcept;

    void Render(const UiResources& ui, float clientW, float clientH);
    bool OnMouseMove(float x, float y, float clientW, float clientH);
    bool OnMouseDown(float x, float y, float clientW, float clientH);
    bool OnMouseUp(float x, float y, float clientW, float clientH);
    bool OnMouseWheel(float delta, float clientW, float clientH);
    bool OnKeyDown(WPARAM vk);
    bool UpdateAnimation(float dtSeconds);
    bool NeedsAnimation() const noexcept;
    bool WantsHandCursor() const noexcept;
    void OnDiscardDeviceResources() noexcept;

private:
    enum class HitKind : int {
        None = 0,
        Backdrop,
        BtnCloseX,
        BtnSkipVersion,
        BtnRemindLater,
        BtnUpdateNow,
        BtnCancelDownload,
        ScrollbarThumb,
        ScrollbarTrack
    };

    struct CachedBulletLayout {
        IDWriteTextLayout* layout = nullptr;
        float topY = 0.0f;
        float height = 0.0f;
    };

    struct LayoutMetrics {
        D2D1_RECT_F fullRect{};
        D2D1_RECT_F modalRect{};
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F iconBoxRect{};
        D2D1_RECT_F btnCloseXRect{};

        D2D1_RECT_F sectionLabelRect{};
        D2D1_RECT_F changelogBoxRect{};
        D2D1_RECT_F changelogViewport{};
        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;

        D2D1_RECT_F progressAreaRect{};

        D2D1_RECT_F footerRect{};
        D2D1_RECT_F btnSkipRect{};
        D2D1_RECT_F btnRemindRect{};
        D2D1_RECT_F btnUpdateRect{};
        D2D1_RECT_F btnCancelDlRect{};
    };

    void EnsureDeviceResources(const UiResources& ui) noexcept;
    void EnsureIndependentResources(const UiResources& ui) noexcept;
    void RebuildChangelogLayoutsIfNeeded(IDWriteFactory* dw, float innerWidth) const noexcept;
    void ReleaseChangelogLayouts() const noexcept;
    void ReleaseDeviceResources() noexcept;
    void ReleaseIndependentResources() noexcept;

    bool CanDismiss() const noexcept;
    bool CanCancelDownload() const noexcept;
    LayoutMetrics ComputeLayout(float clientW, float clientH) const noexcept;
    HitKind HitTest(float x, float y, const LayoutMetrics& m) const noexcept;

    UpdateModalCallbacks cb_{};
    bool open_ = false;
    UpdateReleaseInfo info_{};
    UpdateDownloadProgress progress_{};

    SmoothScrollController scroll_;
    bool draggingScrollbar_ = false;
    float scrollbarDragOffsetY_ = 0.0f;

    HitKind hover_ = HitKind::None;
    HitKind pressed_ = HitKind::None;

    // Cached device-dependent D2D brushes (released in OnDiscardDeviceResources & destructor)
    ID2D1RenderTarget* cachedRt_ = nullptr;
    ID2D1LinearGradientBrush* brHeaderBg_ = nullptr;
    ID2D1RadialGradientBrush* brHeaderGlow_ = nullptr;
    ID2D1LinearGradientBrush* brProgressFill_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryBtn_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryBtnHover_ = nullptr;

    // Cached device-independent D2D / DirectWrite resources
    ID2D1Factory* cachedFactory_ = nullptr;
    ID2D1StrokeStyle* strokeRound_ = nullptr;
    ID2D1PathGeometry* geoUpdateArrows_ = nullptr;

    IDWriteFactory* cachedDw_ = nullptr;
    IDWriteTextFormat* fmtTitle18_ = nullptr;
    IDWriteTextFormat* fmtSecLabel13_ = nullptr;
    IDWriteTextFormat* fmtPill11Bold_ = nullptr;
    IDWriteTextFormat* fmtMeta115_ = nullptr;
    IDWriteTextFormat* fmtBullet125_ = nullptr;
    IDWriteTextFormat* fmtBtn125_ = nullptr;
    IDWriteTextFormat* fmtStatus12_ = nullptr;
    IDWriteTextFormat* fmtErrorWrap12_ = nullptr;

    // Cached pre-measured changelog text layouts (ZERO per-frame layout allocs while scrolling)
    mutable float cachedLayoutWidth_ = 0.0f;
    mutable float cachedContentHeight_ = 0.0f;
    mutable bool layoutDirty_ = true;
    mutable std::vector<CachedBulletLayout> changelogLayouts_;
};

} // namespace volt
