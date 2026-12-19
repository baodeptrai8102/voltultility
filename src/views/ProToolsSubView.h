#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/ProToolsEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

struct ProToolsSubViewCallbacks {
    std::function<void(bool enable)> onToggleTimer05Ms;
    std::function<void(bool enable, uint32_t freeMb, uint32_t standbyMb)> onToggleAutoStandby;
    std::function<void()> onPurgeStandbyNow;
    std::function<void()> onRefreshApps;
    std::function<void(DWORD pid, DWORD_PTR mask, const std::wstring& exeName)> onPinAppAffinity;
    std::function<void(const std::wstring& fullPath, bool enable, const std::wstring& exeName)> onToggleAppGpuHighPerf;
    std::function<void()> onRunSsdReTrim;
    std::function<void()> onApplyMaxRefreshRate;
    std::function<void()> onScanOrphanDrivers;
    std::function<void(const std::wstring& publishedName)> onDeleteOrphanDriver;
    std::function<void()> onRebootToBiosUefi;
    std::function<void(const ExternalToolInfo& tool)> onOpenExternalTool;
    std::function<void(int subTab)> onSubTabChanged;
};

class ProToolsSubView {
public:
    ProToolsSubView();
    ~ProToolsSubView();

    void SetCallbacks(ProToolsSubViewCallbacks cb);
    void SetHardwareInfo(const HardwareSnapshot& hw,
                         const RamChannelDetail& ram,
                         const RefreshSummary& refresh);
    void SetCoreUsage(const CoreUsageSnapshot& cores);
    void SetLiveStates(bool timer05MsActive,
                       double currentTimerMs,
                       bool autoStandbyActive,
                       uint64_t purgeCount,
                       uint64_t lastFreedMb);
    void SetRunningApps(std::vector<RunningAppTarget> apps);
    void SetOrphanDrivers(std::vector<OrphanDriverEntry> drivers, bool scannedOnce);
    void SetExternalTools(std::vector<ExternalToolInfo> tools);
    void SetBusy(bool busy, const std::wstring& statusText = L"");

    void SetActiveSubTab(int subTab);
    int GetActiveSubTab() const noexcept;
    bool IsPerCoreMonitorVisible() const noexcept;
    bool IsModalOpen() const noexcept;

    void Render(const UiResources& ui, const D2D1_RECT_F& contentBounds);
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds);
    bool OnKeyDown(WPARAM vk);
    void OnDeactivate();
    void OnDiscardDeviceResources() noexcept;
    bool WantsHandCursor() const noexcept;
    UiCursor GetDesiredCursor() const noexcept;
    bool UpdateAnimation(float dtSeconds);
    bool NeedsAnimation() const noexcept;

