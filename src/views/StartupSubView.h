#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d2d1.h>
#include <dwrite.h>
#include <windows.h>

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "engine/IconBitmapCache.h"
#include "engine/StartupManagerEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

struct StartupSubViewCallbacks {
    std::function<void()> onRefresh;
    std::function<void(const StartupItemEntry&, bool)> onToggleEnabled;
    std::function<void(const StartupItemEntry&)> onOpenLocation;
    std::function<void(const StartupItemEntry&)> onDeleteItem;
};

// SubView for Tab 3 (Tối ưu hóa -> Khởi động):
// - Task-Manager-synced Startup Manager across all 5 Windows startup sources
// - VOLT AERO-TECH Ice-White & Soft Sky-Blue styling, ZERO PushLayer, ZERO lightning icons
// - Real WIC ID2D1Bitmap app icons via IconBitmapCache with strict viewport culling
// - 180ms EaseOutCubic toggle switches + SmoothScrollController -> 0.0% CPU idle when settled
class StartupSubView {
public:
    StartupSubView() = default;
    ~StartupSubView() noexcept;

    StartupSubView(const StartupSubView&) = delete;
    StartupSubView& operator=(const StartupSubView&) = delete;

    void SetCallbacks(StartupSubViewCallbacks cb) noexcept;
    void SetIconCache(IconBitmapCache* cache) noexcept;
    void ClearIconBitmaps() noexcept;
    void SetItems(std::vector<StartupItemEntry> items);
    void SetBusy(bool scanning) noexcept;
    bool IsModalOpen() const noexcept { return deleteModalOpen_; }
    bool IsSearchFocused() const noexcept { return searchFocused_; }

    void Render(const UiResources& ui, const D2D1_RECT_F& contentBounds);
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds);
    bool OnChar(wchar_t ch);
    bool OnKeyDown(WPARAM vk);
    void OnDeactivate();
    void OnDiscardDeviceResources() noexcept;
    bool WantsHandCursor() const noexcept;
    UiCursor GetDesiredCursor() const noexcept;
    bool HasFocusedSearch() const noexcept;
    bool BlurFocusedSearch() noexcept;
    bool UpdateAnimation(float dtSeconds);
    bool NeedsAnimation() const noexcept;

