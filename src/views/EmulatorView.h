#pragma once

#include <array>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

#include "engine/EmulatorManager.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

enum class EmuConnectionState : int {
    Disconnected = 0,
    Checking     = 1,
    Connected    = 2
};

class EmulatorView final : public ViewBase {
public:
    EmulatorView();
    ~EmulatorView() override;

    // State setters invoked by MainWindow
    void SetDiscovery(const EmulatorDiscovery& discovery);
    void UpdateProfile(const EmulatorProfile& profile);
    void SetPort(int port);
    void SetCheckingConnection();
    void SetDisconnected(const std::wstring& note = L"");
    void ApplyDeepScanResult(const EmulatorDeepScanResult& scan);
    void UpdatePackageState(const std::string& pkg, bool enabled, bool uninstalledForUser = false);
    void UpdatePackageEnabled(const std::string& pkg, bool enabled);
    void UpdateServiceState(const std::string& pkg, const std::string& fullClass, bool running, bool disabled);
    void SetPendingItems(const std::unordered_set<std::string>& pendingKeys);
    void SetPendingPackages(const std::unordered_set<std::string>& pendingPkgs);
    void SetBusy(bool busy, const std::wstring& statusText = L"");

    // Phase 28 Wave B public APIs (2-tier deep tweaks, rescue confirm modal, 3-segment switcher)
    void SetDeepTweaks(std::vector<EmulatorDeepTweakItem> tweaks, bool adbConnected, bool hasRoot);
    void ShowForceRestartConfirmModal(const std::wstring& hdPlayerPath, const std::wstring& detailMsg);
    void SetActiveMgmtTab(int idx);
    bool IsModalOpen() const noexcept;

    // Getters
    EmulatorBrand GetSelectedBrand() const noexcept;
    std::wstring GetSelectedInstanceId() const;
    int GetPort() const noexcept;
    bool IsConnected() const noexcept;
    int GetActiveMgmtTab() const noexcept { return activeMgmtTab_; }
    const std::vector<AndroidPackageEntry>& GetScannedPackages() const noexcept;
    const std::vector<AndroidServiceEntry>& GetScannedServices() const noexcept;

