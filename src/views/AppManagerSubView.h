#pragma once

#include "engine/AppManagerEngine.h"
#include "engine/IconBitmapCache.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

#include <d2d1.h>
#include <dwrite.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace volt {

struct AppManagerSubViewCallbacks {
    std::function<void()> onRefresh;
    std::function<void(const InstalledAppEntry&)> onUninstallApp;
    std::function<void(const InstalledAppEntry&)> onOpenFolder;
};

class AppManagerSubView final : public ViewBase {
public:
    AppManagerSubView() = default;
    ~AppManagerSubView() override;

    AppManagerSubView(const AppManagerSubView&) = delete;
    AppManagerSubView& operator=(const AppManagerSubView&) = delete;

    void SetCallbacks(AppManagerSubViewCallbacks cb);
    void SetIconCache(IconBitmapCache* iconCache) noexcept;
    void ClearIconBitmaps() noexcept;
    void SetApps(std::vector<InstalledAppEntry> apps);
    void SetBusy(bool scanning, bool uninstalling);
    bool IsModalOpen() const noexcept { return modalOpen_; }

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
    enum class HitKind {
        None = 0,
        SearchBox,
        SearchClear,
        BtnRefresh,
        SortBySize,
        SortByName,
        RowFolder,
        RowUninstall,
        ScrollbarThumb,
        ModalBackdrop,
        ModalCancel,
        ModalConfirm,
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int rowIndex = -1;

        bool operator==(const HitResult& other) const noexcept {
            return kind == other.kind && rowIndex == other.rowIndex;
        }
        bool operator!=(const HitResult& other) const noexcept {
            return !(*this == other);
        }
    };

    struct LayoutMetrics {
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F searchRect{};
        D2D1_RECT_F searchClearRect{};
        D2D1_RECT_F refreshBtnRect{};
        D2D1_RECT_F sortSizeRect{};
        D2D1_RECT_F sortNameRect{};
        D2D1_RECT_F summaryRect{};
        D2D1_RECT_F listRect{};
        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};
        D2D1_RECT_F modalCardRect{};
        D2D1_RECT_F modalCancelRect{};
        D2D1_RECT_F modalConfirmRect{};
        float cardRight = 0.0f;
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;
        bool hasScrollbar = false;
    };

    struct DisplayRow {
        size_t appIndex = 0;
        std::wstring subtitle;
        std::wstring sizeText;
        bool hasFolder = false;
        IDWriteTextLayout* nameLayout = nullptr;
        IDWriteTextLayout* subLayout = nullptr;
        IDWriteTextLayout* sizeLayout = nullptr;
    };

    void RebuildFilteredRows();
    void EnsureRowLayouts(const UiResources& ui, float textAvailWidth) noexcept;
    void ReleaseRowLayouts() noexcept;
    void EnsureHeaderLayouts(const UiResources& ui, float summaryWidth) noexcept;
    void ReleaseHeaderLayouts() noexcept;
    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const noexcept;
    void ComputeRowButtons(const D2D1_RECT_F& cardRect,
                           D2D1_RECT_F& outFolderBtn,
                           D2D1_RECT_F& outUninstallBtn,
                           D2D1_RECT_F& outSizeRect) const noexcept;
    HitResult HitTest(float x, float y, const D2D1_RECT_F& bounds) const noexcept;
    void ClampScroll(const D2D1_RECT_F& bounds) noexcept;

    void EnsureCachedResources(const UiResources& ui) noexcept;
    void ReleaseCachedResources() noexcept;

    void DrawFallbackCubeIcon(const UiResources& ui, const D2D1_RECT_F& box, const D2D1_COLOR_F& color) const noexcept;
    void DrawFolderIcon(const UiResources& ui, const D2D1_RECT_F& rect, const D2D1_COLOR_F& color) const noexcept;
    void DrawRefreshIcon(const UiResources& ui, const D2D1_RECT_F& rect, const D2D1_COLOR_F& color) const noexcept;
    void DrawModal(const UiResources& ui, const LayoutMetrics& lm, const D2D1_RECT_F& bounds) const noexcept;

    AppManagerSubViewCallbacks callbacks_{};
    IconBitmapCache* iconCache_ = nullptr;

    std::vector<InstalledAppEntry> apps_;
    std::vector<DisplayRow> filteredRows_;
    uint64_t totalEstimatedBytes_ = 0;
    std::wstring totalSizeLabel_;
    std::wstring appCountPillText_;

    std::wstring searchQuery_;
    bool searchFocused_ = false;
    bool searchAllSelected_ = false;
    bool sortBySize_ = true;

    bool scanning_ = false;
    bool uninstalling_ = false;

    bool modalOpen_ = false;
    InstalledAppEntry pendingApp_{};

    SmoothScrollController scroll_{};
    bool draggingScrollbar_ = false;
    float dragStartMouseY_ = 0.0f;
    float dragStartScrollY_ = 0.0f;

    HitResult hover_{};
    HitResult pressed_{};

    // Cached D2D / DWrite device resources (ZERO per-frame allocations)
    ID2D1HwndRenderTarget* cachedRt_ = nullptr;
    ID2D1StrokeStyle* roundStroke_ = nullptr;
    ID2D1PathGeometry* refreshArrowGeo_ = nullptr;
    ID2D1PathGeometry* folderIconGeo_ = nullptr;
    ID2D1PathGeometry* cubeIconGeo_ = nullptr;
    ID2D1LinearGradientBrush* bottomFadeBrush_ = nullptr;
    IDWriteTextFormat* fontTitle20Bold_ = nullptr;
    IDWriteTextFormat* fontRowNameSemi_ = nullptr;
    IDWriteTextFormat* fontRowSub_ = nullptr;
    IDWriteTextFormat* fontBtnSemi_ = nullptr;
    IDWriteTextFormat* fontModalTitle_ = nullptr;
    IDWriteInlineObject* ellipsisName_ = nullptr;
    IDWriteInlineObject* ellipsisSub_ = nullptr;
    IDWriteInlineObject* ellipsisModal_ = nullptr;
    IDWriteTextLayout* uninstallBtnLayout_ = nullptr;
    IDWriteTextLayout* headerTitleLayout_ = nullptr;
    IDWriteTextLayout* countPillLayout_ = nullptr;
    IDWriteTextLayout* totalSizeLayout_ = nullptr;
    float cachedHeaderTitleW_ = 0.0f;
    float cachedCountPillW_ = 0.0f;
    float cachedRefTextW_ = 0.0f;
    float cachedScanTextW_ = 0.0f;
    float cachedSummaryW_ = -1.0f;
    float cachedRowTextWidth_ = -1.0f;
    bool headerLayoutsDirty_ = true;
    bool rowLayoutsDirty_ = true;
    bool iconsNeedCommit_ = true;
};

} // namespace volt
