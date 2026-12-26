#pragma once

#include <array>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/HardwareProfileDetector.h"
#include "core/OemVendorDetector.h"
#include "engine/DnsOptimizer.h"
#include "engine/IconBitmapCache.h"
#include "engine/TweakTypes.h"
#include "ui/SmoothScrollController.h"
#include "views/AppManagerSubView.h"
#include "views/AppOptimizerSubView.h"
#include "views/CleanerSubView.h"
#include "views/DriverBackupSubView.h"
#include "views/DuplicateFinderSubView.h"
#include "views/KeyRemapSubView.h"
#include "views/GameConfigSubView.h"
#include "views/HealthCheckSubView.h"
#include "views/HyperCoreSubView.h"
#include "views/InventorySubView.h"
#include "views/PowerSubView.h"
#include "views/ProToolsSubView.h"
#include "views/ShutdownSubView.h"
#include "views/SpeedTestSubView.h"
#include "views/StartupSubView.h"
#include "views/ViewBase.h"

namespace volt {

class TweaksView final : public ViewBase {
public:
    static constexpr int kSidebarCount                = 20;
    static constexpr int kSidebarHyperCoreIndex       = 0;
    static constexpr int kSidebarOverviewIndex        = 1;
    static constexpr int kSidebarHardwareIndex        = 2;
    static constexpr int kSidebarNetworkIndex         = 3;
    static constexpr int kSidebarDnsIndex             = 4;
    static constexpr int kSidebarSpeedTestIndex       = 5;
    static constexpr int kSidebarAdvancedIndex        = 6;
    static constexpr int kSidebarCleanerIndex         = 7;
    static constexpr int kSidebarDuplicateFinderIndex = 8;
    static constexpr int kSidebarAppsIndex            = 9;
    static constexpr int kSidebarStartupIndex         = 10;
    static constexpr int kSidebarPowerIndex           = 11;
    static constexpr int kSidebarShutdownIndex        = 12;
    static constexpr int kSidebarDriverBackupIndex    = 13;
    static constexpr int kSidebarKeyRemapIndex        = 14;
    static constexpr int kSidebarProToolsIndex        = 15;
    static constexpr int kSidebarGameConfigIndex      = 16;
    static constexpr int kSidebarHealthIndex          = 17;
    static constexpr int kSidebarInventoryIndex       = 18;
    static constexpr int kSidebarAppOptimizerIndex    = 19;

    TweaksView();
    ~TweaksView() override;

    void SetData(std::vector<TweakViewItem> items,
                 const std::wstring& adaptiveSummary,
                 int activeCount,
                 int totalCount,
                 std::array<int, 4> groupActive,
                 std::array<int, 4> groupTotal);
    void SetPendingTweaks(const std::unordered_set<std::string>& pendingIds,
                          bool bulkBusy,
                          const std::wstring& bulkStatusText = L"");
    void SetBusy(bool busy, const std::wstring& statusText = L"");

    void SetOnToggleTweak(std::function<void(const std::string& id, bool targetEnable)> cb);
    void SetOnToggleTweakWithVss(
        std::function<void(const std::string& id, bool targetEnable, bool createQuickVss)> cb);
    void SetOnApplySafeProfile(std::function<void()> cb);
    void SetOnRevertGroup(std::function<void(TweakMainGroup group)> cb);

    // Phase 24/27 Integrated Tối ưu DNS Panel API
    void SetDnsState(const ActiveNetAdapterInfo& adapter, std::vector<DnsServerEntry> providers);
    void SetDnsBusy(bool benchmarking, const std::string& applyingId = "");
    void SetOnDnsBenchmark(std::function<void()> cb);
    void SetOnDnsApply(std::function<void(const DnsServerEntry&)> cb);
    void SetOnDnsResetDhcp(std::function<void()> cb);
    void SetOnDnsSectionOpened(std::function<void()> cb);
    void SetOnDnsAddCustom(
        std::function<void(const std::wstring& name,
                           const std::wstring& primaryIp,
                           const std::wstring& secondaryIp,
                           bool applyNow)> cb);
    void SetOnDnsRemoveCustom(std::function<void(const std::string& id)> cb);