    // Callbacks wired by MainWindow
    void SetOnScanPort(std::function<void(EmulatorBrand brand, const std::wstring& instanceId)> cb);
    void SetOnConnectAndScan(std::function<void(EmulatorBrand brand, const std::wstring& instanceId, int port)> cb);
    void SetOnDisconnect(std::function<void(EmulatorBrand brand, int port)> cb);
    void SetOnBrandChanged(std::function<void(EmulatorBrand brand)> cb);
    void SetOnAutoOptimize(std::function<void(EmulatorBrand brand,
                                              const std::wstring& instanceId,
                                              int port,
                                              std::vector<AndroidPackageEntry> scannedPkgs,
                                              std::vector<AndroidServiceEntry> scannedServices)> cb);
    void SetOnRestoreOriginals(std::function<void(EmulatorBrand brand, const std::wstring& instanceId, int port)> cb);
    void SetOnFixStartup(std::function<void(EmulatorBrand brand, const std::wstring& instanceId, int port)> cb);
    void SetOnPurgeAndroidRam(std::function<void(EmulatorBrand brand, const std::wstring& instanceId, int port)> cb);
    void SetOnTogglePackage(std::function<void(EmulatorBrand brand,
                                               const std::wstring& instanceId,
                                               int port,
                                               const std::string& pkg,
                                               const std::wstring& friendlyName,
                                               bool targetEnable,
                                               bool allowSensitiveOverride)> cb);
    void SetOnUninstallPackage(std::function<void(EmulatorBrand brand,
                                                  const std::wstring& instanceId,
                                                  int port,
                                                  const std::string& pkg,
                                                  const std::wstring& friendlyName,
                                                  bool isSystem,
                                                  bool allowSensitiveOverride)> cb);
    void SetOnStopService(std::function<void(EmulatorBrand brand,
                                             const std::wstring& instanceId,
                                             int port,
                                             const std::string& pkg,
                                             const std::string& fullClass,
                                             const std::wstring& displayLabel,
                                             bool allowSensitiveOverride)> cb);
    void SetOnToggleService(std::function<void(EmulatorBrand brand,
                                               const std::wstring& instanceId,
                                               int port,
                                               const std::string& pkg,
                                               const std::string& fullClass,
                                               const std::wstring& displayLabel,
                                               bool targetEnable,
                                               bool allowSensitiveOverride)> cb);
    void SetOnStopServiceGroup(std::function<void(EmulatorBrand brand,
                                                  const std::wstring& instanceId,
                                                  int port,
                                                  const std::string& pkg,
                                                  const std::wstring& appDisplayName,
                                                  std::vector<AndroidServiceEntry> services,
                                                  bool allowSensitiveOverride)> cb);
    void SetOnDisableServiceGroup(std::function<void(EmulatorBrand brand,
                                                     const std::wstring& instanceId,
                                                     int port,
                                                     const std::string& pkg,
                                                     const std::wstring& appDisplayName,
                                                     std::vector<AndroidServiceEntry> services,
                                                     bool allowSensitiveOverride)> cb);
    void SetOnToggleDeepTweak(std::function<void(EmulatorBrand brand,
                                                 const std::wstring& instanceId,
                                                 int port,
                                                 const std::string& tweakId,
                                                 const std::wstring& title,
                                                 bool targetEnable)> cb);
    void SetOnConfirmForceRestart(std::function<void(EmulatorBrand brand,
                                                     const std::wstring& exePath)> cb);
    void SetOnRunRecommended(std::function<void(EmulatorBrand brand,
                                                const std::wstring& instanceId,
                                                int port,
                                                std::vector<AndroidPackageEntry> scannedPkgs)> cb);
    void SetOnRestoreRecommended(std::function<void(EmulatorBrand brand,
                                                    const std::wstring& instanceId,
                                                    int port)> cb);
    void SetOnSetPointerSpeed(std::function<void(EmulatorBrand brand,
                                                 const std::wstring& instanceId,
                                                 int port,
                                                 int speed)> cb);
    void SetOnSetResDpiPreset(std::function<void(EmulatorBrand brand,
                                                 const std::wstring& instanceId,
                                                 int port,
                                                 const std::wstring& sizeWxH,
                                                 int densityDpi)> cb);
    void SetOnRunMaintenance(std::function<void(EmulatorBrand brand,
                                                const std::wstring& instanceId,
                                                int port,
                                                bool runBgDexopt)> cb);
    void SetOnSetStrictBgCap(std::function<void(EmulatorBrand brand,
                                                const std::wstring& instanceId,
                                                int port,
                                                int maxCachedProcs)> cb);
    void SetOnReadConf(std::function<void(EmulatorBrand brand, const std::wstring& instanceId)> cb);
    void SetOnApplyConf(std::function<void(EmulatorBrand brand,
                                           const std::wstring& instanceId,
                                           bool highFps,
                                           int maxFps,
                                           int cpus,
                                           int ramMb,
                                           bool disablePromo)> cb);
    void SetOnRestoreConfOrig(std::function<void(EmulatorBrand brand, const std::wstring& instanceId)> cb);
    void SetBlueStacksConfSettings(const BlueStacksConfSettings& s);

