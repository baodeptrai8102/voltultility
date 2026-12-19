#pragma once

#include "engine/HardwareInventoryEngine.h"
#include "engine/HealthCheckEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

namespace volt {

struct InventorySubViewCallbacks {
    std::function<void()> onRescanInventory;
    std::function<void()> onCopySpecs;
    std::function<void()> onExportReport;
    std::function<void()> onOpenReportsFolder;
    std::function<void(bool leftChannel)> onPlaySpeaker;
    std::function<void()> onStopSpeaker;
    std::function<void()> onRunDiskSpeed;
    std::function<void()> onCancelDiskSpeed;
    std::function<void()> onRunThermalLoad;
    std::function<void()> onStopThermalLoad;
};

// Wave 53 Part C/D: "Linh kiện" — Clean Light Typography Spec-Sheet + C4 Opt-in Quick Tests:
// - NOT a card grid: structured 2-column key-value spec groups with hairline dividers
// - Automatically hides Battery group on desktop PCs (respects group.visible)
// - Built-in C4 Quick Tests: Dead-pixel fullscreen overlay, Interactive Keyboard map,
//   L/R Speaker test, 2-step inline 256MB Disk Speed test, AC+Temp-gated Thermal Load test
// - ZERO PushLayer, ZERO lightning icons, ZERO hardcoded hex, 0.0% CPU idle when settled.
class InventorySubView final : public ViewBase {
public:
    InventorySubView();
    ~InventorySubView() override;

    InventorySubView(const InventorySubView&) = delete;
    InventorySubView& operator=(const InventorySubView&) = delete;

    void SetCallbacks(InventorySubViewCallbacks cb);
    void SetReport(const HardwareInventoryReport& report);
    void SetBusy(bool scanning,
                 int step = 0,
                 int total = 0,
                 const std::wstring& label = L"");
    void SetShowNewBadge(bool show) noexcept;
    void SetSpeakerTesting(bool active, bool isLeft) noexcept;
    void SetDiskSpeedState(bool running, int progressPct, const DiskSpeedResult& result);
    void SetThermalCapabilities(bool canRun, const std::wstring& reasonVi);
    void SetThermalState(bool running, const ThermalTestSample& sample);

    // Dead-pixel full-bounds/fullscreen overlay helpers
    bool IsFullscreenOverlayActive() const noexcept { return deadPixelActive_; }
    void CloseFullscreenOverlay() noexcept;
    void RenderFullscreenOverlay(const UiResources& ui, const D2D1_RECT_F& fullBounds) const;

    const HardwareInventoryReport& GetReport() const noexcept { return report_; }

