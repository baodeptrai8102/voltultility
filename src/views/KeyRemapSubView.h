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

#include "engine/KeyRemapEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

struct KeyRemapSubViewCallbacks {
    std::function<void(const std::wstring& msg, bool isError)> onToast;
};

class KeyRemapSubView final : public ViewBase {
public:
    KeyRemapSubView();
    ~KeyRemapSubView() override;

    KeyRemapSubView(const KeyRemapSubView&) = delete;
    KeyRemapSubView& operator=(const KeyRemapSubView&) = delete;

    void SetCallbacks(KeyRemapSubViewCallbacks cb);
    void ReloadFromWindows();
    bool IsCapturingKey() const noexcept { return captureMode_ != CaptureMode::None; }
    bool HandleCapturedKey(int64_t lParam, uint32_t vkCode);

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
    enum class CaptureMode : int {
        None = 0,
        Source,
        Target
    };

    enum class PickerOpen : int {
        None = 0,
        Source,
        Target
    };

    enum class HitKind : int {
        None = 0,
        PresetCard,
        SourceDropdown,
        TargetDropdown,
        CaptureSourceBtn,
        CaptureTargetBtn,
        AddRuleBtn,
        DeleteRuleBtn,
        ApplyBtn,
        RestoreBtn,
        ReloadBtn,
        PickerOption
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
        D2D1_RECT_F noticeBanner{};
        D2D1_RECT_F actionBar{};
        D2D1_RECT_F applyBtn{};
        D2D1_RECT_F restoreBtn{};
        D2D1_RECT_F reloadBtn{};
        D2D1_RECT_F statusText{};
        D2D1_RECT_F contentViewport{};
    };

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void ReleaseCachedResources() noexcept;
    Layout ComputeLayout(const D2D1_RECT_F& bounds) const noexcept;
    float ComputeContentHeight(float innerW) const noexcept;
    void AddOrReplaceRule(uint16_t src, uint16_t dst);
    HitResult HitTest(float x, float y, const D2D1_RECT_F& bounds) const noexcept;

    KeyRemapSubViewCallbacks cb_{};
    SmoothScrollController scroll_{};
    std::vector<KeyRemapRule> rules_;
    std::vector<KeyRemapRule> appliedRules_;
    bool loaded_ = false;
    bool hasPendingChanges_ = false;
    bool regExisted_ = false;
    std::wstring statusMsg_;
    bool statusIsError_ = false;

    uint16_t selectedSourceScan_ = 0x003A; // Caps Lock
    uint16_t selectedTargetScan_ = 0x001D; // Left Ctrl
    CaptureMode captureMode_ = CaptureMode::None;
    PickerOpen pickerOpen_ = PickerOpen::None;
    SmoothScrollController pickerScroll_{};
    D2D1_RECT_F lastPickerPopup_{};
    D2D1_RECT_F lastBounds_{};

    HitResult hover_{};
    HitResult pressed_{};
    float revealTimer_ = 0.0f;
    bool revealDone_ = false;

    mutable IDWriteTextFormat* fontTitle_ = nullptr;
    mutable IDWriteTextFormat* fontSection_ = nullptr;
    mutable IDWriteTextFormat* fontBody_ = nullptr;
    mutable IDWriteTextFormat* fontSmall_ = nullptr;
    mutable IDWriteTextFormat* fontBadge_ = nullptr;
    mutable ID2D1LinearGradientBrush* primaryGrad_ = nullptr;
    mutable ID2D1StrokeStyle* roundStroke_ = nullptr;
};

} // namespace volt