    // Phase 26 Risky Tweak Restore Point Reminder Hook
    void SetWarnRestorePointBeforeRisky(bool enable) noexcept;

    // Phase 36/37 Hardware-Aware Network Lock & DeepSystemKernelEngine Forwarding API
    void SetHardwareProfileBadge(const std::wstring& badge, bool netLocked);
    void SetHardwareProfile(const HardwareProfile& profile);
    void SetOnLockedTweakClicked(std::function<void(const std::wstring& reason)> cb);
    void SetDeepKernelStatus(const DeepKernelStatus& status);
    void SetDeepKernelBusy(bool busy, const std::wstring& statusText = L"");
    void SetHyperCoreCallbacks(HyperCoreSubViewCallbacks cb);
    void SetProToolsCallbacks(ProToolsSubViewCallbacks cb);
    void SetGameConfigCallbacks(GameConfigSubViewCallbacks cb);
    void SetHealthCheckCallbacks(HealthCheckSubViewCallbacks cb);
    void SetInventoryCallbacks(InventorySubViewCallbacks cb);
    void SetShutdownCallbacks(ShutdownSubViewCallbacks cb);
    void SetShutdownScheduleActive(bool active) noexcept;
    void SetRamChannelBadge(const std::wstring& badge);
    void SetProcessBreakdown(const ProcessBreakdownSnapshot& snap);
    void SetOnRefreshProcessBreakdown(std::function<void()> cb);
    void SetOnRestartWifiAdapter(std::function<void()> cb);
    bool IsServicesSubTabActive() const noexcept;

    // Wave 53 Part A SafetyNet (Expert Mode filter, Affects chips, Corporate & Legacy Risky notices)
    void SetExpertMode(bool enabled) noexcept;
    void SetCorporateManagedBanner(bool managed) noexcept;
    void SetLegacyRiskyNotice(int count) noexcept;
    void SetOnReviewLegacyRisky(std::function<void()> cb);

    // Wave 53 Part B "Mới" Badges & Non-Blocking What's New Banner
    void SetNewBadgeState(std::unordered_set<std::string> newIds,
                          bool showWhatsNewBanner,
                          int totalNewCount,
                          const std::wstring& bannerTitle,
                          const std::wstring& bannerDetail);
    void SetOnMarkItemSeen(std::function<void(const std::string&)> cb);
    void SetOnMarkAllNewSeen(std::function<void()> cb);
    void SetOnDismissWhatsNewBanner(std::function<void()> cb);

    // Phase 27/49 Unified 12-Section Sidebar & Hosted SubViews API
    void SelectSidebarSection(int sidebarIdx);
    int GetActiveSidebarIndex() const noexcept { return activeSidebarIdx_; }
    float GetScrollSnappedY(float dpiScale) const noexcept { return scroll_.SnappedY(dpiScale); }
    void SetOnSectionChanged(std::function<void(int sidebarIdx)> cb);
    bool IsModalOrPopupOpen() const noexcept;

    HyperCoreSubView& HyperCoreView() noexcept { return hyperCoreSubView_; }
    SpeedTestSubView& SpeedTestView() noexcept { return speedTestSubView_; }
    CleanerSubView& CleanerView() noexcept { return cleanerSubView_; }
    DuplicateFinderSubView& DuplicateFinderView() noexcept { return duplicateFinderSubView_; }
    DriverBackupSubView& DriverBackupView() noexcept { return driverBackupSubView_; }
    KeyRemapSubView& KeyRemapView() noexcept { return keyRemapSubView_; }
    AppManagerSubView& AppManagerView() noexcept { return appManagerSubView_; }
    StartupSubView& StartupView() noexcept { return startupSubView_; }
    PowerSubView& PowerView() noexcept { return powerSubView_; }
    ShutdownSubView& ShutdownView() noexcept { return shutdownSubView_; }
    ProToolsSubView& ProToolsView() noexcept { return proToolsSubView_; }
    GameConfigSubView& GameConfigView() noexcept { return gameConfigSubView_; }
    HealthCheckSubView& HealthCheckView() noexcept { return healthCheckSubView_; }
    InventorySubView& InventoryView() noexcept { return inventorySubView_; }
    AppOptimizerSubView& AppOptimizerView() noexcept { return appOptimizerSubView_; }
    bool IsInventoryFullscreenOverlayActive() const noexcept;
    void CloseInventoryFullscreenOverlay() noexcept;
    void RenderInventoryFullscreenOverlay(const UiResources& ui, const D2D1_RECT_F& fullBounds) const;
    IconBitmapCache& IconCache() noexcept { return iconCache_; }
    void ClearIconBitmaps() noexcept;

