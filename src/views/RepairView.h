#pragma once

#include "engine/SystemRepairer.h"
#include "engine/VoltHybridVssEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

#include <array>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

namespace volt {

struct RepairRestoreCallbacks {
    std::function<void()> onRefreshPoints;
    std::function<void(const std::wstring& customName)> onCreateBackup;
    std::function<void(const std::vector<HybridRestorePoint>& targets)> onDeleteSelected;
    std::function<void(const HybridRestorePoint& target, HybridRestoreMode mode)> onStartRestore;
    std::function<void()> onCancelPendingReboot;
    std::function<void()> onQuickNetworkWifiFix;
};

class RepairView final : public ViewBase {
public:
    RepairView();
    ~RepairView() override;

    RepairView(const RepairView&) = delete;
    RepairView& operator=(const RepairView&) = delete;

    // Existing SystemRepairer callbacks & state (Mode 1)
    void SetBusyRepairId(const std::string& repairId); // empty when idle
    void SetOnRunRepair(std::function<void(const std::string& id, const std::wstring& title)> cb);

    // Wave 45 Hybrid VOLT + VSS Restore API (Mode 0 & Modals)
    void SetRestoreCallbacks(RepairRestoreCallbacks cb);
    void SetHybridRestorePoints(std::vector<HybridRestorePoint> points);
    void SetRestoreBusy(bool busy, const HybridProgressInfo& progress = {});
    void SetPendingRebootBanner(bool active, int secondsLeft = 10);
    void SetActiveMode(int mode); // 0 = Tạo khôi phục (default), 1 = Sửa lỗi hệ thống
    int  GetActiveMode() const noexcept;
    void OpenRestoreModalForPoint(const HybridRestorePoint& target);
    void OpenRestoreModalForBaselineOrLatest();
    void OpenCreateBackupModal(const std::wstring& defaultName = L"");
    bool IsModalOpen() const noexcept;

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
    static constexpr int kFilterCount = 5;
    static constexpr int kModeCount = 2;
    static constexpr int kRestoreRadioCount = 3;

    enum class ActiveModal : int {
        None = 0,
        RestoreMethod = 1,
        CreateBackup = 2
    };

    enum class HitKind : int {
        None = 0,
        // Shared top header mode switcher
        ModeTab,
        // Mode 1 (SystemRepairer) controls
        SearchBox,
        SearchClear,
        FilterPill,
        CardBody,
        CardFixBtn,
        ScrollbarThumb,
        ScrollbarTrack,
        // Mode 0 (Hybrid VOLT + VSS Restore) controls
        RebootCancelBtn,
        TableSearchBox,
        TableSearchClear,
        RefreshPointsBtn,
        QuickNetWifiBtn,
        DeleteSelectedBtn,
        CreateBackupBtn,
        TableMasterCheck,
        TableRowCheck,
        TableRowRestoreBtn,
        TableScrollbarThumb,
        TableScrollbarTrack,
        // Modal controls
        ModalScrim,
        ModalCloseBtn,
        ModalRadioCard,
        ModalCancelBtn,
        ModalConfirmBtn,
        ModalCreateInput,
        ModalCreateInputClear
    };

    struct HitTarget {
        HitKind kind = HitKind::None;
        int index = -1; // mode index, filter pill index, display slot index, row index, or radio index
        bool operator==(const HitTarget& o) const noexcept {
            return kind == o.kind && index == o.index;
        }
        bool operator!=(const HitTarget& o) const noexcept { return !(*this == o); }
    };

    struct SectionHeaderSlot {
        RepairCategory category = RepairCategory::Network;
        float contentY = 0.0f;
    };

    struct CardSlot {
        size_t catalogIndex = 0;
        float contentX = 0.0f; // relative to gridViewport.left
        float contentY = 0.0f; // relative to gridViewport.top
        float width = 0.0f;
        float height = 0.0f;
    };

    struct LayoutMetrics {
        // Shared header + 2-mode switcher
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F modeWrapRect{};
        std::array<D2D1_RECT_F, kModeCount> modePillRects{};

        // Mode 1 (SystemRepairer) layout
        D2D1_RECT_F searchRect{};
        D2D1_RECT_F searchClearRect{};
        std::array<D2D1_RECT_F, kFilterCount> filterPillRects{};
        D2D1_RECT_F filterBarRect{};
        D2D1_RECT_F gridViewport{};
        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};
        float colWidth = 0.0f;
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;
        std::vector<SectionHeaderSlot> sectionHeaders;
        std::vector<CardSlot> cards;