    // ViewBase overrides
    void Render(const UiResources& ui, const D2D1_RECT_F& bounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseWheel(float delta, const D2D1_RECT_F& bounds) override;
    bool OnChar(wchar_t ch) override;
    bool OnKeyDown(WPARAM vk) override;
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
    static constexpr int kAppFilterCount = 5;
    static constexpr int kSvcFilterCount = 2;

    enum class ModalKind : int {
        None = 0,
        ConfirmRestore,
        ConfirmUninstallUserApp,
        ConfirmForceRestartHung,
        ConfirmSensitiveAction
    };

    enum class PendingSensitiveKind : int {
        None = 0,
        AppDisable,
        AppUninstall,
        SvcGroupStop,
        SvcGroupDisable,
        SvcStop,
        SvcDisable
    };

    enum class HitKind : int {
        None = 0,
        // Top card controls
        BtnAutoOptimize,
        BtnRestore,
        BtnFixStartup,
        BtnPurgeAndroidRam,
        DropBrand,
        PortInput,
        BtnScanPort,
        BtnConnectOrRescan,
        BtnDisconnect,
        BrandPopupItem,
        // Management card controls (3-segment: Ứng dụng | Dịch vụ nền | Tối ưu sâu)
        SegApps,
        SegServices,
        SegDeepTweaks,
        SearchBox,
        SearchClear,
        SubFilterPill,
        // List row interactions (ALL actionable — sensitive items trigger 1-time confirmation modal!)
        AppBtnDisable,
        AppBtnUninstall,
        AppBtnEnable,
        SvcGroupStop,
        SvcGroupDisable,
        SvcGroupToggleExpand,
        SvcChildStop,
        SvcChildDisable,
        SvcChildEnable,
        SvcAdvStop,
        SvcAdvDisable,
        SvcAdvEnable,
        // Deep Tweaks 2-column grid + interactive controls
        DeepTweakCard,
        BtnRunRecommended,
        BtnRestoreRecommended,
        ResDpiPreset,
        PointerSpeedPill,
        StrictBgCapPill,
        BtnMaintLogTrim,
        BtnMaintDexopt,
        ConfFpsPill,
        ConfCpuMinus,
        ConfCpuPlus,
        ConfRamMinus,
        ConfRamPlus,
        ConfPromoToggle,
        ConfBtnRead,
        ConfBtnApply,
        ConfBtnRestore,
        // Scrollbar
        ScrollbarThumb,
        ScrollbarTrack,
        // Modal
        ModalCancel,
        ModalConfirm,
        ModalBackdrop
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int index = -1;
    };

    struct HitRect {
        D2D1_RECT_F rect{};       // Relative to listViewport top = 0 (unscrolled)
        HitKind kind = HitKind::None;
        int index = -1;
    };

    struct BasicSvcDisplayRow {
        bool isChild = false;
        size_t groupIdx = 0;
        size_t childIdx = 0;
        float yTop = 0.0f;
        float height = 62.0f;
    };

    struct DeepSectionHeader {
        std::wstring title;
        std::wstring badgeText;
        bool badgeOk = false;
        float yTop = 0.0f;
    };

    struct DeepCardPlacement {
        size_t tweakIndex = 0;
        D2D1_RECT_F cardRect{};   // Content-space coordinates (Y relative to listViewport.top)
        D2D1_RECT_F toggleRect{}; // Content-space coordinates
    };

    struct LayoutMetrics {
        D2D1_RECT_F headerRect{};

        // Top Connection Card
        D2D1_RECT_F topCard{};
        D2D1_RECT_F autoOptBtn{};
        D2D1_RECT_F restoreBtn{};
        D2D1_RECT_F fixStartupBtn{};
        D2D1_RECT_F purgeRamBtn{};
        D2D1_RECT_F brandDropRect{};
        D2D1_RECT_F portBoxRect{};
        D2D1_RECT_F scanPortBtn{};
        D2D1_RECT_F connectBtn{};
        D2D1_RECT_F disconnectBtn{};

        // Top 4-Step Stepper & Pre-Connect 2-Column Cards
        D2D1_RECT_F stepperRect{};
        D2D1_RECT_F preConnLeftCard{};
        D2D1_RECT_F preConnRightCard{};

        // Brand dropdown popup
        D2D1_RECT_F brandPopupRect{};
        std::array<D2D1_RECT_F, kEmulatorBrandCount> brandPopupItems{};

        // Management Card (shown ONLY when ADB is actively connected!)
        bool showMgmtCard = false;
        bool showSubFilterBar = false;
        bool showSearchBox = false;
        D2D1_RECT_F mgmtCard{};
        D2D1_RECT_F mgmtTopBar{};
        D2D1_RECT_F segWrapRect{};
        D2D1_RECT_F segAppsRect{};
        D2D1_RECT_F segServicesRect{};
        D2D1_RECT_F segDeepRect{};
        D2D1_RECT_F searchRect{};
        D2D1_RECT_F searchClearRect{};

        D2D1_RECT_F subFilterBar{};
        int activeSubFilterCount = 0;
        std::array<D2D1_RECT_F, kAppFilterCount> subFilterRects{};

        D2D1_RECT_F listViewport{};
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;
        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};

        // Deep Tweaks 2-column layout (valid when activeMgmtTab_ == 2)
        std::vector<DeepSectionHeader> deepHeaders;
        std::vector<DeepCardPlacement> deepCards;
        float deepPanelsTopY = 0.0f;

        // Modal
        D2D1_RECT_F modalRect{};
        D2D1_RECT_F modalCancelRect{};
        D2D1_RECT_F modalConfirmRect{};
    };

