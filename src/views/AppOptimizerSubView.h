#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include "engine/AppOptimizerEngine.h"
#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

#include <array>
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace volt {

struct AppOptimizerSubViewCallbacks {
    std::function<void(const std::wstring&, const std::wstring&, bool)> onToast;
    std::function<void()> onRequestRepaint;
};

class AppOptimizerSubView {
public:
    AppOptimizerSubView() = default;
    ~AppOptimizerSubView();

    AppOptimizerSubView(const AppOptimizerSubView&) = delete;
    AppOptimizerSubView& operator=(const AppOptimizerSubView&) = delete;

    void Initialize(HWND hwnd, IDWriteFactory* dwFactory);
    void SetCallbacks(AppOptimizerSubViewCallbacks cb);
    void OnActivate();
    void OnDeactivate();
    void OnDiscardDeviceResources();

    bool NeedsAnimation() const noexcept;
    bool UpdateAnimation(float dtSec) noexcept;

    void Render(ID2D1RenderTarget* rt, const D2D1_RECT_F& bounds, float dpiScale);

    bool OnMouseMove(float x, float y);
    bool OnMouseLeave();
    bool OnMouseDown(float x, float y);
    bool OnMouseUp(float x, float y);
    bool OnMouseWheel(float x, float y, float delta);
    UiCursor GetDesiredCursor() const noexcept;

private:
    enum class HitKind {
        None,
        ScanAll,
        ApplyAll,
        RestoreAll,
        CardHeader,
        CardApply,
        CardCloseAndApply,
        CardRestore,
        ItemToggle,
    };

    struct HitRect {
        D2D1_RECT_F rect{};
        HitKind kind = HitKind::None;
        int appIdx = -1;
        int itemIdx = -1;
    };

    void EnsureDeviceResources(ID2D1RenderTarget* rt);
    void StartAsyncTask(std::function<void()> job);
    void RunScanAsync();
    void DrawAppIcon(ID2D1RenderTarget* rt, OptimizerAppId id, const D2D1_RECT_F& box, float alpha = 1.0f);

    HWND hwnd_ = nullptr;
    IDWriteFactory* dwFactory_ = nullptr;
    AppOptimizerSubViewCallbacks cb_;

    ID2D1SolidColorBrush* br_ = nullptr;
    ID2D1StrokeStyle* iconStrokeRound_ = nullptr;
    ID2D1PathGeometry* geoDiscord_ = nullptr;
    ID2D1PathGeometry* geoBraveShield_ = nullptr;
    ID2D1PathGeometry* geoTelegram_ = nullptr;
    ID2D1PathGeometry* geoChromeArcs_[3] = {};
    ID2D1PathGeometry* geoEdgeWave_ = nullptr;
    ID2D1PathGeometry* geoObsBlades_ = nullptr;
    ID2D1PathGeometry* geoSpotifyWaves_ = nullptr;
    IDWriteTextFormat* fmtTitle_ = nullptr;
    IDWriteTextFormat* fmtSub_ = nullptr;
    IDWriteTextFormat* fmtCardTitle_ = nullptr;
    IDWriteTextFormat* fmtBody_ = nullptr;
    IDWriteTextFormat* fmtSmall_ = nullptr;
    IDWriteTextFormat* fmtBtn_ = nullptr;
    IDWriteTextFormat* fmtBtnCenter_ = nullptr;
    IDWriteTextFormat* fmtBadge_ = nullptr;

    std::mutex dataMutex_;
    std::vector<AppOptEntry> apps_;
    std::array<bool, static_cast<size_t>(OptimizerAppId::Count)> expanded_{};
    std::atomic<bool> busy_{false};
    std::atomic<bool> closing_{false};
    std::atomic<bool> hasScanned_{false};
    std::wstring statusBanner_;
    std::thread worker_;
    std::mutex workerMutex_;

    SmoothScrollController scroll_;
    std::vector<HitRect> hitRects_;
    HitKind hoverKind_ = HitKind::None;
    int hoverApp_ = -1;
    int hoverItem_ = -1;
    D2D1_RECT_F lastBounds_{};
    float revealElapsed_ = 1.0f;
};

} // namespace volt