        // Mode 0 (Hybrid VOLT + VSS Restore) layout
        D2D1_RECT_F rebootBannerRect{};
        D2D1_RECT_F rebootCancelBtnRect{};
        D2D1_RECT_F toolbarRect{};
        D2D1_RECT_F tableSearchRect{};
        D2D1_RECT_F tableSearchClearRect{};
        D2D1_RECT_F refreshBtnRect{};
        D2D1_RECT_F quickNetWifiBtnRect{};
        D2D1_RECT_F deleteSelectedBtnRect{};
        D2D1_RECT_F createBackupBtnRect{};

        D2D1_RECT_F tableCardRect{};
        D2D1_RECT_F tableHeaderRect{};
        D2D1_RECT_F tableMasterCheckRect{};
        D2D1_RECT_F tableBodyViewport{};
        D2D1_RECT_F tableScrollTrackRect{};
        D2D1_RECT_F tableScrollThumbRect{};
        float colCheckRight = 0.0f;
        float colNameRight = 0.0f;
        float colDateRight = 0.0f;
        float colKindRight = 0.0f;
        float colActionRight = 0.0f;
        float tableContentHeight = 0.0f;
        float tableMaxScroll = 0.0f;
    };

    struct ModalMetrics {
        D2D1_RECT_F cardRect{};
        D2D1_RECT_F closeBtnRect{};
        std::array<D2D1_RECT_F, kRestoreRadioCount> radioRects{};
        D2D1_RECT_F progressAreaRect{};
        D2D1_RECT_F inputRect{};
        D2D1_RECT_F inputClearRect{};
        D2D1_RECT_F cancelBtnRect{};
        D2D1_RECT_F confirmBtnRect{};
    };

    void EnsureDeviceResources(const UiResources& ui) noexcept;
    void EnsureIndependentResources(const UiResources& ui) noexcept;
    void ReleaseDeviceResources() noexcept;
    void ReleaseIndependentResources() noexcept;

    void RebuildFilter();
    void RebuildHybridFilter();
    void RecomputeSelectedCount() noexcept;
    static std::string PointSelectionKey(const HybridRestorePoint& pt);
    size_t CountSelectedDeletablePoints() const noexcept;
    size_t CountVisibleDeletablePoints() const noexcept;
    bool IsRadioModeEnabled(int radioIdx) const noexcept;
    void CloseModal() noexcept;
    void SubmitCreateBackupModal();
    void SubmitRestoreModal();

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const;
    ModalMetrics ComputeModalLayout(const D2D1_RECT_F& bounds) const noexcept;
    D2D1_RECT_F ComputeCardScreenRect(const LayoutMetrics& m, const CardSlot& slot) const noexcept;
    D2D1_RECT_F ComputeFixBtnRect(const D2D1_RECT_F& cardRect) const noexcept;
    D2D1_RECT_F ComputeTableRowRect(const LayoutMetrics& m, size_t visibleRowIdx) const noexcept;
    D2D1_RECT_F ComputeTableRowCheckRect(const LayoutMetrics& m, const D2D1_RECT_F& rowRect) const noexcept;
    D2D1_RECT_F ComputeTableRowRestoreBtnRect(const LayoutMetrics& m, const D2D1_RECT_F& rowRect) const noexcept;

    HitTarget HitTest(float x, float y, const LayoutMetrics& m, const D2D1_RECT_F& bounds) const noexcept;
    HitTarget HitTestModal(float x, float y, const D2D1_RECT_F& bounds) const noexcept;