    const EmulatorProfile& CurrentProfile() const noexcept;
    const EmulatorInstanceInfo* CurrentInstance() const noexcept;
    void SyncPortFromProfile();
    void RebuildCaches();
    void RebuildFilteredApps();
    void RebuildFilteredServices();
    void RebuildActiveList();
    void RecountStats() noexcept;

    bool IsDeepTweakToggleable(const EmulatorDeepTweakItem& item) const noexcept;
    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const;
    HitResult HitTest(float x, float y, const LayoutMetrics& m) const;
    int HitTestListRow(float x, float y, const LayoutMetrics& m) const noexcept;
    void SyncMaxScroll(const D2D1_RECT_F& bounds) noexcept;
    void EnsureCachedBrushes(ID2D1RenderTarget* rt) const noexcept;
    void ReleaseCachedBrushes() noexcept;

    bool IsItemPending(const std::string& key) const noexcept;
    void DispatchPendingSensitiveAction(const std::wstring& instId, int port);
    void PasteClipboardIntoActiveInput();

    void RenderHeader(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderTopCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderManagementCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderAppsList(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderServicesBasicList(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderServicesAdvancedList(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderDeepTweaksGrid(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderBottomFade(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderBrandPopup(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderConfirmModal(const UiResources& ui, const D2D1_RECT_F& bounds, const LayoutMetrics& m) const;

    EmulatorDiscovery discovery_{};
    EmulatorBrand selectedBrand_ = EmulatorBrand::BlueStacks5;
    std::wstring selectedInstanceId_;
    std::wstring portText_ = L"5555";
    bool portFocused_ = false;
    bool brandDropdownOpen_ = false;

    EmuConnectionState connState_ = EmuConnectionState::Disconnected;
    std::wstring statusNote_;
    EmulatorDeepScanResult scan_{};

    // 2-Tier Deep Tweaks state (available even before ADB connect for Windows Host layer!)
    std::vector<EmulatorDeepTweakItem> deepTweaks_;
    bool adbConnected_ = false;
    bool hasRoot_ = false;

    // Cached lowercase search indices
    std::vector<std::wstring> pkgLowerNames_;
    std::vector<std::wstring> pkgLowerIds_;
    std::vector<size_t> filteredAppIndices_;

    std::vector<std::wstring> svcLowerShort_;
    std::vector<std::wstring> svcLowerFull_;
    std::vector<std::wstring> svcLowerApp_;
    std::vector<std::wstring> svcLowerPkg_;
    std::vector<size_t> filteredAdvSvcIndices_;

    std::unordered_set<std::string> expandedServiceGroups_;
    std::vector<BasicSvcDisplayRow> basicSvcRows_;
    float basicSvcTotalHeight_ = 0.0f;

    // Management Card Tabs & Filters
    int activeMgmtTab_ = 0; // 0 = Ứng dụng, 1 = Dịch vụ nền, 2 = Tối ưu sâu
    int appFilterIdx_ = 0;  // 0=Tất cả, 1=Quảng cáo và rác, 2=Dịch vụ Google, 3=Hệ thống, 4=Đã tắt
    int svcFilterIdx_ = 0;  // 0=Theo ứng dụng, 1=Tất cả dịch vụ
    std::wstring searchQuery_;
    bool searchFocused_ = false;

    // Busy / Pending locks
    bool busy_ = false;
    std::wstring busyText_;
    std::unordered_set<std::string> pendingItems_;

    // Management Card smooth 0.24s EaseOutCubic fade-in (zero PushLayer!)
    static constexpr float kMgmtFadeSec = 0.24f;
    bool mgmtFadeAnimating_ = false;
    float mgmtFadeElapsed_ = 0.0f;
    float mgmtFadeAlpha_ = 1.0f;

    // Smooth inertia scroll controller
    SmoothScrollController scroll_{};
    bool draggingScrollbar_ = false;
    float dragGrabOffsetY_ = 0.0f;
    float lastMouseX_ = -1.0f;
    float lastMouseY_ = -1.0f;
    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;

    // Modal state
    ModalKind activeModal_ = ModalKind::None;
    std::string modalUninstallPkg_;
    std::wstring modalUninstallName_;
    bool modalUninstallIsSystem_ = false;
    std::wstring pendingRestartExePath_;
    std::wstring pendingRestartDetail_;
    PendingSensitiveKind pendingSensKind_ = PendingSensitiveKind::None;
    std::string pendingSensPkg_;
    std::string pendingSensClass_;
    std::wstring pendingSensLabel_;
    bool pendingSensIsSystem_ = false;
    std::vector<AndroidServiceEntry> pendingSensServices_;

    HitResult hover_{};
    HitResult pressed_{};
    int hoveredListRow_ = -1;

    // Reusable cached D2D linear gradient brushes (ZERO per-frame brush creation!)
    mutable bool cachedBrushesReady_ = false;
    mutable ID2D1LinearGradientBrush* brCardSurface_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryBtnHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryBtnPressed_ = nullptr;
    mutable ID2D1LinearGradientBrush* brBottomFade_ = nullptr;

    // Callbacks
    std::function<void(EmulatorBrand, const std::wstring&)> onScanPort_;
    std::function<void(EmulatorBrand, const std::wstring&, int)> onConnectAndScan_;
    std::function<void(EmulatorBrand, int)> onDisconnect_;
    std::function<void(EmulatorBrand)> onBrandChanged_;
    std::function<void(EmulatorBrand, const std::wstring&, int, std::vector<AndroidPackageEntry>, std::vector<AndroidServiceEntry>)> onAutoOptimize_;
    std::function<void(EmulatorBrand, const std::wstring&, int)> onRestoreOriginals_;
    std::function<void(EmulatorBrand, const std::wstring&, int)> onFixStartup_;
    std::function<void(EmulatorBrand, const std::wstring&, int)> onPurgeAndroidRam_;
    BlueStacksConfSettings confState_{};
    bool confLoaded_ = false;
    mutable std::vector<HitRect> deepPanelHits_;

    std::function<void(EmulatorBrand, const std::wstring&, int, const std::string&, const std::wstring&, bool, bool)> onTogglePackage_;
    std::function<void(EmulatorBrand, const std::wstring&, int, const std::string&, const std::wstring&, bool, bool)> onUninstallPackage_;
    std::function<void(EmulatorBrand, const std::wstring&, int, const std::string&, const std::string&, const std::wstring&, bool)> onStopService_;
    std::function<void(EmulatorBrand, const std::wstring&, int, const std::string&, const std::string&, const std::wstring&, bool, bool)> onToggleService_;
    std::function<void(EmulatorBrand, const std::wstring&, int, const std::string&, const std::wstring&, std::vector<AndroidServiceEntry>, bool)> onStopServiceGroup_;
    std::function<void(EmulatorBrand, const std::wstring&, int, const std::string&, const std::wstring&, std::vector<AndroidServiceEntry>, bool)> onDisableServiceGroup_;
    std::function<void(EmulatorBrand, const std::wstring&, int, const std::string&, const std::wstring&, bool)> onToggleDeepTweak_;
    std::function<void(EmulatorBrand, const std::wstring&)> onConfirmForceRestart_;
    std::function<void(EmulatorBrand, const std::wstring&, int, std::vector<AndroidPackageEntry>)> onRunRecommended_;
    std::function<void(EmulatorBrand, const std::wstring&, int)> onRestoreRecommended_;
    std::function<void(EmulatorBrand, const std::wstring&, int, int)> onSetPointerSpeed_;
    std::function<void(EmulatorBrand, const std::wstring&, int, const std::wstring&, int)> onSetResDpiPreset_;
    std::function<void(EmulatorBrand, const std::wstring&, int, bool)> onRunMaintenance_;
    std::function<void(EmulatorBrand, const std::wstring&, int, int)> onSetStrictBgCap_;
    std::function<void(EmulatorBrand, const std::wstring&)> onReadConf_;
    std::function<void(EmulatorBrand, const std::wstring&, bool, int, int, int, bool)> onApplyConf_;
    std::function<void(EmulatorBrand, const std::wstring&)> onRestoreConfOrig_;
};

} // namespace volt
