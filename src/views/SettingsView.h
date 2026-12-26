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
#include <unordered_set>
#include <vector>

#include "core/BackupManager.h"
#include "engine/AuthManager.h"
#include "engine/AutoUpdateEngine.h"
#include "engine/HardwareProbe.h"
#include "engine/RestorePointManager.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

struct SettingsViewCallbacks {
    std::function<void()> onSignOut;
    std::function<void()> onOpenLegal;
    std::function<void(const std::wstring& message)> onShowInfoToast;
};

class SettingsView final : public ViewBase {
public:
    SettingsView();
    ~SettingsView() override;

    void SetAppSettings(const AppSettingsRecord& settings);
    AppSettingsRecord GetAppSettings() const noexcept;
    void SetAuthSession(const AuthSession& session);
    void SetHardwareInfo(const HardwareSnapshot& snap, const SystemDriveSpace& drive);
    void SetRestorePoints(std::vector<RestorePointEntry> entries);
    void SetVssStorageSummary(const std::wstring& summary);
    void SetLogLines(std::vector<std::wstring> lines);
    void SetBusyStates(bool loadingList,
                       bool creatingPoint,
                       bool deletingPoints,
                       bool cleaningTemp,
                       bool repairingVss = false,
                       bool profileBusy = false);

    void SetLeftSubTab(int idx);
    int GetLeftSubTab() const noexcept;

    bool IsModalOpen() const noexcept;
    void OpenCreateRestoreModal();

    void SetOnSettingsChanged(std::function<void(const AppSettingsRecord&)> cb);
    void SetOnQuickCleanTemp(std::function<void()> cb);
    void SetOnOpenConfigFolder(std::function<void()> cb);
    void SetOnRestoreAllDefaults(std::function<void()> cb);
    void SetOnCreateRestorePoint(std::function<void(const std::wstring& asciiName)> cb);
    void SetOnRepairVss(std::function<void()> cb);
    void SetOnRestoreToSequence(std::function<void(uint32_t seqNum, const std::wstring& desc)> cb);
    void SetOnDeleteRestorePoints(std::function<void(const std::vector<uint32_t>&)> cb);
    void SetOnLaunchRestoreUi(std::function<void()> cb);
    void SetOnRefreshRestorePoints(std::function<void()> cb);
    void SetOnExportProfile(std::function<void()> cb);
    void SetOnImportProfile(std::function<void()> cb);
    void SetOnAllocateVss10(std::function<void()> cb);
    void SetOnRefreshLogs(std::function<void()> cb);
    void SetOnClearLogsAndCache(std::function<void()> cb);
    void SetCallbacks(const SettingsViewCallbacks& callbacks);
    void SetOnSignOut(std::function<void()> cb);
    void SetOnOpenLegal(std::function<void()> cb);
    void SetOnShowInfoToast(std::function<void(const std::wstring& message)> cb);

    void SetUpdateUiState(bool autoCheckOnStartup,
                          const std::wstring& statusText,
                          bool hasUpdateAvailable,
                          bool checkingNow,
                          bool unconfigured);
    void SetOnCheckUpdatesNow(std::function<void()> cb);
    void SetOnToggleAutoUpdate(std::function<void(bool enabled)> cb);
    void SetOnThemeChanged(std::function<void(int presetId, uint32_t customAccentRgb, bool sparkleEnabled)> cb);

    // BugFixed • An toàn tệp (honest SHA-256, WinVerifyTrust Authenticode, VirusTotal link, Defender scan)
    void SetFileSafetyState(std::vector<FileSafetyEntry> entries, bool loading);
    void SetDefenderScanResult(const std::wstring& filePath, bool ok, const std::wstring& summary, bool scanning);
    void SetOnInspectFileSafety(std::function<void()> cb);
    void SetOnCopySha256(std::function<void(const std::string& sha256Hex)> cb);
    void SetOnOpenVirusTotal(std::function<void(const std::string& sha256Hex)> cb);
    void SetOnScanDefenderFile(std::function<void(const std::wstring& filePath)> cb);

