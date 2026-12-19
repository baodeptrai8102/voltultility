#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d2d1.h>
#include <dwrite.h>

#include <array>
#include <functional>
#include <string>

#include "engine/SpeedTestEngine.h"
#include "views/ViewBase.h"

namespace volt {

struct SpeedTestSubViewCallbacks {
    std::function<void()> onStartTest;
    std::function<void()> onCancelTest;
    std::function<void()> onOpenDnsTab; // "Đổi DNS →" jumps straight to Tối ưu DNS
};

// SubView for Tab 2 (Tối ưu hóa -> Đo tốc độ mạng):
// - VOLT Aero-Tech Ice-White surface + Obsidian-Carbon VOLT Hyper-Tachometer dial
// - 60 FPS spring-damper needle, live gradient progress bar with shimmer while running,
//   2x2 big telemetry cards, 2x2 5-star real-world experience ratings, 4-column network strip
// - ZERO PushLayer, ZERO per-frame D2D/DWrite allocations, 0.0000% CPU idle when settled
class SpeedTestSubView final : public ViewBase {
public:
    SpeedTestSubView();
    ~SpeedTestSubView() override;
    SpeedTestSubView(const SpeedTestSubView&) = delete;
    SpeedTestSubView& operator=(const SpeedTestSubView&) = delete;

    void SetCallbacks(SpeedTestSubViewCallbacks cb);
    void SetSnapshot(const SpeedTestSnapshot& snap);
    void SetActiveDnsLabel(const std::wstring& dnsLabel);
    bool IsRunning() const noexcept;

    // Piecewise-logarithmic scale mapper matching the 9 dial stops:
    // [0, 5, 10, 50, 100, 250, 500, 750, 1000] Mbps -> [0.0 .. 1.0].
    static float SpeedToNormalized(double mbps) noexcept;

    // ViewBase overrides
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
    static constexpr size_t kArcSegments = 64u;
    static constexpr size_t kScaleStopCount = 9u;

    enum class HitKind : int {
        None = 0,
        BtnOpenDns,
        BtnPrimaryCta
    };

    struct LayoutMetrics {
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F btnOpenDnsRect{};
        D2D1_RECT_F btnPrimaryCtaRect{};

        D2D1_RECT_F leftCardRect{};
        D2D1_RECT_F rightCardRect{};
        D2D1_RECT_F stripRect{};

        D2D1_POINT_2F dialCenter{};
        float dialScale = 1.0f;
        D2D1_RECT_F progressZoneRect{};
        D2D1_RECT_F progressTrackRect{};

        std::array<D2D1_RECT_F, 4> metricCardRects{};
        D2D1_RECT_F ratingHeadingRect{};
        std::array<D2D1_RECT_F, 4> ratingCardRects{};
        std::array<D2D1_RECT_F, 4> stripCellRects{};
    };

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const noexcept;
    HitKind HitTest(float x, float y, const LayoutMetrics& m) const noexcept;

    void EnsureFactoryResources(const UiResources& ui) noexcept;
    void EnsureDeviceResources(ID2D1RenderTarget* rt) noexcept;
    void ReleaseDeviceResources() noexcept;
    void ReleaseAllResources() noexcept;

    void RenderHeader(const UiResources& ui, const LayoutMetrics& m) const noexcept;
    void RenderTachometerCard(const UiResources& ui, const LayoutMetrics& m) const noexcept;
    void RenderDial(const UiResources& ui, const LayoutMetrics& m) const noexcept;
    void RenderProgressBar(const UiResources& ui, const LayoutMetrics& m) const noexcept;
    void RenderMetricsAndRatingsCard(const UiResources& ui, const LayoutMetrics& m) const noexcept;
    void RenderNetworkStrip(const UiResources& ui, const LayoutMetrics& m) const noexcept;

    SpeedTestSubViewCallbacks callbacks_{};
    SpeedTestSnapshot snap_{};
    std::wstring activeDnsLabel_ = L"Tự động DHCP";

    // Cached DNS pill display text & measured widths (ZERO per-frame text measurement!)
    std::wstring dnsPillText_ = L"DNS: Tự động DHCP";
    mutable float cachedTitleW_ = -1.0f;
    mutable float cachedDnsPillW_ = -1.0f;
    mutable bool dnsPillWidthDirty_ = true;

    // 60 FPS spring-damper needle + smooth progress + shimmer animation state
    float targetNeedleNorm_ = 0.0f;
    float needleNorm_ = 0.0f;
    float needleVel_ = 0.0f;

    double targetMbps_ = 0.0;
    double displayedMbps_ = 0.0;

    float targetProgress_ = 0.0f;
    float displayedProgress_ = 0.0f;
    float shimmerPhase_ = 0.0f;

    // Interaction state
    HitKind hover_ = HitKind::None;
    HitKind pressed_ = HitKind::None;

    // Device-independent cached resources (created once)
    bool factoryResReady_ = false;
    ID2D1StrokeStyle* roundStroke_ = nullptr;
    ID2D1StrokeStyle* flatStroke_ = nullptr;
    ID2D1PathGeometry* minorTicksGeo_ = nullptr;
    ID2D1PathGeometry* majorTicksGeo_ = nullptr;
    ID2D1PathGeometry* arcTrackGeo_ = nullptr;
    std::array<ID2D1PathGeometry*, kArcSegments> arcSegGeos_{};
    ID2D1PathGeometry* needleGlowGeo_ = nullptr;
    ID2D1PathGeometry* needleCoreGeo_ = nullptr;
    ID2D1PathGeometry* starGeo_ = nullptr;

    IDWriteTextFormat* fontTitle20Bold_ = nullptr;
    IDWriteTextFormat* fontCard14Semi_ = nullptr;
    IDWriteTextFormat* fontDialScale_ = nullptr;
    IDWriteTextFormat* fontDialHero_ = nullptr;
    IDWriteTextFormat* fontDialUnit_ = nullptr;
    IDWriteTextFormat* fontMetricVal_ = nullptr;
    IDWriteTextFormat* fontMetricUnit_ = nullptr;
    IDWriteTextFormat* fontLabelSemi_ = nullptr;
    IDWriteTextFormat* fontMicroCaps_ = nullptr;
    IDWriteTextFormat* fontTelemetryVal_ = nullptr;
    std::array<IDWriteInlineObject*, 7> ellipsisSigns_{};

    // Device-dependent cached brushes (rebuilt cleanly on device loss)
    bool deviceResReady_ = false;
    ID2D1LinearGradientBrush* brBezel_ = nullptr;
    ID2D1RadialGradientBrush* brDialDisk_ = nullptr;
    ID2D1LinearGradientBrush* brProgressFill_ = nullptr;
    ID2D1LinearGradientBrush* brProgressShimmer_ = nullptr;
    ID2D1LinearGradientBrush* brCtaNormal_ = nullptr;
    ID2D1LinearGradientBrush* brCtaHover_ = nullptr;
    ID2D1LinearGradientBrush* brCtaPressed_ = nullptr;
    ID2D1LinearGradientBrush* brStopNormal_ = nullptr;
    ID2D1LinearGradientBrush* brStopHover_ = nullptr;
};

} // namespace volt
