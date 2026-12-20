#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <array>
#include <cstdint>
#include <functional>
#include <string>

#include "engine/PowerProfileEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

struct PowerSubViewCallbacks {
    std::function<void(PowerPlanPreset)> onSelectPreset;
    std::function<void()> onCreateUltimate;
    std::function<void()> onOpenWindowsPowerOptions;
    std::function<void(bool isSleep, bool isAc, uint32_t seconds)> onSetTimeout;
    std::function<void(uint32_t mode0to5)> onSetCpuBoostMode;
};

class PowerSubView {
public:
    PowerSubView();
    ~PowerSubView();

    void SetCallbacks(PowerSubViewCallbacks cb);
    void SetSnapshot(const FullPowerSnapshot& snap);
    void SetBusy(bool busy) noexcept;
    bool IsPopupOpen() const noexcept;
    bool HasOpenDropdown() const noexcept;
    bool CloseOpenDropdown() noexcept;

    void Render(const UiResources& ui, const D2D1_RECT_F& contentBounds);
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds);
    bool OnKeyDown(WPARAM vk);
    void OnDeactivate();
    void OnDiscardDeviceResources() noexcept;
    bool WantsHandCursor() const noexcept;
    bool UpdateAnimation(float dtSeconds);
    bool NeedsAnimation() const noexcept;

private:
    static constexpr int kPresetCount = 4;
    static constexpr int kDropdownCount = 4; // 0=ScreenDC, 1=ScreenAC, 2=SleepDC, 3=SleepAC
    static constexpr int kBoostModeCount = 6;
    static constexpr int kPopupChoiceCount = 8;

    enum class HitKind {
        None = 0,
        BtnCreateUltimate,
        BtnOpenPowerOptions,
        PresetCard,
        TimeoutDropdown,
        BoostModeCard,
        PopupItem,
        PopupBackdrop,
        ScrollbarThumb,
        ScrollbarTrack
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int index = -1;

        bool operator==(const HitResult& rhs) const noexcept {
            return kind == rhs.kind && index == rhs.index;
        }
        bool operator!=(const HitResult& rhs) const noexcept {
            return !(*this == rhs);
        }
    };

    struct LayoutMetrics {
        // Fixed Header
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F btnCreateUltimate{};
        D2D1_RECT_F btnOpenOptions{};

        // Scrollable Viewport & Scrollbar
        D2D1_RECT_F scrollViewport{};
        D2D1_RECT_F scrollTrack{};
        D2D1_RECT_F scrollThumb{};
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;

        // 2-Column Parallel Aero-Tech Layout (46% Left / 54% Right — no 01/02/03 stack!)
        // Left Column (46%): Stacked System Plans list + 2x3 Auto-Timeout table
        D2D1_RECT_F block01Rect{};
        std::array<D2D1_RECT_F, kPresetCount> presetCards{};

        D2D1_RECT_F block02Rect{};
        float block02ColMidX = 0.0f;
        D2D1_RECT_F block02LeftHeader{};
        D2D1_RECT_F block02RightHeader{};
        std::array<D2D1_RECT_F, kDropdownCount> dropdownLabels{};
        std::array<D2D1_RECT_F, kDropdownCount> dropdownRects{};

        // Right Column (54%): Horizontal 6-step CPU Boost selector + Dynamic Explanation + Real Power Hint
        D2D1_RECT_F block03Rect{};
        std::array<D2D1_RECT_F, kBoostModeCount> boostCards{};
        D2D1_RECT_F boostSliderTrack{};
        D2D1_RECT_F boostExplainBox{};
        D2D1_RECT_F powerHintStrip{};

        // Floating Dropdown Popup Menu (rendered outside scroll clip)
        D2D1_RECT_F popupRect{};
        std::array<D2D1_RECT_F, kPopupChoiceCount> popupItemRects{};
    };

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& contentBounds) const noexcept;
    HitResult HitTest(float x, float y, const LayoutMetrics& m) const noexcept;
    uint32_t GetDropdownCurrentSec(int dropdownIdx) const noexcept;
    static void DecodeDropdownIndex(int dropdownIdx, bool& outIsSleep, bool& outIsAc) noexcept;

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void ReleaseCachedResources() noexcept;

    void RenderHeader(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderElevatedCard(const UiResources& ui, const D2D1_RECT_F& rect, float radius) const noexcept;
    void RenderBlockHeader(const UiResources& ui,
                           const D2D1_RECT_F& cardRect,
                           std::wstring_view moduleNum,
                           std::wstring_view title,
                           std::wstring_view rightHint) const;
    void RenderBlock01Presets(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderBlock02Timeouts(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderBlock03BoostModes(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderDropdownPopup(const UiResources& ui, const LayoutMetrics& m) const;

    PowerSubViewCallbacks callbacks_{};
    FullPowerSnapshot snapshot_{};
    bool busy_ = false;
    int openDropdown_ = -1; // -1 = closed, 0..3 = open dropdown index

    SmoothScrollController scroll_;
    bool draggingScrollbar_ = false;
    float scrollbarDragOffsetY_ = 0.0f;

    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;
    float lastMouseX_ = -1.0f;
    float lastMouseY_ = -1.0f;
    HitResult hover_{};
    HitResult pressed_{};

    // Cached Direct2D & DirectWrite resources (ZERO per-frame allocations)
    mutable ID2D1RenderTarget* cachedRt_ = nullptr;
    mutable ID2D1StrokeStyle* roundStrokeStyle_ = nullptr;
    mutable ID2D1PathGeometry* geoGauge_ = nullptr;
    mutable ID2D1PathGeometry* geoTrend_ = nullptr;
    mutable ID2D1PathGeometry* geoScale_ = nullptr;
    mutable ID2D1PathGeometry* geoLeaf_ = nullptr;
    mutable ID2D1PathGeometry* geoMonitor_ = nullptr;
    mutable ID2D1PathGeometry* geoMoon_ = nullptr;

    mutable ID2D1LinearGradientBrush* brCardBg_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtnHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brBottomFade_ = nullptr;

    mutable IDWriteTextFormat* fontTitle20Bold_ = nullptr;
    mutable IDWriteTextFormat* fontBlockTitle14Bold_ = nullptr;
    mutable IDWriteTextFormat* fontCardTitle13Semi_ = nullptr;
    mutable IDWriteTextFormat* fontBtn12Semi_ = nullptr;
    mutable IDWriteTextFormat* fontDesc115_ = nullptr;
    mutable IDWriteTextFormat* fontNum11Bold_ = nullptr;
};

} // namespace volt