    // Wave 53: Expert Mode toggle (default OFF; hides expert-only Boot/Disk items when OFF)
    void SetExpertMode(bool enabled) noexcept;
    void SetOnExpertModeChanged(std::function<void(bool)> cb);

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
    bool HasFocusedSearch() const noexcept override;
    bool BlurFocusedSearch() noexcept override;
    bool UpdateAnimation(float dtSeconds) override;
    bool NeedsAnimation() const noexcept override;

private:
    static constexpr int kLeftSubTabCount = 7;
    static constexpr int kSettingCount = 10;
    static constexpr int kTelemetryCount = 6; // OS+Build, CPU, GPU, RAM, C:, VSS
    static constexpr int kThemePresetCount = 8; // 7 full presets incl. Midnight Black + Custom
    static constexpr int kCustomSwatchCount = 12;
    static constexpr int kCustomRoleCount = 4; // Bg, Card, Accent, Text
    static constexpr int kAmbientEffectCount = 5; // Off, Twinkle, IceDust, Aurora, Wave
    static constexpr size_t kMaxRestoreNameLen = 48u;

    enum class ActiveModal {
        None = 0,
        CreateRestore,
        ConfirmRestore,
        ConfirmDefaults,
        VssOrphanInfo
    };

    enum class HitKind {
        None = 0,
        LeftSubTab,
        SettingRow,
        BtnSignOut,
        BtnOpenLegal,
        BtnExportProfile,
        BtnImportProfile,
        BtnAllocateVss10,
        BtnQuickClean,
        BtnOpenConfig,
        BtnRestoreDefaults,
        LogScrollbarThumb,
        LogScrollbarTrack,
        BtnRefreshLogs,
        BtnOpenLogsFolder,
        BtnClearLogsAndCache,
        UpdateAutoToggle,
        BtnCheckUpdatesNow,
        ThemePresetCard,
        ThemeCustomSwatch,
        ThemeCustomRoleBtn,
        BtnThemeAutoContrast,
        BtnThemeColorPicker,
        ThemeSparkleToggle,
        ThemeAmbientBtn,
        ThemeAmbientIntensity,
        LicenseKeyInput,
        BtnLicensePaste,
        BtnLicenseActivate,
        BtnBugFixedRefresh,
        BtnBugFixedCopySha,
        BtnBugFixedVirusTotal,
        BtnBugFixedDefenderScan,
        BtnBugFixedOpenLegal,
        SearchBox,
        SearchClear,
        BtnDeleteSelected,
        BtnCreatePoint,
        BtnRepairVss,
        BtnRefreshList,
        SelectAllCheckbox,
        RowCheckbox,
        RowRestoreBtn,
        RowBody,
        ScrollbarThumb,
        ScrollbarTrack,
        ModalBackdrop,
        ModalInput,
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

    struct LayoutMetrics {
        // Unified Left Column Card with 3 top sub-tabs
        D2D1_RECT_F leftCard{};
        D2D1_RECT_F segWrapRect{};
        std::array<D2D1_RECT_F, kLeftSubTabCount> subTabRects{};
        float leftHeaderDividerY = 0.0f;

        // Sub-tab 0: Ứng dụng (8 crisp BẬT/TẮT tech cards + bottom Obsidian keycap strip)
        std::array<D2D1_RECT_F, kSettingCount> settingCards{};
        std::array<D2D1_RECT_F, kSettingCount> settingBadges{};
        D2D1_RECT_F shortcutStripRect{};

        // Sub-tab 1: Hồ sơ & Hệ thống
        D2D1_RECT_F accountBoxRect{};
        D2D1_RECT_F btnOpenLegal{};
        D2D1_RECT_F btnSignOut{};
        D2D1_RECT_F profileBoxRect{};
        D2D1_RECT_F btnExportProfile{};
        D2D1_RECT_F btnImportProfile{};
        float infoHeadingY = 0.0f;
        std::array<D2D1_RECT_F, kTelemetryCount> infoRows{};
        D2D1_RECT_F btnAllocateVss10{};
        float toolsDividerY = 0.0f;
        D2D1_RECT_F btnQuickClean{};
        D2D1_RECT_F btnOpenConfig{};
        D2D1_RECT_F btnRestoreDefaults{};

