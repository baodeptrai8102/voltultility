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
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "engine/DisplayEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

struct DisplayViewCallbacks {
    std::function<void()> onRefreshDisplays;
    std::function<void(const std::wstring& devName,
                       uint32_t width,
                       uint32_t height,
                       uint32_t hz,
                       DisplayScalingMode scaling)> onApplyDisplayMode;
    std::function<void()> onConfirmKeepMode;
    std::function<void()> onRevertMode;
    std::function<void(const std::wstring& devName, const DisplayColorSettings& cfg)> onPreviewColor;
    std::function<void(const std::wstring& devName, const DisplayColorSettings& cfg)> onCommitColor;
    std::function<void(const std::wstring& devName)> onResetColor;
};

class DisplayView final : public ViewBase {
public:
    DisplayView();
    ~DisplayView() override;

    DisplayView(const DisplayView&) = delete;
    DisplayView& operator=(const DisplayView&) = delete;

    // Public configuration & state setters
    void SetCallbacks(DisplayViewCallbacks cb);
    void SetMonitors(const std::vector<DisplayMonitorInfo>& monitors);
    void SetColorSettings(const DisplayColorSettings& cfg);
    void SetSubTab(int subTab);
    int GetSubTab() const noexcept { return subTab_; }
    void SetBusy(bool busy, const std::wstring& busyMessage = L"");

    // Mandatory 15-second rollback confirmation modal API
    void ShowRollbackModal(int secondsLeft, const std::wstring& targetDesc);
    void UpdateRollbackCountdown(int secondsLeft);
    void HideRollbackModal();
    bool IsRollbackModalOpen() const noexcept { return rollbackModalOpen_; }

