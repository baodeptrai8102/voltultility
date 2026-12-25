#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "engine/PartitionEngine.h"
#include "views/ViewBase.h"

namespace volt {

struct PartitionViewCallbacks {
    std::function<void()> onRescanDisks;
    std::function<void(std::vector<PendingPartitionOp>)> onExecuteQueue;
    std::function<void(wchar_t driveLetter, bool isSsd)> onCleanAndTrim;
    std::function<void(int diskIndex, int partitionNumber, wchar_t driveLetter, std::wstring fsType, std::wstring label)> onFormatPartition;
    std::function<void(int diskIndex, int partitionNumber, wchar_t oldLetter, wchar_t newLetter)> onChangeDriveLetter;
    std::function<void(wchar_t driveLetter, bool fixErrors)> onRunChkdsk;
};

class PartitionView final : public ViewBase {
public:
    PartitionView();
    ~PartitionView() override;

    void SetCallbacks(PartitionViewCallbacks cbs);
    void SetDisks(const std::vector<PhysicalDiskInfo>& disks);
    void SetBusy(bool busy, const std::wstring& statusText = L"");
    void ClearQueueAfterApply();
    void OpenSplitModalForSelected();
    bool IsModalOpen() const noexcept;

    // ViewBase overrides
    void Render(const UiResources& ui, const D2D1_RECT_F& bounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseWheel(float delta, const D2D1_RECT_F& bounds) override;
    bool OnRightClick(float x, float y, const D2D1_RECT_F& bounds);
    bool OnChar(wchar_t ch) override;
    bool OnKeyDown(WPARAM vk) override;
    void OnDeactivate() override;
    void OnDiscardDeviceResources() noexcept override;
    bool WantsHandCursor() const noexcept override;
    UiCursor GetDesiredCursor() const noexcept override;

    void DiscardDeviceResources() noexcept { OnDiscardDeviceResources(); }

private:
    static constexpr int kMaxDiskSwitchPills = 6;
    static constexpr int kMaxLetterPills = 12;
    static constexpr int kQuickChipCount = 3;
    static constexpr int kContextMenuItemCount = 15;

    enum class ModalKind : int {
        None = 0,
        Split = 1,
        Create = 2,
        Merge = 3,
        Rename = 4,
        ConfirmApply = 5,
        Format = 6,
        ChangeLetter = 7,
        Properties = 8
    };

    enum class HitKind : int {
        None = 0,
        DiskPill,
        BtnUndo,
        BtnRedo,
        BtnClearQueue,
        BtnApplyQueue,
        BtnSplitOrCreate,
        BtnMerge,
        BtnRename,
        BtnCleanTrim,
        BtnRescan,
        MapSegment,
        TableRow,
        CtxMenuItem,
        ModalClose,
        ModalCancel,
        ModalConfirm,
        ModalSlider,
        ModalLetterPill,
        ModalQuickChip,
        ModalFsChip,
        ModalInputBox,
        ModalScrim
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int index = -1;
    };

    struct ToolbarEnableState {
        bool canUndo = false;
        bool canRedo = false;
        bool canClear = false;
        bool canApply = false;
        bool isCreateMode = false;
        bool canSplitOrCreate = false;
        bool canMerge = false;
        bool canRename = false;
        bool canCleanTrim = false;
        bool canRescan = true;
    };

    struct LayoutMetrics {
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F countPillRect{};
        int diskPillCount = 0;
        std::array<D2D1_RECT_F, kMaxDiskSwitchPills> diskPillRects{};

        D2D1_RECT_F toolbarCard{};
        D2D1_RECT_F btnUndo{};
        D2D1_RECT_F btnRedo{};
        D2D1_RECT_F btnClear{};
        D2D1_RECT_F btnApply{};
        float toolbarDividerX = 0.0f;
        D2D1_RECT_F btnSplitOrCreate{};
        D2D1_RECT_F btnMerge{};
        D2D1_RECT_F btnRename{};
        D2D1_RECT_F btnCleanTrim{};
        D2D1_RECT_F btnRescan{};

        D2D1_RECT_F mapCard{};
        D2D1_RECT_F mapBarRect{};
        std::vector<D2D1_RECT_F> mapSegRects;

        D2D1_RECT_F tableCard{};
        D2D1_RECT_F tableHeaderRect{};
        D2D1_RECT_F tableBodyRect{};
        float tableRowHeight = 46.0f;
        float tableMaxScroll = 0.0f;

        D2D1_RECT_F ctxMenuRect{};
        std::array<D2D1_RECT_F, kContextMenuItemCount> ctxItemRects{};

        // Active modal rects (valid when modalKind_ != ModalKind::None)
        D2D1_RECT_F modalCard{};
        D2D1_RECT_F modalCloseBtn{};
        D2D1_RECT_F modalCancelBtn{};
        D2D1_RECT_F modalConfirmBtn{};
        D2D1_RECT_F modalSliderTrack{};
        D2D1_RECT_F modalSliderHitRect{};
        D2D1_RECT_F modalInputRect{};
        int modalLetterCount = 0;
        std::array<D2D1_RECT_F, kMaxLetterPills> modalLetterRects{};
        std::array<D2D1_RECT_F, kQuickChipCount> modalQuickChipRects{};
        std::array<D2D1_RECT_F, kQuickChipCount> modalFsChipRects{};
        D2D1_RECT_F modalListRect{};
    };

    void RebuildPreviewDisk();
    void ClampSelection();
    ToolbarEnableState EvaluateToolbarState() const noexcept;
    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const;
    HitResult HitTest(float x, float y, const LayoutMetrics& m) const noexcept;

    void OpenSplitModal();
    void OpenCreateModal();
    void OpenMergeModal();
    void OpenRenameModal();
    void OpenFormatModal();
    void OpenChangeLetterModal();
    void OpenPropertiesModal();
    void OpenConfirmApplyModal();
    void CloseModal();
    void CloseContextMenu() noexcept;
    void ExecuteContextMenuItem(int idx);
    void ExecuteAdvAction(int idx);
    void SubmitActiveModal();
    bool IsRenameLabelValid() const noexcept;
    void UpdateSliderFromMouseX(float x, const D2D1_RECT_F& trackRect);

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void ReleaseCachedResources() noexcept;

    void RenderHeader(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderToolbar(const UiResources& ui, const LayoutMetrics& m, const ToolbarEnableState& en) const;
    void RenderDiskMap(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderDetailsTable(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderContextMenu(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderModal(const UiResources& ui, const LayoutMetrics& m, const D2D1_RECT_F& bounds) const;

    PartitionViewCallbacks cbs_{};
    std::vector<PhysicalDiskInfo> disks_;
    PhysicalDiskInfo previewDisk_{};
    bool hasDisk_ = false;
    size_t selectedDiskIdx_ = 0;
    size_t selectedSegIdx_ = 0;

    PendingOperationQueue queue_;
    bool busy_ = false;
    std::wstring busyText_;

    float tableScrollY_ = 0.0f;
    float modalListScrollY_ = 0.0f;

    // Modal interactive state
    ModalKind modalKind_ = ModalKind::None;
    bool sliderDragging_ = false;
    uint64_t modalMinMB_ = 100ULL;
    uint64_t modalMaxMB_ = 100ULL;
    uint64_t modalSizeMB_ = 100ULL;
    uint64_t modalSourceOrigBytes_ = 0;
    uint64_t modalMergeAvailMB_ = 0;
    wchar_t modalTargetDrive_ = 0;
    uint32_t modalTargetPartNum_ = 0;
    uint64_t modalTargetOffset_ = 0;
    std::wstring modalTargetFs_;
    std::wstring modalFormatFs_ = L"NTFS";
    std::wstring modalOrigLabel_;
    std::wstring modalLabel_;
    wchar_t modalDriveLetter_ = 0;
    std::vector<wchar_t> modalAvailLetters_;
    std::wstring modalGuardHint_;
    PartitionSegment modalPropsSeg_{};

    // Right-click context menu state
    bool ctxMenuOpen_ = false;
    float ctxMenuX_ = 0.0f;
    float ctxMenuY_ = 0.0f;

    HitResult hover_{};
    HitResult pressed_{};

    // Cached D2D / DWrite resources (ZERO per-frame allocations!)
    mutable ID2D1RenderTarget* cachedRt_ = nullptr;
    mutable bool brushesReady_ = false;
    mutable ID2D1StrokeStyle* roundStrokeStyle_ = nullptr;
    mutable ID2D1StrokeStyle* dashedStrokeStyle_ = nullptr;

    mutable IDWriteTextFormat* fontHeader20Bold_ = nullptr;
    mutable IDWriteTextFormat* fontCardHead14Bold_ = nullptr;
    mutable IDWriteTextFormat* fontBtn12Semi_ = nullptr;
    mutable IDWriteTextFormat* fontRow125Med_ = nullptr;
    mutable IDWriteTextFormat* fontMicro105_ = nullptr;

    mutable ID2D1LinearGradientBrush* brCardBg_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryBtnHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryBtnPress_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtnHover_ = nullptr;
};

} // namespace volt
