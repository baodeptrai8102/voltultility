#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <functional>
#include <string>
#include <vector>

#include "engine/DuplicateFinderEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

struct DuplicateFinderSubViewCallbacks {
    std::function<void(const std::wstring& msg, bool isError)> onToast;
};

class DuplicateFinderSubView final : public ViewBase {
public:
    DuplicateFinderSubView();
    ~DuplicateFinderSubView() override;

    DuplicateFinderSubView(const DuplicateFinderSubView&) = delete;
    DuplicateFinderSubView& operator=(const DuplicateFinderSubView&) = delete;

    void SetCallbacks(DuplicateFinderSubViewCallbacks cb);
    void SyncFromEngine();

    void Render(const UiResources& ui, const D2D1_RECT_F& contentBounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds) override;
    bool OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds) override;
    void OnDeactivate() override;
    void OnDiscardDeviceResources() noexcept override;
    bool WantsHandCursor() const noexcept override;
    bool UpdateAnimation(float dtSeconds) override;
    bool NeedsAnimation() const noexcept override;

private:
    enum class HitKind : int {
        None = 0,
        TabDuplicates,
        TabLargeFiles,
        DriveChip,
        PickFolderBtn,
        ThresholdChip,
        ScanBtn,
        CancelBtn,
        SafeSelectBtn,
        ClearSelBtn,
        DeleteBtn,
        DupRowCheck,
        DupRowOpen,
        LargeRowCheck,
        LargeRowOpen
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int index = -1;
        int subIndex = -1;
        bool operator==(const HitResult& o) const noexcept {
            return kind == o.kind && index == o.index && subIndex == o.subIndex;
        }
        bool operator!=(const HitResult& o) const noexcept { return !(*this == o); }
    };

    struct RowEntry {
        bool isHeader = false;
        int clusterIdx = -1;
        int fileIdx = -1;
        D2D1_RECT_F rect{};
        D2D1_RECT_F openBtn{};
    };

    struct Layout {
        D2D1_RECT_F headerIconBox{};
        D2D1_RECT_F headerTitle{};
        D2D1_RECT_F headerSub{};
        D2D1_RECT_F tabBar{};
        D2D1_RECT_F tabDuplicates{};
        D2D1_RECT_F tabLargeFiles{};

        D2D1_RECT_F controlCard{};
        std::vector<D2D1_RECT_F> driveChips;
        D2D1_RECT_F pickFolderBtn{};
        std::vector<D2D1_RECT_F> thresholdChips;
        D2D1_RECT_F scanBtn{};
        D2D1_RECT_F cancelBtn{};
        D2D1_RECT_F progressTrack{};

        D2D1_RECT_F listToolbar{};
        D2D1_RECT_F safeSelectBtn{};
        D2D1_RECT_F clearSelBtn{};
        D2D1_RECT_F deleteBtn{};
        D2D1_RECT_F listViewport{};
        std::vector<RowEntry> rows;
        float contentHeight = 0.0f;
    };

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void ReleaseCachedResources() noexcept;
    Layout ComputeLayout(const D2D1_RECT_F& bounds) const;
    HitResult HitTest(float x, float y, const Layout& lo) const;
    void PickScanFolder();
    void RevealInExplorer(const std::wstring& fullPath) const;
    void TriggerTabSwitch(int nextTab);
    size_t CountSelectedItems() const noexcept;

    DuplicateFinderSubViewCallbacks cb_;
    DuplicateFinderSnapshot snap_;
    std::vector<std::wstring> drives_;
    uint64_t lastToastSeq_ = 0;
    int activeTab_ = 0; // 0 = Tệp trùng lặp, 1 = Tệp dung lượng lớn
    int dupSizeChoice_ = 0;   // 0=1MB, 1=10MB, 2=50MB
    int largeSizeChoice_ = 0; // 0=100MB, 1=500MB, 2=1GB

    float tabAnimPos_ = 0.0f;
    float tabAnimStart_ = 0.0f;
    float tabAnimTarget_ = 0.0f;
    float tabAnimElapsed_ = 0.0f;
    bool tabAnimating_ = false;
    float revealElapsed_ = 1.0f;
    bool revealing_ = false;

    SmoothScrollController scroll_;
    HitResult hover_{};
    HitResult pressed_{};
    D2D1_RECT_F lastBounds_{};

    mutable ID2D1RenderTarget* cachedRt_ = nullptr;
    mutable ID2D1LinearGradientBrush* cardGradBrush_ = nullptr;
    mutable ID2D1LinearGradientBrush* ctaGradBrush_ = nullptr;
    mutable IDWriteTextFormat* fontTitle_ = nullptr;
    mutable IDWriteTextFormat* fontBody_ = nullptr;
    mutable IDWriteTextFormat* fontBodySemi_ = nullptr;
    mutable IDWriteTextFormat* fontSmall_ = nullptr;
    mutable IDWriteTextFormat* fontSmallSemi_ = nullptr;
};

} // namespace volt
