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

#include "engine/DriverBackupEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

struct DriverBackupSubViewCallbacks {
    std::function<void(const std::wstring& msg, bool isError)> onToast;
    std::function<void()> onQuickRestorePoint;
};

class DriverBackupSubView final : public ViewBase {
public:
    DriverBackupSubView();
    ~DriverBackupSubView() override;

    DriverBackupSubView(const DriverBackupSubView&) = delete;
    DriverBackupSubView& operator=(const DriverBackupSubView&) = delete;

    void SetCallbacks(DriverBackupSubViewCallbacks cb);
    void SyncFromEngine();
    void EnsureInitialScan();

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
        TabBackup,
        TabRestore,
        PickFolderBtn,
        OpenFolderBtn,
        ScanBtn,
        CancelBtn,
        SelectAllBtn,
        ClearSelBtn,
        ExportAllBtn,
        ExportSelBtn,
        ApplySelBtn,
        RestorePointBtn,
        RowCheckbox
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int index = -1;
        bool operator==(const HitResult& o) const noexcept { return kind == o.kind && index == o.index; }
        bool operator!=(const HitResult& o) const noexcept { return !(*this == o); }
    };

    struct Layout {
        D2D1_RECT_F headerIconBox{};
        D2D1_RECT_F headerTitle{};
        D2D1_RECT_F headerSub{};
        D2D1_RECT_F tabBar{};
        D2D1_RECT_F tabBackup{};
        D2D1_RECT_F tabRestore{};

        D2D1_RECT_F controlCard{};
        D2D1_RECT_F pathBox{};
        D2D1_RECT_F pickFolderBtn{};
        D2D1_RECT_F openFolderBtn{};
        D2D1_RECT_F primaryBtn{};
        D2D1_RECT_F secondaryBtn{};
        D2D1_RECT_F scanOrNoteBtn{};
        D2D1_RECT_F cancelBtn{};
        D2D1_RECT_F progressTrack{};

        D2D1_RECT_F listToolbar{};
        D2D1_RECT_F selectAllBtn{};
        D2D1_RECT_F clearSelBtn{};
        D2D1_RECT_F listViewport{};
        std::vector<D2D1_RECT_F> rowRects;
        float contentHeight = 0.0f;
    };

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void ReleaseCachedResources() noexcept;
    Layout ComputeLayout(const D2D1_RECT_F& bounds) const;
    HitResult HitTest(float x, float y, const Layout& lo) const;
    void PickFolderForActiveTab();
    void OpenFolderShell(const std::wstring& path) const;
    void TriggerTabSwitch(int nextTab);

    DriverBackupSubViewCallbacks cb_;
    DriverBackupSnapshot snap_;
    uint64_t lastToastSeq_ = 0;
    bool initialScanDone_ = false;
    int activeTab_ = 0; // 0 = Sao lưu Driver, 1 = Khôi phục / Áp dụng Driver

    // Smooth tab underline + staggered reveal animation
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
    mutable ID2D1StrokeStyle* roundStroke_ = nullptr;
    mutable ID2D1LinearGradientBrush* cardGradBrush_ = nullptr;
    mutable ID2D1LinearGradientBrush* ctaGradBrush_ = nullptr;
    mutable IDWriteTextFormat* fontTitle_ = nullptr;
    mutable IDWriteTextFormat* fontBody_ = nullptr;
    mutable IDWriteTextFormat* fontBodySemi_ = nullptr;
    mutable IDWriteTextFormat* fontSmall_ = nullptr;
    mutable IDWriteTextFormat* fontSmallSemi_ = nullptr;
};

} // namespace volt