    void Render(const UiResources& ui, const D2D1_RECT_F& bounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseWheel(float delta, const D2D1_RECT_F& bounds) override;
    bool OnChar(wchar_t ch) override;
    bool OnKeyDown(WPARAM vk) override;
    bool OnKeyUp(WPARAM vk) override;
    void OnDeactivate() override;
    void OnDiscardDeviceResources() noexcept override;
    bool WantsHandCursor() const noexcept override;
    UiCursor GetDesiredCursor() const noexcept override;
    bool HasOpenDropdown() const noexcept override;
    bool CloseOpenDropdown() noexcept override;
    bool HasFocusedSearch() const noexcept override;
    bool BlurFocusedSearch() noexcept override;
    bool UpdateAnimation(float dtSeconds) override;
    bool NeedsAnimation() const noexcept override;

private:
    static constexpr int kGroupCount = 4;
    static constexpr int kMaxSubTabs = 5;
    static constexpr int kSidebarGroupCount = 5;

    enum class HitKind : int {
        None = 0,
        SidebarGroupHeader,
        SidebarGroup,
        SearchBox,
        SearchClear,
        RevertGroupBtn,
        SubTab,
        ProcRefreshBtn,
        SafetyNoticeActionBtn,
        SafetyNoticeDismissBtn,
        BannerViewNewBtn,
        BannerDismissBtn,
        NewOnlyFilterBtn,
        MarkAllNewSeenBtn,
        WifiApplyNowBtn,
        OpenWinSecBtn,
        CardBody,
        CardRiskPill,
        CardToggle,
        CardLocked,
        DnsAddCustomBtn,
        DnsResetDhcpBtn,
        DnsBenchmarkBtn,
        DnsRowApplyBtn,
        DnsRowDeleteBtn,
        DnsRow,
        ScrollbarThumb,
        ScrollbarTrack,
        ModalCancel,
        ModalConfirm,
        ModalVssCheckbox,
        ModalBackdrop,
        CustomDnsField,
        CustomDnsCancel,
        CustomDnsSaveOnly,
        CustomDnsSaveApply,
        CustomDnsBackdrop
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int index = -1;
    };

    struct ToggleAnimState {
        float pos = 0.0f;
        float startPos = 0.0f;
        float targetPos = 0.0f;
        float elapsed = 0.0f;
        bool animating = false;
    };

    struct CardTextLayoutEntry {
        IDWriteTextLayout* titleLayout = nullptr;
        IDWriteTextLayout* descLayout = nullptr;
        float titleMaxW = 0.0f;
        float descMaxW = 0.0f;
        float newChipW = 0.0f;
        float rawTitleW = 0.0f;
        float titleSpanW = 0.0f;
        float badgePillW = -1.0f;
        std::wstring badgePillText;

        CardTextLayoutEntry() noexcept = default;
        ~CardTextLayoutEntry() noexcept { Release(); }
        CardTextLayoutEntry(CardTextLayoutEntry&& other) noexcept
            : titleLayout(other.titleLayout),
              descLayout(other.descLayout),
              titleMaxW(other.titleMaxW),
              descMaxW(other.descMaxW),
              newChipW(other.newChipW),
              rawTitleW(other.rawTitleW),
              titleSpanW(other.titleSpanW),
              badgePillW(other.badgePillW),
              badgePillText(std::move(other.badgePillText)) {
            other.titleLayout = nullptr;
            other.descLayout = nullptr;
        }
        CardTextLayoutEntry& operator=(CardTextLayoutEntry&& other) noexcept {
            if (this != &other) {
                Release();
                titleLayout = other.titleLayout;
                descLayout = other.descLayout;
                titleMaxW = other.titleMaxW;
                descMaxW = other.descMaxW;
                newChipW = other.newChipW;
                rawTitleW = other.rawTitleW;
                titleSpanW = other.titleSpanW;
                badgePillW = other.badgePillW;
                badgePillText = std::move(other.badgePillText);
                other.titleLayout = nullptr;
                other.descLayout = nullptr;
            }
            return *this;
        }
        CardTextLayoutEntry(const CardTextLayoutEntry&) = delete;
        CardTextLayoutEntry& operator=(const CardTextLayoutEntry&) = delete;

        void Release() noexcept {
            if (titleLayout) {
                titleLayout->Release();
                titleLayout = nullptr;
            }
            if (descLayout) {
                descLayout->Release();
                descLayout = nullptr;
            }
            titleMaxW = 0.0f;
            descMaxW = 0.0f;
            newChipW = 0.0f;
            rawTitleW = 0.0f;
            titleSpanW = 0.0f;
            badgePillW = -1.0f;
            badgePillText.clear();
        }
    };

    struct ConfirmModalState {
        bool open = false;
        bool isRevertGroup = false;
        bool isRestartWifi = false;
        bool hasRestoreHint = false;
        bool isRedRiskTweak = false;
        bool isSecurityBypass = false;
        bool createQuickVss = true;
        TweakMainGroup revertGroup = TweakMainGroup::Overview;
        std::string tweakId;
        bool targetEnable = false;
        std::wstring title;
        std::wstring message;
    };

    struct LayoutMetrics {
        // Full-height Left Sidebar (208px fixed, 5 collapsible accordion groups, 19 items + fixed footer)
        D2D1_RECT_F sidebarCard{};
        D2D1_RECT_F sidebarScrollViewport{};
        std::array<D2D1_RECT_F, kSidebarGroupCount> sidebarGroupHeaderRects{};
        std::array<D2D1_RECT_F, kSidebarGroupCount> sidebarGroupClipRects{};
        std::array<D2D1_RECT_F, kSidebarCount> sidebarGroupRects{};
        float sidebarContentH = 0.0f;
        float sidebarMaxScroll = 0.0f;
        float sidebarItemH = 36.0f;
        float sidebarItemGap = 2.0f;
        float sidebarDividerY = 0.0f;
        D2D1_RECT_F sidebarProgressTrack{};

        // Right Content Area (Tweaks mode OR DNS mode OR SubView mode)
        bool isDnsMode = false;
        bool isSubViewMode = false;
        D2D1_RECT_F subViewBounds{};
        D2D1_RECT_F rightHeaderRect{};
        D2D1_RECT_F toolbarRect{};
        D2D1_RECT_F searchRect{};
        D2D1_RECT_F searchClearRect{};
        D2D1_RECT_F revertGroupBtn{};
        bool hasWifiApplyNowBtn = false;
        D2D1_RECT_F wifiApplyNowBtnRect{};
        bool hasOpenWinSecBtn = false;
        D2D1_RECT_F openWinSecBtnRect{};

        bool hasSubTabs = false;
        int subTabCount = 0;
        D2D1_RECT_F subTabBarRect{};
        std::array<D2D1_RECT_F, kMaxSubTabs> subTabRects{};

        // Wave 50 Compact Process Reduction Strip (Overview -> Dịch vụ sub-tab ONLY)
        bool hasProcessStrip = false;
        D2D1_RECT_F processStripRect{};
        D2D1_RECT_F procRefreshBtnRect{};

        // Wave 53 Part A Non-Blocking Safety Notice Bar (Corporate Managed / Legacy Risky)
        bool hasSafetyNoticeBar = false;
        D2D1_RECT_F safetyNoticeBarRect{};
        D2D1_RECT_F safetyNoticeActionRect{};
        D2D1_RECT_F safetyNoticeDismissRect{};

        // Wave 53 Part B Non-Blocking What's New Banner & "Chỉ hiện mục Mới" Filter Strip
        bool hasWhatsNewBanner = false;
        D2D1_RECT_F whatsNewBannerRect{};
        D2D1_RECT_F bannerViewNewBtnRect{};
        D2D1_RECT_F bannerDismissBtnRect{};

        bool hasNewFilterStrip = false;
        D2D1_RECT_F newFilterStripRect{};
        D2D1_RECT_F newOnlyFilterBtnRect{};
        D2D1_RECT_F markAllNewSeenBtnRect{};

        // DNS Panel Layout
        D2D1_RECT_F dnsHeaderRect{};
        D2D1_RECT_F dnsAdapterCard{};
        D2D1_RECT_F dnsAddCustomBtn{};
        D2D1_RECT_F dnsResetDhcpBtn{};
        D2D1_RECT_F dnsBenchmarkBtn{};
        D2D1_RECT_F dnsTableCard{};
        D2D1_RECT_F dnsTableHeader{};
        D2D1_RECT_F dnsRowsViewport{};

        D2D1_RECT_F gridViewport{};
        float colWidth = 0.0f;
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;

        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};

        D2D1_RECT_F modalRect{};
        D2D1_RECT_F modalVssCheckRect{};
        D2D1_RECT_F modalCancelRect{};
        D2D1_RECT_F modalConfirmRect{};

        // Custom DNS Modal Layout
        D2D1_RECT_F customDnsModalRect{};
        std::array<D2D1_RECT_F, 3> customDnsFieldRects{};
        D2D1_RECT_F customDnsCancelRect{};
        D2D1_RECT_F customDnsSaveOnlyRect{};
        D2D1_RECT_F customDnsSaveApplyRect{};
    };

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const;
    D2D1_RECT_F ComputeCardRect(const LayoutMetrics& m, size_t filteredPos) const noexcept;
    D2D1_RECT_F ComputeToggleRect(const D2D1_RECT_F& cardRect) const noexcept;
    D2D1_RECT_F ComputeRiskPillRect(const D2D1_RECT_F& cardRect, const TweakViewItem& item) const noexcept;
    D2D1_RECT_F ComputeDnsRowRect(const LayoutMetrics& m, size_t rowIndex) const noexcept;
    D2D1_RECT_F ComputeDnsApplyBtnRect(const D2D1_RECT_F& rowRect) const noexcept;
    D2D1_RECT_F ComputeDnsDeleteBtnRect(const D2D1_RECT_F& rowRect) const noexcept;
    HitResult HitTest(float x, float y, const LayoutMetrics& m) const;