    // ViewBase overrides (MainWindow integration & offscreen tab transitions)
    void Render(const UiResources& ui, const D2D1_RECT_F& bounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseWheel(float delta, const D2D1_RECT_F& bounds) override;
    bool OnKeyDown(WPARAM vk) override;
    void OnDeactivate() override;
    void OnDiscardDeviceResources() noexcept override;
    bool WantsHandCursor() const noexcept override;
    bool UpdateAnimation(float dtSeconds) override;
    bool NeedsAnimation() const noexcept override;

    // Direct standalone overloads (width/height window coordinates)
    void Render(ID2D1RenderTarget* rt, IDWriteFactory* dwFactory, float width, float height);
    bool OnMouseMove(float x, float y);
    bool OnMouseDown(float x, float y);
    bool OnMouseUp(float x, float y);
    bool OnMouseWheel(float x, float y, float delta);
    bool OnMouseWheel(float delta);
    void OnMouseLeave();
    void DiscardDeviceResources() noexcept;

private:
    static constexpr int kSubTabCount = 2;
    static constexpr int kAspectCount = 5;
    static constexpr int kScalingCount = 3;
    static constexpr int kSliderCount = 4;
    static constexpr int kPresetCount = 4;

    enum class HitKind : int {
        None = 0,
        SubTab,
        RefreshBtn,
        MonitorPill,
        AspectPill,
        ResItem,
        ResScrollThumb,
        ResScrollTrack,
        HzPill,
        ScalingBtn,
        RestoreNativeBtn,
        ApplyModeBtn,
        ColorSlider,
        ResetColorBtn,
        SaveColorBtn,
        PresetCard,
        ModalBackdrop,
        ModalKeepBtn,
        ModalRevertBtn
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int index = -1;

        bool operator==(const HitResult& o) const noexcept {
            return kind == o.kind && index == o.index;
        }
        bool operator!=(const HitResult& o) const noexcept { return !(*this == o); }
    };

    struct LayoutMetrics {
        D2D1_RECT_F fullScrimRect{};

        // Unified Header (Title + 2 sub-tab pills + monitor chip/switchers + Làm mới)
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F titleRect{};
        std::array<D2D1_RECT_F, kSubTabCount> subTabRects{};
        D2D1_RECT_F monitorChipRect{};
        std::vector<D2D1_RECT_F> monitorPillRects;
        D2D1_RECT_F refreshBtnRect{};

        // Sub-Tab 0: VOLT Studio Display (Reversed 2-Column)
        // LEFT COLUMN: VOLT Viewport Monitor
        D2D1_RECT_F previewCardRect{};
        D2D1_RECT_F previewCanvasRect{};
        D2D1_RECT_F compareStripRect{};
        D2D1_RECT_F modeHintRect{};
        D2D1_RECT_F actionBarRect{};
        D2D1_RECT_F restoreNativeBtnRect{};
        D2D1_RECT_F applyModeBtnRect{};

        // RIGHT COLUMN: 01 Resolution, 02 Refresh Rate, 03 GPU Scaling
        D2D1_RECT_F resCardRect{};
        std::array<D2D1_RECT_F, kAspectCount> aspectPillRects{};
        D2D1_RECT_F resGridViewport{};
        D2D1_RECT_F resScrollTrack{};
        D2D1_RECT_F resScrollThumb{};
        float resCellW = 0.0f;
        float resCellH = 0.0f;
        float resCellGapX = 8.0f;
        float resCellGapY = 6.0f;
        float resContentH = 0.0f;
        float resMaxScroll = 0.0f;

        D2D1_RECT_F hzCardRect{};
        std::vector<D2D1_RECT_F> hzPillRects;
        bool hzTwoRows = false;
        float hzRowH = 34.0f;

        D2D1_RECT_F scalingCardRect{};
        std::array<D2D1_RECT_F, kScalingCount> scalingBtnRects{};
        D2D1_RECT_F scalingDescRect{};
        D2D1_RECT_F quickResNoteRect{};

        // Sub-Tab 1: Màu sắc & Gamma (Top 4-Preset Row + Bottom 52/48 Split)
        D2D1_RECT_F presetStripRect{};
        D2D1_RECT_F colorLeftCardRect{};
        std::array<D2D1_RECT_F, kSliderCount> sliderRowRects{};
        std::array<D2D1_RECT_F, kSliderCount> sliderTrackRects{};
        D2D1_RECT_F colorPreviewPanelRect{};
        D2D1_RECT_F resetColorBtnRect{};
        D2D1_RECT_F saveColorBtnRect{};

        D2D1_RECT_F colorRightCardRect{};
        std::array<D2D1_RECT_F, kPresetCount> presetCardRects{};
        D2D1_RECT_F safetyNoteRect{};

        // Rollback Modal Overlay
        D2D1_RECT_F modalCardRect{};
        D2D1_RECT_F modalProgressRect{};
        D2D1_RECT_F modalRevertBtnRect{};
        D2D1_RECT_F modalKeepBtnRect{};
    };

    struct HzCandidate {
        uint32_t hz = 60U;
        bool hwSupported = false;
    };

    const DisplayMonitorInfo* ActiveMonitor() const noexcept;
    const DisplayResolutionGroup* SelectedResGroup() const noexcept;
    const std::vector<HzCandidate>& GetCachedCandidateHzList(const DisplayResolutionGroup* grp) const;
    std::wstring ActiveDeviceName() const;
    bool HasPendingModeChange() const noexcept;
    bool HasNonDefaultColor() const noexcept;

    void SyncSelectionFromActiveMonitor();
    void RebuildFilteredResolutions();
    D2D1_RECT_F ResolveActiveBounds() const noexcept;
    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const;
    D2D1_RECT_F ComputeResItemRect(const LayoutMetrics& m, size_t filteredPos) const noexcept;
    HitResult HitTest(float x, float y, const LayoutMetrics& m) const noexcept;

    float SliderValueToNorm(int sliderIdx) const noexcept;
    void UpdateSliderFromMouseX(int sliderIdx, float mouseX, const D2D1_RECT_F& trackRect);
    void MaybeDispatchColorPreview(bool force);
    void DetectMatchingPreset() noexcept;

    void RenderInternal(ID2D1RenderTarget* rt,
                        IDWriteFactory* dwFactory,
                        ID2D1Factory* factory,
                        float contentAlpha,
                        const D2D1_RECT_F& bounds);

    void EnsureResources(ID2D1RenderTarget* rt, IDWriteFactory* dw, ID2D1Factory* factory) noexcept;
    void ReleaseDeviceResources() noexcept;
    void ReleaseIndependentResources() noexcept;

    // Aero-Tech Drawing Helpers (100% Theme:: tokens, ZERO PushLayer)
    void FillRR(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float rad, const D2D1_COLOR_F& col, float alpha) const noexcept;
    void DrawRR(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float rad, const D2D1_COLOR_F& col, float alpha, float strokeW = 1.0f) const noexcept;
    void DrawCard(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float rad, float alpha, bool highlighted = false) const noexcept;
    void DrawTechBrackets(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, bool active, float alpha) const noexcept;
    void DrawActiveVerticalBar(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float alpha) const noexcept;
    void DrawModuleHeader(ID2D1RenderTarget* rt,
                          float x,
                          float y,
                          float maxRight,
                          std::wstring_view numStr,
                          std::wstring_view titleStr,
                          float alpha) const noexcept;
    void DrawPrimaryBtn(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, std::wstring_view text, bool hovered, bool pressed, bool disabled, float alpha) const noexcept;
    void DrawSecondaryBtn(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, std::wstring_view text, bool hovered, bool pressed, bool disabled, float alpha) const noexcept;
    void DrawTextStr(ID2D1RenderTarget* rt,
                     std::wstring_view text,
                     IDWriteTextFormat* fmt,
                     const D2D1_RECT_F& rect,
                     const D2D1_COLOR_F& col,
                     float alpha,
                     DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
                     DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                     bool wordWrap = false) const noexcept;

    void DrawMonitorIcon(ID2D1RenderTarget* rt, float cx, float cy, float size, const D2D1_COLOR_F& col, float alpha) const noexcept;
    void DrawRefreshIcon(ID2D1RenderTarget* rt, float cx, float cy, float size, const D2D1_COLOR_F& col, float alpha) const noexcept;
    void DrawSlidersIcon(ID2D1RenderTarget* rt, float cx, float cy, float size, const D2D1_COLOR_F& col, float alpha) const noexcept;
    void DrawShieldCheckIcon(ID2D1RenderTarget* rt, float cx, float cy, float size, const D2D1_COLOR_F& col, float alpha) const noexcept;
    void DrawRightArrowIcon(ID2D1RenderTarget* rt, float cx, float cy, float size, const D2D1_COLOR_F& col, float alpha) const noexcept;

    void RenderUnifiedHeader(ID2D1RenderTarget* rt, const LayoutMetrics& m, float alpha) const;
    void RenderResolutionTab(ID2D1RenderTarget* rt, const LayoutMetrics& m, float alpha) const;
    void RenderViewportMonitorCard(ID2D1RenderTarget* rt, const LayoutMetrics& m, float alpha) const;
    void RenderBlueprintPreviewCanvas(ID2D1RenderTarget* rt, const LayoutMetrics& m, float alpha) const;
    void RenderColorTab(ID2D1RenderTarget* rt, const LayoutMetrics& m, float alpha) const;
    void RenderColorToneAndLutPreview(ID2D1RenderTarget* rt, const D2D1_RECT_F& panelRect, float alpha) const;
    void RenderRollbackModal(ID2D1RenderTarget* rt, const LayoutMetrics& m, float alpha) const;

    // Data & State
    DisplayViewCallbacks callbacks_{};
    std::vector<DisplayMonitorInfo> monitors_;
    int selectedMonitorIdx_ = 0;
    int subTab_ = 0; // 0 = Hiển thị & Tần số, 1 = Màu sắc & Gamma

    AspectFilter aspectFilter_ = AspectFilter::All;
    std::vector<size_t> filteredResIndices_;
    uint32_t selectedW_ = 0;
    uint32_t selectedH_ = 0;
    uint32_t selectedHz_ = 60;
    DisplayScalingMode selectedScaling_ = DisplayScalingMode::NoScaling;
    mutable std::vector<HzCandidate> cachedHzCandidates_;
    mutable int cachedHzMonIdx_ = -1;
    mutable uint32_t cachedHzW_ = 0;
    mutable uint32_t cachedHzH_ = 0;
    mutable bool cachedHzDirty_ = true;

    SmoothScrollController resScroll_;
    bool draggingResScrollbar_ = false;
    float resScrollDragOffsetY_ = 0.0f;

    DisplayColorSettings colorSettings_{};
    int draggingSliderIdx_ = -1;
    ULONGLONG lastPreviewTickMs_ = 0;
    DisplayColorSettings lastPreviewSent_{};
    bool hasLastPreviewSent_ = false;

    bool busy_ = false;
    std::wstring busyMessage_;

    bool rollbackModalOpen_ = false;
    int rollbackSecondsLeft_ = 15;
    std::wstring rollbackTargetDesc_;

    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;
    float lastMouseX_ = -1.0f;
    float lastMouseY_ = -1.0f;
    HitResult hover_{};
    HitResult pressed_{};

    // Cached device-dependent D2D resources (released on DiscardDeviceResources / RT switch)
    ID2D1RenderTarget* cachedRt_ = nullptr;
    ID2D1SolidColorBrush* brSolid_ = nullptr;
    ID2D1LinearGradientBrush* brCardBg_ = nullptr;
    ID2D1LinearGradientBrush* brCardActiveBg_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryBtn_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryBtnHover_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryBtnPressed_ = nullptr;

    // Cached device-independent D2D / DWrite resources
    ID2D1Factory* cachedFactory_ = nullptr;
    ID2D1StrokeStyle* strokeRound_ = nullptr;
    ID2D1StrokeStyle* strokeDash_ = nullptr;

    IDWriteFactory* cachedDw_ = nullptr;
    IDWriteTextFormat* fmtPageTitle_ = nullptr;
    IDWriteTextFormat* fmtSubTab_ = nullptr;
    IDWriteTextFormat* fmtModuleNum_ = nullptr;
    IDWriteTextFormat* fmtCardTitle_ = nullptr;
    IDWriteTextFormat* fmtBody_ = nullptr;
    IDWriteTextFormat* fmtBodySemi_ = nullptr;
    IDWriteTextFormat* fmtSmall_ = nullptr;
    IDWriteTextFormat* fmtSmallSemi_ = nullptr;
    IDWriteTextFormat* fmtBadge_ = nullptr;
    IDWriteTextFormat* fmtMetric_ = nullptr;
    IDWriteTextFormat* fmtHzBig_ = nullptr;
    IDWriteTextFormat* fmtModalTitle_ = nullptr;
    IDWriteInlineObject* ellipsisTrim_ = nullptr;
};

} // namespace volt