    void Render(const UiResources& ui, const D2D1_RECT_F& bounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseWheel(float delta, const D2D1_RECT_F& bounds) override;
    bool OnKeyDown(WPARAM vk) override;
    bool OnKeyUp(WPARAM vk) override;
    void OnDeactivate() override;
    void OnDiscardDeviceResources() noexcept override;
    bool WantsHandCursor() const noexcept override;
    UiCursor GetDesiredCursor() const noexcept override;
    bool UpdateAnimation(float dtSeconds) override;
    bool NeedsAnimation() const noexcept override;

private:
    enum class HitKind : int {
        None = 0,
        BtnRescan,
        BtnCopySpecs,
        BtnExportReport,
        BtnOpenReportsFolder,
        ScrollbarThumb,
        ScrollbarTrack,
        BtnTestScreen,
        BtnToggleKeyboardTest,
        BtnResetKeyboardTest,
        BtnSpeakerLeft,
        BtnSpeakerRight,
        BtnSpeakerStop,
        BtnDiskSpeedArm,
        BtnDiskSpeedConfirm,
        BtnDiskSpeedCancel,
        BtnThermalRun,
        BtnThermalStop,
        DeadPixelCanvas,
    };

    struct HitTarget {
        HitKind kind = HitKind::None;
        int index = -1;
        bool operator==(const HitTarget& o) const noexcept { return kind == o.kind && index == o.index; }
        bool operator!=(const HitTarget& o) const noexcept { return !(*this == o); }
    };

    struct SpecRowLayout {
        D2D1_RECT_F rect{};
        size_t groupIndex = 0;
        size_t rowIndex = 0;
        bool hasNote = false;
    };

    struct SpecGroupLayout {
        D2D1_RECT_F headerRect{};
        size_t groupIndex = 0;
        size_t firstRowLayout = 0;
        size_t rowCount = 0;
    };

    struct LayoutMetrics {
        // Top Header Strip (~54px)
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F titleRect{};
        D2D1_RECT_F btnRescanRect{};
        D2D1_RECT_F btnCopyRect{};
        D2D1_RECT_F btnExportRect{};
        D2D1_RECT_F btnOpenFolderRect{};

        // Main Scrollable Spec-Sheet Frame
        D2D1_RECT_F sheetFrameRect{};
        D2D1_RECT_F sheetViewportRect{};
        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;

        std::vector<SpecGroupLayout> groupLayouts;
        std::vector<SpecRowLayout> rowLayouts;

        // C4 Quick Tests Panel (bottom of scrollable area)
        D2D1_RECT_F quickTestsHeaderRect{};
        D2D1_RECT_F screenRowRect{};
        D2D1_RECT_F btnTestScreenRect{};

        D2D1_RECT_F keyboardRowRect{};
        D2D1_RECT_F btnToggleKeyboardRect{};
        D2D1_RECT_F btnResetKeyboardRect{};
        D2D1_RECT_F keyboardGridRect{};

        D2D1_RECT_F speakerRowRect{};
        D2D1_RECT_F btnSpeakerLeftRect{};
        D2D1_RECT_F btnSpeakerRightRect{};
        D2D1_RECT_F btnSpeakerStopRect{};

        D2D1_RECT_F diskRowRect{};
        D2D1_RECT_F btnDiskPrimaryRect{};
        D2D1_RECT_F btnDiskSecondaryRect{};

        bool showThermalRow = false;
        D2D1_RECT_F thermalRowRect{};
        D2D1_RECT_F btnThermalActionRect{};
    };

    void EnsureIndependentResources(const UiResources& ui) noexcept;
    void EnsureDeviceResources(const UiResources& ui) noexcept;
    void ReleaseIndependentResources() noexcept;
    void ReleaseDeviceResources() noexcept;

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const;
    HitTarget HitTest(float x, float y, const LayoutMetrics& m) const;

    void RenderTopHeader(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderSpecSheetAndTests(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderKeyboardGrid(const UiResources& ui, const D2D1_RECT_F& gridRect) const;

    void DrawTextNoSnap(const UiResources& ui,
                        std::wstring_view text,
                        IDWriteTextFormat* fmt,
                        const D2D1_RECT_F& rect,
                        const D2D1_COLOR_F& color,
                        DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
                        DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                        bool wordWrap = false) const noexcept;

    InventorySubViewCallbacks callbacks_{};
    HardwareInventoryReport report_{};
    bool scanning_ = false;
    int scanStep_ = 0;
    int scanTotal_ = 0;
    std::wstring scanLabel_;
    bool showNewBadge_ = false;

    // C4 Quick Tests state
    bool deadPixelActive_ = false;
    int deadPixelStep_ = 0; // 0=White, 1=Black, 2=Red, 3=Green, 4=Blue

    bool keyboardTestOpen_ = false;
    std::unordered_set<uint32_t> testedVks_;
    std::unordered_set<uint32_t> heldVks_;

    bool speakerTesting_ = false;
    bool speakerIsLeft_ = true;

    bool diskSpeedArmed_ = false;
    bool diskSpeedRunning_ = false;
    int diskSpeedProgressPct_ = 0;
    DiskSpeedResult diskSpeedResult_{};

    bool canRunThermal_ = false;
    std::wstring thermalBlockedReason_;
    bool thermalRunning_ = false;
    ThermalTestSample thermalSample_{};

    SmoothScrollController scroll_{};
    bool draggingScrollbar_ = false;
    float dragGrabOffsetY_ = 0.0f;

    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;
    HitTarget hover_{};
    HitTarget pressed_{};

    // Cached device-independent D2D / DWrite resources
    IDWriteFactory* cachedDw_ = nullptr;
    IDWriteTextFormat* fmtTitle_ = nullptr;
    IDWriteTextFormat* fmtGroup_ = nullptr;
    IDWriteTextFormat* fmtBody_ = nullptr;
    IDWriteTextFormat* fmtSmall_ = nullptr;
    IDWriteTextFormat* fmtSmallBold_ = nullptr;
    IDWriteTextFormat* fmtKeyCap_ = nullptr;

    // Cached device-dependent brushes
    ID2D1HwndRenderTarget* cachedRt_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryBtn_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryBtnHover_ = nullptr;
};

} // namespace volt
