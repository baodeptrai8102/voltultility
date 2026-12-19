#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include "views/ViewBase.h"

#include <functional>
#include <string>

namespace volt {

enum class ConfirmRevertMode : int {
    Closed = 0,
    ConfirmRevert = 1,
    SafeModeRescue = 2,
};

// Wave 53 (VOLT v3.1) Dual-Mode Direct2D Modal Overlay:
// 1. ConfirmRevert (A4.2 Display tweaks): 15s immediate / 20s post-reboot countdown ring,
//    auto-reverts cleanly on timeout via UpdateAnimation(dt) with ZERO SetTimer polling,
//    Enter = Giữ thay đổi, Esc = Hoàn tác ngay.
// 2. SafeModeRescue (A4.4 Safe Mode / --recovery-selftest): clean rescue overlay exposing
//    ONLY "Khôi phục lớp vừa áp" and "Về gốc 100%" + offline recovery pack hint.
// ZERO PushLayer, ZERO lightning icons, ZERO hardcoded hex, 0.0% CPU idle when closed.
class ConfirmRevertModal {
public:
    ConfirmRevertModal() noexcept = default;
    ~ConfirmRevertModal() noexcept;

    ConfirmRevertModal(const ConfirmRevertModal&) = delete;
    ConfirmRevertModal& operator=(const ConfirmRevertModal&) = delete;

    void OpenConfirmRevert(const std::wstring& title,
                           const std::wstring& detail,
                           int countdownSeconds,
                           std::function<void()> onKeep,
                           std::function<void()> onRevert);

    void OpenSafeModeRescue(const std::wstring& statusText,
                            const std::wstring& recoveryFolderHint,
                            std::function<void()> onRestoreLastLayer,
                            std::function<void()> onRestoreAllOriginal);

    void SetSafeModeStatus(const std::wstring& statusText, bool busy = false);
    void Close() noexcept;

    bool IsOpen() const noexcept { return mode_ != ConfirmRevertMode::Closed; }
    ConfirmRevertMode GetMode() const noexcept { return mode_; }
    int GetRemainingSeconds() const noexcept;

    void Render(const UiResources& ui, float clientW, float clientH);
    bool OnMouseMove(float x, float y, float clientW, float clientH);
    bool OnMouseDown(float x, float y, float clientW, float clientH);
    bool OnMouseUp(float x, float y, float clientW, float clientH);
    bool OnKeyDown(WPARAM vk);
    bool UpdateAnimation(float dtSeconds);
    bool NeedsAnimation() const noexcept;
    bool WantsHandCursor() const noexcept;
    void OnDiscardDeviceResources() noexcept;

private:
    enum class HitKind : int {
        None = 0,
        BtnPrimary,   // ConfirmRevert: Giữ thay đổi | SafeMode: Khôi phục lớp vừa áp
        BtnSecondary, // ConfirmRevert: Hoàn tác ngay | SafeMode: Về gốc 100%
    };

    struct LayoutMetrics {
        D2D1_RECT_F fullRect{};
        D2D1_RECT_F cardRect{};
        D2D1_POINT_2F ringCenter{};
        float ringRadius = 38.0f;
        D2D1_RECT_F btnPrimaryRect{};
        D2D1_RECT_F btnSecondaryRect{};
    };

    void EnsureResources(const UiResources& ui) noexcept;
    void ReleaseResources() noexcept;
    LayoutMetrics ComputeLayout(float clientW, float clientH) const noexcept;
    HitKind HitTest(float x, float y, const LayoutMetrics& m) const noexcept;
    void DrawRingArc(const UiResources& ui,
                     float cx,
                     float cy,
                     float radius,
                     float startDeg,
                     float sweepDeg,
                     const D2D1_COLOR_F& color,
                     float strokeW) const noexcept;
    void TriggerKeep();
    void TriggerRevert();

    ConfirmRevertMode mode_ = ConfirmRevertMode::Closed;
    std::wstring title_;
    std::wstring detail_;
    std::wstring recoveryHint_;
    bool rescueBusy_ = false;

    float totalSeconds_ = 15.0f;
    float remainingSeconds_ = 0.0f;

    HitKind hover_ = HitKind::None;
    HitKind pressed_ = HitKind::None;

    std::function<void()> onKeep_;
    std::function<void()> onRevert_;
    std::function<void()> onRestoreLastLayer_;
    std::function<void()> onRestoreAllOriginal_;

    // Cached D2D / DWrite resources (ZERO per-frame Create* calls in Render!)
    ID2D1Factory* cachedFactory_ = nullptr;
    ID2D1StrokeStyle* roundStroke_ = nullptr;
    IDWriteFactory* cachedDw_ = nullptr;
    IDWriteTextFormat* fmtCountdown_ = nullptr;
    ID2D1HwndRenderTarget* cachedRt_ = nullptr;
    ID2D1LinearGradientBrush* brPrimary_ = nullptr;
    ID2D1LinearGradientBrush* brPrimaryHover_ = nullptr;
};

} // namespace volt
