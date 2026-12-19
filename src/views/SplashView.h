#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "engine/BundledSilentInstallerEngine.h"
#include "engine/MicrosoftRuntimeBootstrapEngine.h"
#include "engine/ToolBootstrapEngine.h"
#include "views/ViewBase.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace volt {

// 60 FPS Aero-Tech Startup Splash Screen for VOLT Engine v3.0.
// Supports Offline Bundle silent installer mode (setup_deps\ dynamic pills + clean Launch-2 mode),
// Microsoft online bootstrap mode, and legacy tools mode — with counter-rotating orbital arcs,
// CNC Titanium hub + synced 48x48 Taskbar logo, and 3-stop shimmer bar (strict <= 98% cap until verified).
// ZERO PushLayer, ZERO lightning icons, ZERO hardcoded hex, 0.0% CPU idle when animating_ == false.
class SplashView final : public ViewBase {
public:
    static constexpr uint32_t kMinSplashDurationMs = 1400u;

    SplashView();
    ~SplashView() override;

    SplashView(const SplashView&) = delete;
    SplashView& operator=(const SplashView&) = delete;

    void StartBootSequence() noexcept;
    void SetHardwareReady(bool ready) noexcept;
    void SetAuthCheckReady(bool ready) noexcept;
    bool IsMinDurationMet() const noexcept;
    uint32_t GetElapsedMs() const noexcept;

    void SetBundleProgress(const BundleInstallProgress& prog);
    void SetMsProgress(const MicrosoftBootstrapProgress& prog);
    void SetProgress(const ToolBootstrapProgress& prog);
    void SetCallbacks(std::function<void()> onRetry, std::function<void()> onContinueOffline);
    void SetAnimating(bool active) noexcept;

    void Render(const UiResources& ui, const D2D1_RECT_F& bounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) override;
    void OnDeactivate() override;
    void OnDiscardDeviceResources() noexcept override;
    bool WantsHandCursor() const noexcept override;
    bool UpdateAnimation(float dtSeconds) override;
    bool NeedsAnimation() const noexcept override;

private:
    enum class ProgressMode : int {
        LegacyTools = 0,
        MsOnline = 1,
        OfflineBundle = 2
    };

    enum class HitKind : int {
        None = 0,
        BtnRetry,
        BtnContinueOffline
    };

    struct LayoutMetrics {
        float cx = 630.0f;
        float baseY = 0.0f;
        float haloCy = 340.0f;
        float hubCy = 286.0f;
        float lockupY = 398.0f;
        float barLeft = 400.0f;
        float barRight = 860.0f;
        float barTop = 468.0f;
        float pillsTop = 502.0f;
        D2D1_RECT_F btnRetryRect{};
        D2D1_RECT_F btnOfflineRect{};
    };

    void EnsureDeviceResources(const UiResources& ui) noexcept;
    void EnsureIndependentResources(const UiResources& ui) noexcept;
    void ReleaseDeviceResources() noexcept;
    void ReleaseIndependentResources() noexcept;

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const noexcept;
    HitKind HitTest(float x, float y, const LayoutMetrics& m) const noexcept;
    bool IsRecoveryVisible() const noexcept;

    ProgressMode progressMode_ = ProgressMode::OfflineBundle;
    BundleInstallProgress bundleProgress_{};
    MicrosoftBootstrapProgress msProgress_{};
    ToolBootstrapProgress progress_{};
    std::function<void()> onRetry_;
    std::function<void()> onContinueOffline_;

    bool animating_ = true;
    bool hardwareReady_ = false;
    bool authCheckReady_ = false;
    float bootElapsedSec_ = 0.0f;
    float displayProgress_ = 0.0f;
    float arc1AngleDeg_ = 0.0f;
    float arc2AngleDeg_ = 140.0f;
    float shimmerPhase_ = 0.0f;

    HitKind hover_ = HitKind::None;
    HitKind pressed_ = HitKind::None;

    // Cached device-dependent D2D brushes (ZERO per-frame brush allocs)
    ID2D1RenderTarget* cachedRt_ = nullptr;
    ID2D1LinearGradientBrush* brBgGrad_ = nullptr;
    ID2D1RadialGradientBrush* brHalo_ = nullptr;
    ID2D1LinearGradientBrush* brCncRing_ = nullptr;
    ID2D1LinearGradientBrush* brProgFill_ = nullptr;
    ID2D1LinearGradientBrush* brShimmer_ = nullptr;
    ID2D1LinearGradientBrush* brRetryBtn_ = nullptr;
    ID2D1LinearGradientBrush* brRetryBtnHover_ = nullptr;

    // Cached device-independent D2D / DWrite resources
    ID2D1Factory* cachedFactory_ = nullptr;
    ID2D1StrokeStyle* roundStrokeStyle_ = nullptr;
    ID2D1PathGeometry* arc1Geo_ = nullptr;
    ID2D1PathGeometry* arc2Geo_ = nullptr;

    IDWriteFactory* cachedDw_ = nullptr;
    IDWriteTextFormat* fontBrandBold_ = nullptr;
    IDWriteTextFormat* fontBrandSemi_ = nullptr;
    IDWriteTextFormat* fontSubtitle_ = nullptr;
    IDWriteTextFormat* fontStatus_ = nullptr;
    IDWriteTextFormat* fontPctBold_ = nullptr;
    IDWriteTextFormat* fontPillSemi_ = nullptr;
    IDWriteTextFormat* fontBtnSemi_ = nullptr;
    IDWriteTextLayout* subtitleLayout_ = nullptr;
    float brandShortW_ = 74.0f;
    float brandAccentW_ = 90.0f;
    mutable std::vector<float> cachedPillWidths_;
    mutable std::wstring cachedSinglePillText_;
    mutable bool pillWidthsDirty_ = true;
};

} // namespace volt