        // Sub-tab 2: Nhật ký & Chẩn đoán
        D2D1_RECT_F logHeaderRect{};
        D2D1_RECT_F logBoxFrame{};
        D2D1_RECT_F logViewport{};
        D2D1_RECT_F logScrollTrack{};
        D2D1_RECT_F logScrollThumb{};
        float logContentHeight = 0.0f;
        float logMaxScroll = 0.0f;
        D2D1_RECT_F btnRefreshLogs{};
        D2D1_RECT_F btnOpenLogsFolder{};
        D2D1_RECT_F btnClearLogsAndCache{};

        // Sub-tab 4: Cập nhật ứng dụng (Auto-Update Wave 48)
        D2D1_RECT_F updateHeroCard{};
        D2D1_RECT_F updateAutoToggleCard{};
        D2D1_RECT_F updateAutoToggleBadge{};
        D2D1_RECT_F btnCheckUpdatesNow{};
        D2D1_RECT_F updateInfoCard{};

        // Sub-tab 1: Giao diện & Màu sắc (Theme Customizer & Ambient Effects)
        D2D1_RECT_F themePreviewCard{};
        std::array<D2D1_RECT_F, kThemePresetCount> themePresetCards{};
        std::array<D2D1_RECT_F, kCustomSwatchCount> themeCustomSwatches{};
        std::array<D2D1_RECT_F, kCustomRoleCount> themeCustomRoleBtns{};
        D2D1_RECT_F btnThemeAutoContrast{};
        D2D1_RECT_F btnThemeColorPicker{};
        D2D1_RECT_F themeSparkleCard{};
        D2D1_RECT_F themeSparkleBadge{};
        std::array<D2D1_RECT_F, kAmbientEffectCount> ambientEffectBtns{};
        std::array<D2D1_RECT_F, 2> ambientIntensityBtns{};

        // Sub-tab 5: Gói & Key (Preview UI only — no feature locking)
        std::array<D2D1_RECT_F, 3> licenseTierCards{};
        D2D1_RECT_F licenseCard{};
        D2D1_RECT_F licenseInputRect{};
        D2D1_RECT_F btnLicensePaste{};
        D2D1_RECT_F btnLicenseActivate{};

        // Sub-tab 6: BugFixed • An toàn tệp
        D2D1_RECT_F bugFixedHeaderRect{};
        D2D1_RECT_F btnBugFixedRefresh{};
        std::array<D2D1_RECT_F, 2> bugFixedCards{};
        std::array<D2D1_RECT_F, 2> bugFixedCopyBtns{};
        std::array<D2D1_RECT_F, 2> bugFixedVtBtns{};
        std::array<D2D1_RECT_F, 2> bugFixedScanBtns{};
        D2D1_RECT_F bugFixedDisclaimerCard{};
        D2D1_RECT_F btnBugFixedOpenLegal{};
        D2D1_RECT_F bugFixedChangelogCard{};
        D2D1_RECT_F bugFixedScanStatusRect{};

        // Right Column (Tạo khôi phục — Windows VSS)
        D2D1_RECT_F vssCard{};
        D2D1_RECT_F vssTitleRect{};
        D2D1_RECT_F vssSubtitleRect{};
        D2D1_RECT_F searchBox{};
        D2D1_RECT_F searchClearBtn{};
        D2D1_RECT_F btnDeleteSelected{};
        D2D1_RECT_F btnCreatePoint{};
        D2D1_RECT_F btnRepairVss{};
        D2D1_RECT_F btnRefreshList{};

        D2D1_RECT_F tableFrame{};
        D2D1_RECT_F tableHeader{};
        D2D1_RECT_F selectAllCheck{};
        float colCheckX = 0.0f;
        float colNameX = 0.0f;
        float colNameW = 0.0f;
        float colTimeX = 0.0f;
        float colTimeW = 0.0f;
        float colTypeX = 0.0f;
        float colTypeW = 0.0f;
        float colActionX = 0.0f;
        float colActionW = 0.0f;

        D2D1_RECT_F tableBodyViewport{};
        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;