    void RenderHeaderAndSwitcher(const UiResources& ui, const LayoutMetrics& m) const;
    // Mode 0 renderers
    void RenderRebootBanner(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderRestoreToolbar(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderBackupTable(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderTableBottomFade(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderTableScrollbar(const UiResources& ui, const LayoutMetrics& m) const;
    // Mode 1 renderers
    void RenderFilterPillsAndSearch(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderCards(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderCardIcon(const UiResources& ui,
                        const RepairItemDef& item,
                        const D2D1_RECT_F& iconInnerR,
                        const D2D1_COLOR_F& color) const noexcept;
    void RenderBottomFade(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const;
    // Modal renderers
    void RenderActiveModal(const UiResources& ui, const D2D1_RECT_F& bounds) const;
    void RenderRestoreMethodModal(const UiResources& ui, const ModalMetrics& mm) const;
    void RenderCreateBackupModal(const UiResources& ui, const ModalMetrics& mm) const;

    void PasteClipboardIntoText(std::wstring& target, size_t maxLen);

    // Top-level mode (0 = Tạo khôi phục [default], 1 = Sửa lỗi hệ thống)
    int activeMode_ = 0;

    // Mode 1 (SystemRepairer) state
    RepairCategory activeCategory_ = RepairCategory::All;
    std::wstring searchQuery_;
    bool searchFocused_ = false;
    std::string busyRepairId_;
    std::vector<size_t> filteredCatalogIndices_;

    SmoothScrollController scroll_;
    bool draggingScrollbar_ = false;
    float dragGrabOffsetY_ = 0.0f;

    // Mode 0 (Hybrid VOLT + VSS Restore) state
    RepairRestoreCallbacks restoreCb_{};
    std::vector<HybridRestorePoint> hybridPoints_;
    std::vector<size_t> filteredHybridIndices_;
    std::unordered_set<std::string> selectedPointKeys_;
    size_t selectedDeletableCount_ = 0;
    std::wstring tableSearchQuery_;
    bool tableSearchFocused_ = false;
    bool restoreBusy_ = false;
    HybridProgressInfo restoreProgress_{};
    bool pendingRebootActive_ = false;
    int pendingRebootSeconds_ = 10;

    SmoothScrollController tableScroll_;
    bool draggingTableScrollbar_ = false;
    float tableDragGrabOffsetY_ = 0.0f;

    // Modals state
    ActiveModal activeModal_ = ActiveModal::None;
    HybridRestorePoint modalTarget_{};
    HybridRestoreMode selectedRestoreMode_ = HybridRestoreMode::FullRestoreAndReboot;
    bool modalWaitingRestoreFinish_ = false;
    std::wstring createNameInput_;
    bool createInputFocused_ = false;

    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;
    float lastMouseX_ = -1.0f;
    float lastMouseY_ = -1.0f;
    HitTarget hover_{};
    HitTarget pressed_{};

    std::function<void(const std::string& id, const std::wstring& title)> onRunRepair_;

    // Cached device-dependent D2D brushes (released in OnDiscardDeviceResources)
    ID2D1HwndRenderTarget* cachedRt_ = nullptr;
    ID2D1LinearGradientBrush* brCardBg_ = nullptr;
    ID2D1LinearGradientBrush* brBtnIce_ = nullptr;
    ID2D1LinearGradientBrush* brBtnIceHover_ = nullptr;
    ID2D1LinearGradientBrush* brBottomFade_ = nullptr;
    ID2D1LinearGradientBrush* brPrimary45_ = nullptr;
    ID2D1LinearGradientBrush* brPrimary45Hover_ = nullptr;

    // Cached device-independent D2D / DirectWrite resources
    ID2D1Factory* cachedFactory_ = nullptr;
    ID2D1StrokeStyle* strokeRound_ = nullptr;
    ID2D1PathGeometry* geoLayout4Sq_ = nullptr;
    ID2D1PathGeometry* geoRefreshArrows_ = nullptr;
    ID2D1PathGeometry* geoGear_ = nullptr;

    IDWriteFactory* cachedDw_ = nullptr;
    IDWriteTextFormat* fmtTitle22_ = nullptr;
    IDWriteTextFormat* fmtModalTitle18_ = nullptr;
    IDWriteTextFormat* fmtGroup14_ = nullptr;
    IDWriteTextFormat* fmtCardTitle135_ = nullptr;
    IDWriteTextFormat* fmtCardDesc115_ = nullptr;
    IDWriteTextFormat* fmtRadioDesc12Wrap_ = nullptr;
    IDWriteTextFormat* fmtBtn125_ = nullptr;
    IDWriteTextFormat* fmtPill11Bold_ = nullptr;
    IDWriteTextFormat* fmtTableHead12_ = nullptr;
    IDWriteInlineObject* ellipsisCardTitle_ = nullptr;
    IDWriteInlineObject* ellipsisCardDesc_ = nullptr;
};

} // namespace volt
