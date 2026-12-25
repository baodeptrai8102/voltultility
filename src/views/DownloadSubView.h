#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "engine/FastDownloadEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

struct DownloadSubViewCallbacks {
    std::function<void(const std::wstring& url, const std::wstring& saveDir, int threads)> onStartDownload;
    std::function<void(uint64_t id)> onPause;
    std::function<void(uint64_t id)> onResume;
    std::function<void(uint64_t id)> onCancelRemove;
    std::function<void()> onClearCompleted;
    std::function<void(const std::wstring& dir)> onSaveDirChanged;
    std::function<void(const std::wstring& msg, bool isError)> onToast;
};

class DownloadSubView final : public ViewBase {
public:
    DownloadSubView();
    ~DownloadSubView() override;

    DownloadSubView(const DownloadSubView&) = delete;
    DownloadSubView& operator=(const DownloadSubView&) = delete;

    void SetCallbacks(DownloadSubViewCallbacks cb);
    void SetSaveDir(const std::wstring& dir);
    void SetTasks(std::vector<DownloadTaskSnapshot> tasks);

    bool HasFocusedInput() const noexcept { return urlFocused_; }
    bool BlurFocusedInput() noexcept;

    void Render(const UiResources& ui, const D2D1_RECT_F& contentBounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds) override;
    bool OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds) override;
    bool OnChar(wchar_t ch) override;
    bool OnKeyDown(WPARAM vk) override;
    void OnDeactivate() override;
    void OnDiscardDeviceResources() noexcept override;
    bool WantsHandCursor() const noexcept override;
    bool HasFocusedSearch() const noexcept override { return HasFocusedInput(); }
    bool BlurFocusedSearch() noexcept override { return BlurFocusedInput(); }
    bool UpdateAnimation(float dtSeconds) override;
    bool NeedsAnimation() const noexcept override;

private:
    enum class HitKind : int {
        None = 0,
        UrlBox,
        PasteBtn,
        ClearUrlBtn,
        PickFolderBtn,
        Threads8Btn,
        Threads16Btn,
        StartBtn,
        ClearDoneBtn,
        TaskPauseResume,
        TaskCancelRemove,
        TaskOpenFile,
        TaskOpenFolder
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int index = -1;
        bool operator==(const HitResult& r) const noexcept { return kind == r.kind && index == r.index; }
        bool operator!=(const HitResult& r) const noexcept { return !(*this == r); }
    };

    struct TaskRowRects {
        D2D1_RECT_F card{};
        D2D1_RECT_F pauseResumeBtn{};
        D2D1_RECT_F cancelBtn{};
        D2D1_RECT_F openFileBtn{};
        D2D1_RECT_F openFolderBtn{};
    };

    struct Layout {
        D2D1_RECT_F headerIconBox{};
        D2D1_RECT_F headerTitleRect{};
        D2D1_RECT_F headerBadgeRect{};
        D2D1_RECT_F headerSubRect{};
        D2D1_RECT_F statsChipRect{};

        D2D1_RECT_F topCard{};
        D2D1_RECT_F urlBox{};
        D2D1_RECT_F clearUrlBtn{};
        D2D1_RECT_F pasteBtn{};
        D2D1_RECT_F folderBox{};
        D2D1_RECT_F pickFolderBtn{};
        D2D1_RECT_F segWrap{};
        D2D1_RECT_F threads8Btn{};
        D2D1_RECT_F threads16Btn{};
        D2D1_RECT_F startBtn{};

        D2D1_RECT_F listHeaderRect{};
        D2D1_RECT_F clearDoneBtn{};
        D2D1_RECT_F listClipRect{};
        D2D1_RECT_F emptyCardRect{};
        std::vector<TaskRowRects> rows;
        float contentHeight = 0.0f;
    };

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void ReleaseCachedResources() noexcept;

    Layout ComputeLayout(const D2D1_RECT_F& bounds) const;
    HitResult HitTest(float x, float y, const Layout& lo) const;
    void PasteFromClipboard();
    void PickSaveFolder();
    void OpenPathShell(const std::wstring& path, bool selectInFolder) const;
    void TriggerStart();

    DownloadSubViewCallbacks cb_;
    std::wstring urlText_;
    std::wstring saveDir_;
    int selectedThreads_ = 8;
    bool urlFocused_ = false;
    std::vector<DownloadTaskSnapshot> tasks_;

    SmoothScrollController scroll_;
    HitResult hover_{};
    HitResult pressed_{};
    D2D1_RECT_F lastBounds_{};

    // Cached D2D / DWrite resources (ZERO PushLayer, ZERO per-frame allocations)
    mutable ID2D1RenderTarget* cachedRt_ = nullptr;
    mutable ID2D1StrokeStyle* roundStroke_ = nullptr;
    mutable ID2D1LinearGradientBrush* cardGradBrush_ = nullptr;
    mutable ID2D1LinearGradientBrush* ctaGradBrush_ = nullptr;
    mutable ID2D1LinearGradientBrush* ctaHoverBrush_ = nullptr;
    mutable IDWriteTextFormat* fontTitle_ = nullptr;
    mutable IDWriteTextFormat* fontBody_ = nullptr;
    mutable IDWriteTextFormat* fontBodySemi_ = nullptr;
    mutable IDWriteTextFormat* fontSmall_ = nullptr;
    mutable IDWriteTextFormat* fontSmallSemi_ = nullptr;
    mutable IDWriteTextFormat* fontBadge_ = nullptr;
};

} // namespace volt