        // Centered Modal geometry (sized dynamically for activeModal_)
        D2D1_RECT_F modalRect{};
        D2D1_RECT_F modalInputRect{};
        D2D1_RECT_F modalCancelRect{};
        D2D1_RECT_F modalConfirmRect{};
    };

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const noexcept;
    D2D1_RECT_F ComputeTableRowRect(const LayoutMetrics& m, size_t visiblePos) const noexcept;
    D2D1_RECT_F ComputeRowCheckboxRect(const LayoutMetrics& m, const D2D1_RECT_F& rowRect) const noexcept;
    D2D1_RECT_F ComputeRowRestoreBtnRect(const LayoutMetrics& m, const D2D1_RECT_F& rowRect) const noexcept;
    HitResult HitTest(float x, float y, const LayoutMetrics& m) const noexcept;

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void ReleaseCachedResources() noexcept;

    void RebuildTelemetryStrings();
    void RebuildFilter();
    void ToggleSettingAt(int index);
    void PasteClipboardIntoSearch();
    void PasteClipboardIntoCreateModal();
    void SubmitCreateRestoreModal();
    void ExecuteRestoreSequenceConfirm();
    void ExecuteRestoreDefaultsConfirm();

    void RenderElevatedCard(const UiResources& ui, const D2D1_RECT_F& rect, float radius) const noexcept;
    void RenderLeftColumnCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderLeftSubTabApp(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderLeftSubTabTheme(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderLeftSubTabProfileSystem(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderLeftSubTabLogs(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderLeftSubTabUpdates(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderLeftSubTabLicense(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderLeftSubTabBugFixed(const UiResources& ui, const LayoutMetrics& m) const;
    void FormatAndSetLicenseKeyInput(const std::wstring& raw);
    void PasteClipboardIntoLicenseKey();
    void OpenCustomColorDialog(int roleIdx = 2);
    void RenderRestorePointsCard(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderRestoreTable(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderScrollbar(const UiResources& ui,
                         const D2D1_RECT_F& thumbRect,
                         float maxScroll,
                         bool dragging,
                         bool hovered) const;
    void RenderActiveModal(const UiResources& ui, const D2D1_RECT_F& bounds, const LayoutMetrics& m) const;
    void RenderCreateRestoreModal(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderConfirmRestoreModal(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderConfirmDefaultsModal(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderVssOrphanInfoModal(const UiResources& ui, const LayoutMetrics& m) const;

    int leftSubTab_ = 0;

    std::wstring licenseKeyInput_;
    bool licenseKeyFocused_ = false;
    std::wstring licenseNoticeText_;
    bool licenseNoticeShown_ = false;

    AppSettingsRecord settings_{};
    bool expertMode_ = false;
    AuthSession authSession_{};

    HardwareSnapshot hw_{};
    SystemDriveSpace drive_{};
    std::wstring osBuildNumber_;
    std::wstring vssStorageSummary_ = L"Đang kiểm tra...";
    std::array<std::wstring, kTelemetryCount> telemetryValues_{};

    std::vector<std::wstring> logLines_;
    SmoothScrollController logScroll_;
    bool draggingLogScrollbar_ = false;
    float logScrollbarDragOffsetY_ = 0.0f;

    std::vector<RestorePointEntry> restorePoints_;
    std::vector<std::wstring> lowerDescriptions_;
    std::vector<std::wstring> lowerTimes_;
    std::vector<size_t> filteredIndices_;
    std::unordered_set<uint32_t> selectedSeqs_;

    std::wstring searchQuery_;
    bool searchFocused_ = false;

    bool loadingList_ = false;
    bool creatingPoint_ = false;
    bool deletingPoints_ = false;
    bool cleaningTemp_ = false;
    bool repairingVss_ = false;
    bool profileBusy_ = false;

    bool updateAutoCheck_ = true;
    std::wstring updateStatusText_ = L"Đang ở phiên bản mới nhất";
    bool updateAvailable_ = false;
    bool updateChecking_ = false;
    bool updateUnconfigured_ = false;

    std::vector<FileSafetyEntry> fileSafetyEntries_;
    bool fileSafetyLoading_ = false;
    bool fileSafetyLoadedOnce_ = false;
    bool defenderScanning_ = false;
    bool defenderLastOk_ = true;
    std::wstring defenderScanStatus_;

    ActiveModal activeModal_ = ActiveModal::None;
    std::wstring createNameInput_;
    bool createSelectAll_ = false;
    float caretBlinkElapsed_ = 0.0f;
    bool caretVisible_ = true;
    RestorePointEntry pendingRestoreEntry_{};

    SmoothScrollController scroll_;
    bool draggingScrollbar_ = false;
    float scrollbarDragOffsetY_ = 0.0f;

    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;
    float lastMouseX_ = -1.0f;
    float lastMouseY_ = -1.0f;
    HitResult hover_{};
    HitResult pressed_{};

    std::function<void(const AppSettingsRecord&)> onSettingsChanged_;
    std::function<void()> onQuickCleanTemp_;
    std::function<void()> onOpenConfigFolder_;
    std::function<void()> onRestoreAllDefaults_;
    std::function<void(const std::wstring& asciiName)> onCreateRestorePoint_;
    std::function<void()> onRepairVss_;
    std::function<void(uint32_t seqNum, const std::wstring& desc)> onRestoreToSequence_;
    std::function<void(const std::vector<uint32_t>&)> onDeleteRestorePoints_;
    std::function<void()> onLaunchRestoreUi_;
    std::function<void()> onRefreshRestorePoints_;
    std::function<void()> onExportProfile_;
    std::function<void()> onImportProfile_;
    std::function<void()> onAllocateVss10_;
    std::function<void()> onRefreshLogs_;
    std::function<void()> onClearLogsAndCache_;
    std::function<void()> onSignOut_;
    std::function<void()> onOpenLegal_;
    std::function<void(const std::wstring& message)> onShowInfoToast_;
    std::function<void()> onCheckUpdatesNow_;
    std::function<void(bool enabled)> onToggleAutoUpdate_;
    std::function<void(int presetId, uint32_t customAccentRgb, bool sparkleEnabled)> onThemeChanged_;
    std::function<void(bool)> onExpertModeChanged_;
    std::function<void()> onInspectFileSafety_;
    std::function<void(const std::string& sha256Hex)> onCopySha256_;
    std::function<void(const std::string& sha256Hex)> onOpenVirusTotal_;
    std::function<void(const std::wstring& filePath)> onScanDefenderFile_;

    // Cached device-dependent & device-independent Direct2D/DirectWrite resources
    mutable ID2D1RenderTarget* cachedRt_ = nullptr;
    mutable ID2D1StrokeStyle* roundStrokeStyle_ = nullptr;
    mutable ID2D1PathGeometry* refreshGeo_ = nullptr;
    mutable ID2D1PathGeometry* tagGeo_ = nullptr;
    mutable std::array<ID2D1PathGeometry*, kSettingCount> settingIconGeos_{};
    mutable ID2D1LinearGradientBrush* brCardBg_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtnHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryCyan_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryCyanHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brBottomFade_ = nullptr;
    mutable ID2D1LinearGradientBrush* brLogBottomFade_ = nullptr;

    mutable IDWriteTextFormat* fontTitle18Bold_ = nullptr;
    mutable IDWriteTextFormat* fontModalTitle16Bold_ = nullptr;
    mutable IDWriteTextFormat* fontCardHeader15Bold_ = nullptr;
    mutable IDWriteTextFormat* fontSection135Semi_ = nullptr;
    mutable IDWriteTextFormat* fontRow13Semi_ = nullptr;
    mutable IDWriteTextFormat* fontCardTitle125Semi_ = nullptr;
    mutable IDWriteTextFormat* fontBtn12Semi_ = nullptr;
    mutable IDWriteTextFormat* fontTblHeader115Semi_ = nullptr;
    mutable IDWriteTextFormat* fontBadge11Bold_ = nullptr;
    mutable IDWriteTextFormat* fontCardSub105_ = nullptr;
    mutable IDWriteTextFormat* fontLogMono115_ = nullptr;
};

} // namespace volt