private:
    static constexpr int kSubTabCount = 3;
    static constexpr size_t kMaxDisplayedApps = 10u;
    static constexpr uint32_t kDefaultStandbyFreeThresholdMb = 1024u;
    static constexpr uint32_t kDefaultStandbyListThresholdMb = 1024u;

    enum class ActiveModal {
        None = 0,
        ConfirmBiosReboot,
        ConfirmDeleteDriver
    };

    enum class HitKind {
        None = 0,
        SubTab,
        BtnToggleTimer05Ms,
        BtnToggleAutoStandby,
        BtnPurgeStandbyNow,
        BtnRunSsdReTrim,
        BtnApplyMaxRefresh,
        BtnRefreshApps,
        AppExcludeCore0,
        AppResetAllCores,
        AppToggleGpuHigh,
        BtnScanOrphanDrivers,
        BtnDeleteOrphanDriver,
        BtnRebootBiosUefi,
        BtnOpenExternalTool,
        ScrollbarThumb,
        ScrollbarTrack,
        ModalBackdrop,
        ModalCancel,
        ModalConfirm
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

    struct AppRowRects {
        D2D1_RECT_F row{};
        D2D1_RECT_F btnExcludeCore0{};
        D2D1_RECT_F btnAllCores{};
        D2D1_RECT_F btnGpuHigh{};
    };

    struct DriverRowRects {
        D2D1_RECT_F row{};
        D2D1_RECT_F btnDelete{};
    };

    struct ToolCardRects {
        D2D1_RECT_F card{};
        D2D1_RECT_F btnAction{};
    };

    struct LayoutMetrics {
        // Fixed Header + Sub-Tab Bar
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F tabBarRect{};
        std::array<D2D1_RECT_F, kSubTabCount> subTabRects{};

        // Scrollable Viewport & Scrollbar
        D2D1_RECT_F scrollViewport{};
        D2D1_RECT_F scrollTrack{};
        D2D1_RECT_F scrollThumb{};
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;

        // Sub-Tab 0: Công cụ hiệu năng
        std::array<D2D1_RECT_F, 4> topCards{};
        D2D1_RECT_F btnTimerToggle{};
        D2D1_RECT_F btnAutoStandbyToggle{};
        D2D1_RECT_F btnPurgeStandbyNow{};
        D2D1_RECT_F btnRunSsdReTrim{};
        D2D1_RECT_F btnApplyMaxRefresh{};
        D2D1_RECT_F perCoreCard{};
        D2D1_RECT_F appsCard{};
        D2D1_RECT_F btnRefreshApps{};
        std::vector<AppRowRects> appRows;

        // Sub-Tab 1: Dọn Driver thừa
        D2D1_RECT_F driverHeaderCard{};
        D2D1_RECT_F btnScanOrphanDrivers{};
        D2D1_RECT_F driverListCard{};
        std::vector<DriverRowRects> driverRows;

        // Sub-Tab 2: BIOS, Công cụ ngoài & Game
        D2D1_RECT_F biosCard{};
        D2D1_RECT_F btnRebootBiosUefi{};
        D2D1_RECT_F gameCard{};
        D2D1_RECT_F toolsCard{};
        std::vector<ToolCardRects> toolCards;

        // Centered Modal geometry
        D2D1_RECT_F modalRect{};
        D2D1_RECT_F modalCancelRect{};
        D2D1_RECT_F modalConfirmRect{};
    };

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& contentBounds) const;
    HitResult HitTest(float x, float y, const LayoutMetrics& m) const noexcept;
    DWORD_PTR ComputeAllCoresMask() const noexcept;
    DWORD_PTR ComputeExcludeCore0Mask() const noexcept;

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void ReleaseCachedResources() noexcept;

    void RenderHeaderAndTabs(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderElevatedCard(const UiResources& ui, const D2D1_RECT_F& rect, float radius) const noexcept;
    void RenderSubTabLiveTools(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderSubTabOrphanDrivers(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderSubTabBiosAndTools(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderActiveModal(const UiResources& ui, const D2D1_RECT_F& contentBounds, const LayoutMetrics& m) const;

    void ConfirmActiveModalAction();

    ProToolsSubViewCallbacks callbacks_{};

    HardwareSnapshot hw_{};
    RamChannelDetail ram_{};
    RefreshSummary refresh_{};
    CoreUsageSnapshot coreUsage_{};

    bool timer05MsActive_ = false;
    double currentTimerMs_ = 15.625;
    bool autoStandbyActive_ = false;
    uint64_t autoPurgeCount_ = 0;
    uint64_t lastPurgeFreedMb_ = 0;

    std::vector<RunningAppTarget> runningApps_;
    std::vector<OrphanDriverEntry> orphanDrivers_;
    bool orphanScannedOnce_ = false;
    std::vector<ExternalToolInfo> externalTools_;

    bool busy_ = false;
    std::wstring busyStatusText_;

    int activeSubTab_ = 0;
    float tabUnderlineLeft_ = 0.0f;
    float tabUnderlineWidth_ = 0.0f;
    bool tabUnderlineInit_ = false;
    bool tabUnderlineAnimating_ = false;

    ActiveModal activeModal_ = ActiveModal::None;
    OrphanDriverEntry pendingDeleteDriver_{};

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
    mutable ID2D1LinearGradientBrush* brCardBg_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtnHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryCyan_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryCyanHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brBottomFade_ = nullptr;

    mutable IDWriteTextFormat* fontTitle20Bold_ = nullptr;
    mutable IDWriteTextFormat* fontModalTitle16Bold_ = nullptr;
    mutable IDWriteTextFormat* fontSection14Bold_ = nullptr;
    mutable IDWriteTextFormat* fontCardTitle13Semi_ = nullptr;
    mutable IDWriteTextFormat* fontBtn12Semi_ = nullptr;
    mutable IDWriteTextFormat* fontDesc115_ = nullptr;
    mutable IDWriteTextFormat* fontBadge11Bold_ = nullptr;
    mutable IDWriteTextFormat* fontMono11Semi_ = nullptr;
};

} // namespace volt