    static constexpr bool IsSubViewIndex(int sidebarIdx) noexcept {
        return sidebarIdx == kSidebarHyperCoreIndex ||
               sidebarIdx == kSidebarSpeedTestIndex ||
               sidebarIdx >= kSidebarCleanerIndex;
    }
    bool IsDnsSectionActive() const noexcept { return activeSidebarIdx_ == kSidebarDnsIndex; }
    bool IsSubViewSectionActive() const noexcept { return IsSubViewIndex(activeSidebarIdx_); }
    bool IsActiveSubViewModalOrPopupOpen() const noexcept;
    void DeactivateSubView(int sidebarIdx);
    static int SidebarIndexToGroupIndex(int sidebarIdx) noexcept;
    int GetActiveSubTabIndex() const noexcept;
    void SetActiveSubTabIndex(int idx) noexcept;
    TweakSubGroup GetActiveSubGroup() const noexcept;

    void RebuildFilter();
    void RecomputeNewCounts() noexcept;
    bool IsItemNewQualifying(const TweakViewItem& item) const noexcept;
    void MarkLocalItemSeen(const std::string& id);
    void InvalidateCardLayoutCache() noexcept;
    void EnsureCachedBrushes(const UiResources& ui) const noexcept;
    void ReleaseCachedBrushes() noexcept;
    void RenderDnsBrandIcon(const UiResources& ui,
                            const D2D1_RECT_F& iconRect,
                            std::string_view providerId,
                            bool isCustom = false) const noexcept;
    void ClampScroll(const D2D1_RECT_F& bounds) noexcept;
    void SnapSidebarPill(const LayoutMetrics& m) noexcept;
    void StartSidebarAnimation(const LayoutMetrics& m, int newSidebarIdx) noexcept;
    void SnapSubTabUnderline(const LayoutMetrics& m) noexcept;
    void StartSubTabAnimation(const LayoutMetrics& m, int newSubIdx) noexcept;

