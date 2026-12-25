#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/GameConfigEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

struct GameConfigSubViewCallbacks {
    std::function<void()> onRescanGames;
    std::function<void(GameId id, GamePreset preset)> onApplyGamePreset;
    std::function<void(GameId id)> onRestoreGameBackup;
    std::function<void(const std::wstring& text)> onCopyJvmArgs;
    std::function<void(GameId id, bool enable)> onToggleGameHighPerfGpu;
    std::function<void(bool enable)> onToggleNvidiaDrs;
    std::function<void(const std::wstring& exeName, bool enable, bool isUpdaterLower)> onToggleIfeo;
};

class GameConfigSubView {
public:
    GameConfigSubView();
    ~GameConfigSubView();

    void SetCallbacks(GameConfigSubViewCallbacks cb);
    void SetGames(std::vector<GameProfileInfo> games,
                  int recommendedFpsCap,
                  uint32_t displayMaxHz);
    void SetNvidiaDrsStatus(const NvidiaDrsStatus& status);
    void SetIfeoEntries(std::vector<IfeoGameEntry> entries);
    void SetBusy(bool busy, const std::wstring& statusText = L"");

    void SetActiveSubTab(int subTab);
    int GetActiveSubTab() const noexcept;
    bool IsModalOpen() const noexcept;

    void Render(const UiResources& ui, const D2D1_RECT_F& contentBounds);
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& contentBounds);
    bool OnMouseWheel(float delta, const D2D1_RECT_F& contentBounds);
    bool OnKeyDown(WPARAM vk);
    void OnDeactivate();
    void OnDiscardDeviceResources() noexcept;
    bool WantsHandCursor() const noexcept;
    UiCursor GetDesiredCursor() const noexcept;
    bool UpdateAnimation(float dtSeconds);
    bool NeedsAnimation() const noexcept;

private:
    static constexpr int kSubTabCount = 2;

    enum class HitKind {
        None = 0,
        SubTab,
        PresetBalanced,
        PresetMaxFps,
        BtnRescanGames,
        NvidiaDrsToggle,
        GameApplyPreset,
        GameRestoreBackup,
        GameToggleHighPerfGpu,
        GameCopyJvmArgs,
        IfeoToggleRow,
        ScrollbarThumb,
        ScrollbarTrack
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

    struct GameCardRects {
        D2D1_RECT_F card{};
        D2D1_RECT_F btnApply{};
        D2D1_RECT_F btnRestore{};
        D2D1_RECT_F btnGpuPref{};
        D2D1_RECT_F btnCopyJvm{};
    };

    struct IfeoRowRects {
        D2D1_RECT_F row{};
        D2D1_RECT_F togglePill{};
    };

    struct LayoutMetrics {
        // Fixed Header + Sliding-Underline Sub-Tab Bar
        D2D1_RECT_F headerRect{};
        D2D1_RECT_F tabBarRect{};
        std::array<D2D1_RECT_F, kSubTabCount> subTabRects{};

        // Scrollable Viewport & Scrollbar
        D2D1_RECT_F scrollViewport{};
        D2D1_RECT_F scrollTrack{};
        D2D1_RECT_F scrollThumb{};
        float contentHeight = 0.0f;
        float maxScroll = 0.0f;

        // Sub-Tab 0: Cấu hình tệp Game
        D2D1_RECT_F gameToolbarCard{};
        D2D1_RECT_F presetWrapRect{};
        D2D1_RECT_F btnPresetBalanced{};
        D2D1_RECT_F btnPresetMaxFps{};
        D2D1_RECT_F btnRescanGames{};
        D2D1_RECT_F nvidiaDrsCard{};
        D2D1_RECT_F nvidiaDrsToggle{};
        std::vector<GameCardRects> gameCards;

        // Sub-Tab 1: Ưu tiên CPU / I/O theo ứng dụng (IFEO PerfOptions)
        D2D1_RECT_F ifeoHeaderCard{};
        D2D1_RECT_F ifeoListCard{};
        std::vector<IfeoRowRects> ifeoRows;
    };

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& contentBounds) const;
    HitResult HitTest(float x, float y, const LayoutMetrics& m) const noexcept;

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void ReleaseCachedResources() noexcept;

    void RenderHeaderAndTabs(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderElevatedCard(const UiResources& ui, const D2D1_RECT_F& rect, float radius) const noexcept;
    void RenderSubTabGameFiles(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderSubTabIfeoPriority(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderScrollbar(const UiResources& ui, const LayoutMetrics& m) const;

    GameConfigSubViewCallbacks callbacks_{};

    std::vector<GameProfileInfo> games_;
    NvidiaDrsStatus nvidiaDrs_{};
    float nvidiaDrsToggleAnim_ = 0.0f;
    bool nvidiaDrsAnimActive_ = false;
    int recommendedFpsCap_ = 57;
    uint32_t displayMaxHz_ = 60;
    GamePreset selectedPreset_ = GamePreset::MaxFps;

    std::vector<IfeoGameEntry> ifeoEntries_;
    std::vector<float> ifeoToggleAnim_;
    bool ifeoAnimActive_ = false;

    bool busy_ = false;
    std::wstring busyStatusText_;

    int activeSubTab_ = 0;
    float tabUnderlineLeft_ = 0.0f;
    float tabUnderlineWidth_ = 0.0f;
    bool tabUnderlineInit_ = false;
    bool tabUnderlineAnimating_ = false;

    SmoothScrollController scroll_;
    bool draggingScrollbar_ = false;
    float scrollbarDragOffsetY_ = 0.0f;

    D2D1_RECT_F lastBounds_{};
    bool hasLastBounds_ = false;
    float lastMouseX_ = -1.0f;
    float lastMouseY_ = -1.0f;
    HitResult hover_{};
    HitResult pressed_{};

    // Cached Direct2D & DirectWrite resources (ZERO per-frame allocations)
    mutable ID2D1RenderTarget* cachedRt_ = nullptr;
    mutable ID2D1LinearGradientBrush* brCardBg_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brIceBtnHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryCyan_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryCyanHover_ = nullptr;
    mutable ID2D1LinearGradientBrush* brBottomFade_ = nullptr;

    mutable IDWriteTextFormat* fontTitle20Bold_ = nullptr;
    mutable IDWriteTextFormat* fontSection14Bold_ = nullptr;
    mutable IDWriteTextFormat* fontCardTitle13Semi_ = nullptr;
    mutable IDWriteTextFormat* fontBtn12Semi_ = nullptr;
    mutable IDWriteTextFormat* fontDesc115_ = nullptr;
};

} // namespace volt