private:
    enum class HoverKind : int {
        None = 0,
        SearchBox,
        SearchClear,
        RefreshBtn,
        RowCard,
        RowToggle,
        RowOpenLoc,
        RowDelete,
        ScrollThumb,
        ModalCancel,
        ModalConfirm
    };

    struct LayoutMetrics {
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F searchRect{};
        D2D1_RECT_F searchClearRect{};
        D2D1_RECT_F refreshBtnRect{};
        D2D1_RECT_F viewportRect{};
        D2D1_RECT_F scrollTrackRect{};
        D2D1_RECT_F scrollThumbRect{};
        float cardLeft = 0.0f;
        float cardRight = 0.0f;
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;
        bool hasScrollbar = false;
    };

    struct RowButtonRects {
        D2D1_RECT_F cardRect{};
        D2D1_RECT_F iconBoxRect{};
        D2D1_RECT_F toggleRect{};
        D2D1_RECT_F openLocRect{};
        D2D1_RECT_F deleteRect{};
    };

    struct ModalRects {
        D2D1_RECT_F cardRect{};
        D2D1_RECT_F cancelRect{};
        D2D1_RECT_F confirmRect{};
    };

    struct ToggleAnimState {
        float currentT = 0.0f;
        float startT = 0.0f;
        float targetT = 0.0f;
        float elapsedSec = 0.18f;
        bool animating = false;
    };

    struct CachedRow {
        size_t itemIndex = 0;
        bool isProtected = false;
        bool hasLocation = false;
        const wchar_t* srcLabel = L"";
        std::wstring pathLine;
        float actualTitleW = 0.0f;
        float srcPillW = 0.0f;
        float shieldPillW = 0.0f;
        bool showPills = false;
        IDWriteTextLayout* nameLayout = nullptr;
        IDWriteTextLayout* pathLayout = nullptr;
    };

    static constexpr float kHeaderHeight     = 84.0f;
    static constexpr float kRowHeight        = 62.0f;
    static constexpr float kRowGap           = 8.0f;
    static constexpr float kListTopPad       = 4.0f;
    static constexpr float kListBottomPad    = 12.0f;
    static constexpr float kToggleAnimDurSec = 0.18f;
    static constexpr float kScrollbarHitW    = 14.0f;

    void RebuildFilteredIndices();
    void EnsureHeaderLayouts(const UiResources& ui) noexcept;
    void ReleaseHeaderLayouts() noexcept;
    void EnsureRowLayouts(const UiResources& ui, float textAvailWidth) noexcept;
    void ReleaseRowLayouts() noexcept;
    LayoutMetrics ComputeLayout(const D2D1_RECT_F& contentBounds) const noexcept;
    RowButtonRects ComputeRowRects(const LayoutMetrics& lm, size_t filteredPos) const noexcept;
    ModalRects ComputeModalRects(const D2D1_RECT_F& contentBounds) const noexcept;

    void EnsureCachedResources(const UiResources& ui) noexcept;
    void DrawTextEllipsis(const UiResources& ui,
                          std::wstring_view text,
                          IDWriteTextFormat* format,
                          const D2D1_RECT_F& rect,
                          const D2D1_COLOR_F& color,
                          DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_LEADING,
                          DWRITE_PARAGRAPH_ALIGNMENT vAlign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER) const noexcept;

    void DrawHeader(const UiResources& ui, const LayoutMetrics& lm) const;
    void DrawStartupRow(const UiResources& ui,
                        const LayoutMetrics& lm,
                        size_t filteredPos,
                        const CachedRow& row,
                        const StartupItemEntry& item) const;
    void DrawDeleteModal(const UiResources& ui, const D2D1_RECT_F& contentBounds) const;

    void DrawRefreshIcon(const UiResources& ui, const D2D1_RECT_F& rect, const D2D1_COLOR_F& color) const noexcept;
    void DrawFolderIcon(const UiResources& ui, const D2D1_RECT_F& rect, const D2D1_COLOR_F& color) const noexcept;
    void DrawTrashIcon(const UiResources& ui, const D2D1_RECT_F& rect, const D2D1_COLOR_F& color) const noexcept;
    void DrawFallbackAppIcon(const UiResources& ui, const D2D1_RECT_F& rect, const D2D1_COLOR_F& color) const noexcept;
    void DrawAnimatedToggle(const UiResources& ui,
                            const D2D1_RECT_F& rect,
                            float t,
                            bool hovered,
                            bool enabled) const noexcept;
    void DrawTechBrackets(const UiResources& ui,
                          const D2D1_RECT_F& rect,
                          const D2D1_COLOR_F& color) const noexcept;

    float GetToggleProgress(const StartupItemEntry& item) const noexcept;
    void StartToggleAnim(const std::wstring& id, bool targetEnabled);
    void PasteFromClipboard();

    StartupSubViewCallbacks callbacks_{};
    IconBitmapCache* iconCache_ = nullptr;

    std::vector<StartupItemEntry> items_;
    std::vector<CachedRow> filteredRows_;
    int enabledCount_ = 0;
    int disabledCount_ = 0;
    bool busy_ = false;

    std::wstring searchQuery_;
    bool searchFocused_ = false;
    bool searchSelectAll_ = false;

    SmoothScrollController scroll_;
    bool draggingScrollbar_ = false;
    float scrollDragGrabOffsetY_ = 0.0f;

    HoverKind hoverKind_ = HoverKind::None;
    int hoveredFilteredRow_ = -1;
    bool refreshPressed_ = false;
    bool modalCancelPressed_ = false;
    bool modalConfirmPressed_ = false;

    bool deleteModalOpen_ = false;
    StartupItemEntry pendingDeleteItem_{};

    std::unordered_map<std::wstring, ToggleAnimState> toggleAnims_;

    // Cached device-independent D2D / DWrite helpers (ZERO per-frame allocations)
    ID2D1Factory* cachedFactory_ = nullptr;
    ID2D1HwndRenderTarget* cachedRt_ = nullptr;
    ID2D1StrokeStyle* cachedRoundStroke_ = nullptr;
    IDWriteFactory* cachedDw_ = nullptr;
    IDWriteInlineObject* cachedEllipsisSign_ = nullptr;

    // Cached header & static badge text layouts (ZERO CreateTextLayout calls inside Render!)
    IDWriteTextLayout* headerTitleLayout_ = nullptr;
    IDWriteTextLayout* onPillLayout_ = nullptr;
    IDWriteTextLayout* offPillLayout_ = nullptr;
    IDWriteTextLayout* shieldTextLayout_ = nullptr;
    IDWriteTextLayout* srcHkcuLayout_ = nullptr;
    IDWriteTextLayout* srcHklmLayout_ = nullptr;
    IDWriteTextLayout* srcFolderLayout_ = nullptr;
    float cachedHeaderTitleW_ = 0.0f;
    float cachedOnPillW_ = 0.0f;
    float cachedOffPillW_ = 0.0f;
    float cachedSrcHkcuPillW_ = 0.0f;
    float cachedSrcHklmPillW_ = 0.0f;
    float cachedSrcFolderPillW_ = 0.0f;
    float cachedShieldPillW_ = 0.0f;
    float cachedRowTextWidth_ = -1.0f;
    bool headerLayoutsDirty_ = true;
    bool rowLayoutsDirty_ = true;
    bool iconsNeedCommit_ = true;
};

} // namespace volt