    bool IsTweakPending(const std::string& id) const noexcept;
    bool AreBulkButtonsDisabled() const noexcept;
    bool IsDnsActionBusy() const noexcept;
    bool IsWifiAdvOptActive() const noexcept;
    void ExecuteConfirmedAction();
    void PasteClipboardIntoSearch();
    void OpenCustomDnsModal();
    void SubmitCustomDnsModal(bool applyNow);
    bool IsCustomDnsValid(std::wstring* outHint = nullptr) const;
    std::wstring& ActiveCustomDnsFieldText() noexcept;
    void PasteClipboardIntoCustomDnsField();

    void RenderSidebar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderRightHeader(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderToolbar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderProcessStrip(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderWhatsNewBanner(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderNewFilterStrip(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderSafetyNoticeBar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderCardGrid(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderCardGridRows(const UiResources& scrollUi,
                            const LayoutMetrics& m,
                            float originX,
                            float originY,
                            float viewTopY,
                            float viewBottomY,
                            ID2D1LinearGradientBrush* cardOnBr,
                            ID2D1LinearGradientBrush* toggleOnBr,
                            ID2D1LinearGradientBrush* toggleOnHoverBr) const;
    void RenderDnsPanel(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderBottomFade(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderRiskTooltip(const UiResources& ui, const D2D1_RECT_F& bounds, const LayoutMetrics& m) const;
    void RenderConfirmModal(const UiResources& ui, const D2D1_RECT_F& bounds, const LayoutMetrics& m) const;
    void RenderCustomDnsModal(const UiResources& ui, const D2D1_RECT_F& bounds, const LayoutMetrics& m) const;

    std::vector<TweakViewItem> items_;
    std::vector<std::wstring> lowerTitles_;
    std::vector<std::wstring> lowerDescs_;
    std::vector<size_t> filteredIndices_;

    std::wstring adaptiveSummary_;
    std::wstring adaptivePillText_;
    std::wstring ramChannelBadge_;
    ProcessBreakdownSnapshot processBreakdown_{};
    bool hasProcessBreakdown_ = false;
    std::wstring hwProfileBadge_;
    HyperCoreMachineProfile hwMachineProfile_ = HyperCoreMachineProfile::Laptop;
    bool hwNetDriverLocked_ = true;
    std::wstring sidebarStatusText_;
    int activeCount_ = 0;
    int totalCount_ = 0;
    std::array<int, kGroupCount> groupActive_{0, 0, 0, 0};
    std::array<int, kGroupCount> groupTotal_{0, 0, 0, 0};

    bool busy_ = false;
    std::wstring busyText_;
    std::unordered_set<std::string> pendingIds_;

    int activeSidebarIdx_ = kSidebarOverviewIndex;
    TweakMainGroup activeGroup_ = TweakMainGroup::Overview;
    int overviewSubIdx_ = 0;
    int hardwareSubIdx_ = 0;
    std::wstring searchQuery_;
    bool searchFocused_ = false;

    // Phase 24 Integrated Tối ưu DNS state
    ActiveNetAdapterInfo dnsAdapter_{};
    std::vector<DnsServerEntry> dnsProviders_;
    bool dnsBenchmarking_ = false;
    std::string dnsApplyingId_;
    bool warnRestorePointBeforeRisky_ = true;

    // Sliding left sidebar active pill animation (180ms EaseOutCubic, 0% idle CPU on settle)
    static constexpr float kSidebarAnimSec = 0.18f;
    static constexpr float kSidebarGroupAnimSec = 0.22f;
    bool sidebarPillInitialized_ = false;
    bool sidebarAnimating_ = false;
    float sidebarAnimElapsed_ = 0.0f;
    float sidebarPillStartY_ = 0.0f;
    float sidebarPillCurrentY_ = 0.0f;
    float sidebarPillTargetY_ = 0.0f;
    std::array<bool, kSidebarGroupCount> sidebarGroupExpanded_{true, false, false, false, false};
    std::array<float, kSidebarGroupCount> sidebarGroupProgress_{1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    std::array<float, kSidebarGroupCount> sidebarGroupAnimStart_{1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    std::array<float, kSidebarGroupCount> sidebarGroupAnimElapsed_{kSidebarGroupAnimSec, kSidebarGroupAnimSec, kSidebarGroupAnimSec, kSidebarGroupAnimSec, kSidebarGroupAnimSec};
    std::array<bool, kSidebarGroupCount> sidebarGroupAnimating_{false, false, false, false, false};
    SmoothScrollController sidebarScroll_{};
    mutable float sidebarMaxScroll_ = 0.0f;

    // Sliding sub-tab underline animation (280ms EaseOutCubic, 0% idle CPU on settle)
    static constexpr float kSubTabAnimSec = 0.28f;
    bool subTabInitialized_ = false;
    bool subTabAnimating_ = false;
    float subTabElapsed_ = 0.0f;
    float subTabStartX_ = 0.0f;
    float subTabStartW_ = 0.0f;
    float subTabTargetX_ = 0.0f;
    float subTabTargetW_ = 0.0f;
    float subTabCurX_ = 0.0f;
    float subTabCurW_ = 0.0f;

    // Toggle thumb micro-animations (180ms EaseOutCubic, 0% idle CPU on settle)
    static constexpr float kToggleAnimSec = 0.18f;
    std::unordered_map<std::string, ToggleAnimState> toggleAnims_;

    // Reusable DirectWrite text layout cache & cached D2D linear gradient brushes (ZERO per-frame allocs!)
    mutable std::vector<CardTextLayoutEntry> cardLayoutCache_;
    mutable float cachedLayoutColW_ = -1.0f;
    mutable bool cachedBrushesReady_ = false;
    mutable ID2D1LinearGradientBrush* brSidebarBg_ = nullptr;
    mutable ID2D1LinearGradientBrush* brSidebarActive_ = nullptr;
    mutable ID2D1LinearGradientBrush* brProgressFill_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryBtnHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryBtnPressed_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtnHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brCardOn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brToggleOn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brToggleOnHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brBottomFade_ = nullptr;
    mutable ID2D1LinearGradientBrush* brCardBottomFade_ = nullptr;

    // Phase 26 Cached DNS Brand Vector Icon Resources (10 providers — ZERO per-frame allocs!)
    mutable ID2D1StrokeStyle* dnsStrokeRound_ = nullptr;
    mutable ID2D1StrokeStyle* dnsStrokeFlat_ = nullptr;
    mutable ID2D1LinearGradientBrush* brDnsOdGrad_ = nullptr;
    mutable ID2D1LinearGradientBrush* brDnsAgGrad_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsCfCloud_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsCfLight_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsCfArc_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsGgRed_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsGgYellow_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsGgGreen_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsGgBlue_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsQ9Tail_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsAgShield_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsAgCheck_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsCdCyan_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsCdWhite_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsCbSwirl_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsVtOuter_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsVtInner_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsVnptMeridian_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsVnptOrbit_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsFptBlue_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsFptOrange_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsFptGreen_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsCustomGlobe_ = nullptr;
    mutable ID2D1PathGeometry* geoDnsCustomPlus_ = nullptr;
    mutable ID2D1PathGeometry* geoSidebarHyperCore_ = nullptr;
    mutable ID2D1PathGeometry* geoSidebarSpeedo_ = nullptr;
    mutable IDWriteTextFormat* fontSidebarHeader_ = nullptr;
    mutable IDWriteTextFormat* fontSidebarItem_ = nullptr;
    mutable IDWriteTextFormat* fontSidebarItemActive_ = nullptr;

    // Phase 27/32/49 Owned IconBitmapCache & Hosted SubViews
    IconBitmapCache iconCache_;
    HyperCoreSubView hyperCoreSubView_;
    SpeedTestSubView speedTestSubView_;
    CleanerSubView cleanerSubView_;
    DuplicateFinderSubView duplicateFinderSubView_;
    DriverBackupSubView driverBackupSubView_;
    KeyRemapSubView keyRemapSubView_;
    AppManagerSubView appManagerSubView_;
    AppOptimizerSubView appOptimizerSubView_;
    StartupSubView startupSubView_;
    PowerSubView powerSubView_;
    ShutdownSubView shutdownSubView_;
    ProToolsSubView proToolsSubView_;
    GameConfigSubView gameConfigSubView_;
    HealthCheckSubView healthCheckSubView_;
    InventorySubView inventorySubView_;

    // Phase 27 Custom DNS Modal state
    bool customDnsModalOpen_ = false;
    int customDnsFocusField_ = 0; // 0=name, 1=primaryIp, 2=secondaryIp
    bool customDnsSelectAll_ = false;
    std::wstring customDnsName_;
    std::wstring customDnsPrimary_;
    std::wstring customDnsSecondary_;

    // Scroll & interaction state
    SmoothScrollController scroll_{};
    mutable float lastDpiScale_ = 1.0f;
    bool shutdownScheduleActive_ = false;
    bool draggingScrollbar_ = false;
    float dragGrabOffsetY_ = 0.0f;
    float lastMouseX_ = -1.0f;
    float lastMouseY_ = -1.0f;
    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;
    HitResult hover_{};
    HitResult pressed_{};

    ConfirmModalState confirmModal_{};

    std::function<void(const std::string& id, bool targetEnable)> onToggleTweak_;
    std::function<void(const std::string& id, bool targetEnable, bool createQuickVss)> onToggleTweakWithVss_;
    std::function<void(const std::wstring& reason)> onLockedTweakClicked_;
    std::function<void(TweakMainGroup group)> onRevertGroup_;
    std::function<void()> onDnsBenchmark_;
    std::function<void(const DnsServerEntry&)> onDnsApply_;
    std::function<void()> onDnsResetDhcp_;
    std::function<void()> onDnsSectionOpened_;
    std::function<void(const std::wstring&, const std::wstring&, const std::wstring&, bool)> onDnsAddCustom_;
    std::function<void(const std::string&)> onDnsRemoveCustom_;
    std::function<void(int)> onSectionChanged_;
    std::function<void()> onRefreshProcessBreakdown_;
    std::function<void()> onRestartWifiAdapter_;
    std::function<void()> onReviewLegacyRisky_;
    std::function<void(const std::string&)> onMarkItemSeen_;
    std::function<void()> onMarkAllNewSeen_;
    std::function<void()> onDismissWhatsNewBanner_;

    // Wave 53 Part A SafetyNet state (Expert Mode default OFF)
    std::string ComputeSafetyNoticeFingerprint() const;
    bool IsSafetyNoticeDismissed() const noexcept;
    void DismissSafetyNotice();

    bool expertMode_ = false;
    bool corporateManagedBanner_ = false;
    int legacyRiskyCount_ = 0;
    mutable std::string dismissedSafetyFingerprint_;
    mutable bool dismissedSafetyLoaded_ = false;

    // Wave 53 Part B "Mới" Badges & What's New Banner state
    std::unordered_set<std::string> newItemIds_;
    std::array<int, kGroupCount> groupNewCounts_{0, 0, 0, 0};
    int visibleNewTweakCount_ = 0;
    int totalNewCount_ = 0;
    bool newOnlyFilter_ = false;
    bool showWhatsNewBanner_ = false;
    std::wstring whatsNewBannerTitle_;
    std::wstring whatsNewBannerDetail_;
};

} // namespace volt
