#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "views/AppOptimizerSubView.h"

#include "ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace volt {

namespace {

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

bool PtIn(const D2D1_RECT_F& r, float x, float y) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

float EaseOutCubic(float t) noexcept {
    const float u = 1.0f - (std::clamp)(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

D2D1_COLOR_F WithAlpha(D2D1_COLOR_F c, float a) noexcept {
    c.a *= (std::clamp)(a, 0.0f, 1.0f);
    return c;
}

IDWriteTextFormat* MakeFmt(IDWriteFactory* dw, float size, DWRITE_FONT_WEIGHT w,
                           DWRITE_TEXT_ALIGNMENT ha = DWRITE_TEXT_ALIGNMENT_LEADING,
                           DWRITE_PARAGRAPH_ALIGNMENT va = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                           DWRITE_WORD_WRAPPING wrap = DWRITE_WORD_WRAPPING_NO_WRAP) {
    if (!dw) return nullptr;
    IDWriteTextFormat* f = nullptr;
    HRESULT hr = dw->CreateTextFormat(Theme::FONT_FAMILY, nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                                      DWRITE_FONT_STRETCH_NORMAL, size, L"vi-VN", &f);
    if (FAILED(hr) || !f) {
        dw->CreateTextFormat(Theme::FONT_FAMILY_FALLBACK, nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                             DWRITE_FONT_STRETCH_NORMAL, size, L"vi-VN", &f);
    }
    if (f) {
        f->SetTextAlignment(ha);
        f->SetParagraphAlignment(va);
        f->SetWordWrapping(wrap);
    }
    return f;
}

} // namespace

AppOptimizerSubView::~AppOptimizerSubView() {
    closing_.store(true, std::memory_order_release);
    std::lock_guard<std::mutex> lk(workerMutex_);
    if (worker_.joinable()) {
        worker_.join();
    }
    OnDiscardDeviceResources();
    SafeRelease(fmtTitle_);
    SafeRelease(fmtSub_);
    SafeRelease(fmtCardTitle_);
    SafeRelease(fmtBody_);
    SafeRelease(fmtSmall_);
    SafeRelease(fmtBtn_);
    SafeRelease(fmtBtnCenter_);
    SafeRelease(fmtBadge_);
}

void AppOptimizerSubView::Initialize(HWND hwnd, IDWriteFactory* dwFactory) {
    hwnd_ = hwnd;
    dwFactory_ = dwFactory;
    if (!fmtTitle_ && dwFactory_) {
        fmtTitle_     = MakeFmt(dwFactory_, 18.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fmtSub_       = MakeFmt(dwFactory_, 12.0f, DWRITE_FONT_WEIGHT_REGULAR);
        fmtCardTitle_ = MakeFmt(dwFactory_, 14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        fmtBody_      = MakeFmt(dwFactory_, 12.5f, DWRITE_FONT_WEIGHT_MEDIUM);
        fmtSmall_     = MakeFmt(dwFactory_, 11.5f, DWRITE_FONT_WEIGHT_REGULAR);
        fmtBtn_       = MakeFmt(dwFactory_, 12.0f, DWRITE_FONT_WEIGHT_MEDIUM);
        fmtBtnCenter_ = MakeFmt(dwFactory_, 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
        fmtBadge_     = MakeFmt(dwFactory_, 10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
}

void AppOptimizerSubView::SetCallbacks(AppOptimizerSubViewCallbacks cb) {
    cb_ = std::move(cb);
}

void AppOptimizerSubView::OnActivate() {
    revealElapsed_ = 0.0f;
    if (!hasScanned_.load(std::memory_order_acquire) && !busy_.load(std::memory_order_acquire)) {
        RunScanAsync();
    }
}

void AppOptimizerSubView::OnDeactivate() {}

void AppOptimizerSubView::OnDiscardDeviceResources() {
    SafeRelease(br_);
    SafeRelease(iconStrokeRound_);
    SafeRelease(geoDiscord_);
    SafeRelease(geoBraveShield_);
    SafeRelease(geoTelegram_);
    for (auto*& g : geoChromeArcs_) SafeRelease(g);
    SafeRelease(geoEdgeWave_);
    SafeRelease(geoObsBlades_);
    SafeRelease(geoSpotifyWaves_);
}

void AppOptimizerSubView::EnsureDeviceResources(ID2D1RenderTarget* rt) {
    if (!rt) return;
    if (!br_) {
        rt->CreateSolidColorBrush(Theme::TEXT_PRIMARY, &br_);
    }
    if (iconStrokeRound_) return; // geometries already baked
    ID2D1Factory* fac = nullptr;
    rt->GetFactory(&fac);
    if (!fac) return;

    const D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    (void)fac->CreateStrokeStyle(sp, nullptr, 0, &iconStrokeRound_);

    // Unit-normalized geometries around (0, 0) in [-1, 1] space
    auto makeGeo = [&](const std::function<void(ID2D1GeometrySink*)>& build) -> ID2D1PathGeometry* {
        ID2D1PathGeometry* g = nullptr;
        if (FAILED(fac->CreatePathGeometry(&g)) || !g) return nullptr;
        ID2D1GeometrySink* s = nullptr;
        if (FAILED(g->Open(&s)) || !s) { g->Release(); return nullptr; }
        build(s);
        if (FAILED(s->Close())) { s->Release(); g->Release(); return nullptr; }
        s->Release();
        return g;
    };

    // Discord Clyde silhouette (rounded controller/head shape with top ears & bottom notch)
    geoDiscord_ = makeGeo([](ID2D1GeometrySink* s) {
        s->BeginFigure(D2D1::Point2F(-0.56f, -0.52f), D2D1_FIGURE_BEGIN_FILLED);
        s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(-0.28f, -0.62f), D2D1::Point2F(-0.18f, -0.56f), D2D1::Point2F(-0.14f, -0.44f)));
        s->AddLine(D2D1::Point2F(0.14f, -0.44f));
        s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(0.18f, -0.56f), D2D1::Point2F(0.28f, -0.62f), D2D1::Point2F(0.56f, -0.52f)));
        s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(0.84f, -0.18f), D2D1::Point2F(0.90f, 0.20f), D2D1::Point2F(0.82f, 0.50f)));
        s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(0.64f, 0.62f), D2D1::Point2F(0.46f, 0.66f), D2D1::Point2F(0.32f, 0.52f)));
        s->AddLine(D2D1::Point2F(0.22f, 0.36f));
        s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(0.08f, 0.42f), D2D1::Point2F(-0.08f, 0.42f), D2D1::Point2F(-0.22f, 0.36f)));
        s->AddLine(D2D1::Point2F(-0.32f, 0.52f));
        s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(-0.46f, 0.66f), D2D1::Point2F(-0.64f, 0.62f), D2D1::Point2F(-0.82f, 0.50f)));
        s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(-0.90f, 0.20f), D2D1::Point2F(-0.84f, -0.18f), D2D1::Point2F(-0.56f, -0.52f)));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
    });

    // Brave faceted lion shield
    geoBraveShield_ = makeGeo([](ID2D1GeometrySink* s) {
        s->BeginFigure(D2D1::Point2F(0.0f, -0.82f), D2D1_FIGURE_BEGIN_FILLED);
        s->AddLine(D2D1::Point2F(0.36f, -0.68f));
        s->AddLine(D2D1::Point2F(0.66f, -0.74f));
        s->AddLine(D2D1::Point2F(0.76f, -0.34f));
        s->AddLine(D2D1::Point2F(0.62f, 0.26f));
        s->AddLine(D2D1::Point2F(0.30f, 0.66f));
        s->AddLine(D2D1::Point2F(0.0f, 0.86f));
        s->AddLine(D2D1::Point2F(-0.30f, 0.66f));
        s->AddLine(D2D1::Point2F(-0.62f, 0.26f));
        s->AddLine(D2D1::Point2F(-0.76f, -0.34f));
        s->AddLine(D2D1::Point2F(-0.66f, -0.74f));
        s->AddLine(D2D1::Point2F(-0.36f, -0.68f));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
    });

    // Chrome 3-petal pinwheel ring segments
    constexpr float kDeg = 3.14159265f / 180.0f;
    const float starts[3] = {-150.0f, -30.0f, 90.0f};
    for (int i = 0; i < 3; ++i) {
        const float a0 = starts[i] * kDeg;
        const float a1 = (starts[i] + 120.0f) * kDeg;
        constexpr float ro = 0.82f;
        constexpr float ri = 0.38f;
        geoChromeArcs_[i] = makeGeo([&](ID2D1GeometrySink* s) {
            s->BeginFigure(D2D1::Point2F(std::cos(a0) * ro, std::sin(a0) * ro), D2D1_FIGURE_BEGIN_FILLED);
            s->AddArc(D2D1::ArcSegment(D2D1::Point2F(std::cos(a1) * ro, std::sin(a1) * ro), D2D1::SizeF(ro, ro), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            s->AddLine(D2D1::Point2F(std::cos(a1) * ri, std::sin(a1) * ri));
            s->AddArc(D2D1::ArcSegment(D2D1::Point2F(std::cos(a0) * ri, std::sin(a0) * ri), D2D1::SizeF(ri, ri), 0.0f, D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
        });
    }

    // Edge smooth swirling wave
    geoEdgeWave_ = makeGeo([](ID2D1GeometrySink* s) {
        s->BeginFigure(D2D1::Point2F(0.68f, -0.18f), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(0.58f, -0.78f), D2D1::Point2F(-0.34f, -0.88f), D2D1::Point2F(-0.68f, -0.26f)));
        s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(-0.92f, 0.24f), D2D1::Point2F(-0.56f, 0.84f), D2D1::Point2F(0.18f, 0.78f)));
        s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(0.54f, 0.74f), D2D1::Point2F(0.76f, 0.48f), D2D1::Point2F(0.68f, 0.30f)));
        s->EndFigure(D2D1_FIGURE_END_OPEN);
        s->BeginFigure(D2D1::Point2F(-0.18f, 0.34f), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(-0.34f, 0.02f), D2D1::Point2F(-0.04f, -0.34f), D2D1::Point2F(0.32f, -0.24f)));
        s->AddBezier(D2D1::BezierSegment(D2D1::Point2F(0.58f, -0.16f), D2D1::Point2F(0.68f, 0.04f), D2D1::Point2F(0.58f, 0.22f)));
        s->EndFigure(D2D1_FIGURE_END_OPEN);
    });

    // OBS Studio 3-blade aperture swirl (hollow curved blades inside circle)
    geoObsBlades_ = makeGeo([](ID2D1GeometrySink* s) {
        for (int i = 0; i < 3; ++i) {
            const float a = static_cast<float>(i) * 120.0f * kDeg - 90.0f * kDeg;
            const float ca = std::cos(a), sa = std::sin(a);
            const float ca2 = std::cos(a + 1.05f), sa2 = std::sin(a + 1.05f);
            s->BeginFigure(D2D1::Point2F(ca * 0.16f, sa * 0.16f), D2D1_FIGURE_BEGIN_FILLED);
            s->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(ca * 0.56f + sa * 0.14f, sa * 0.56f - ca * 0.14f),
                D2D1::Point2F(ca * 0.62f - sa * 0.30f, sa * 0.62f + ca * 0.30f),
                D2D1::Point2F(ca2 * 0.66f, sa2 * 0.66f)));
            s->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(ca2 * 0.38f + sa2 * 0.20f, sa2 * 0.38f - ca2 * 0.20f),
                D2D1::Point2F(ca * 0.24f - sa * 0.12f, sa * 0.24f + ca * 0.12f),
                D2D1::Point2F(ca * 0.16f, sa * 0.16f)));
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
        }
    });

    // Spotify 3 curved sound waves
    geoSpotifyWaves_ = makeGeo([](ID2D1GeometrySink* s) {
        const float ys[3] = {-0.26f, 0.04f, 0.32f};
        const float ws[3] = {0.58f, 0.48f, 0.38f};
        for (int i = 0; i < 3; ++i) {
            s->BeginFigure(D2D1::Point2F(-ws[i], ys[i]), D2D1_FIGURE_BEGIN_HOLLOW);
            s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(0.0f, ys[i] - 0.18f), D2D1::Point2F(ws[i], ys[i] + 0.06f)));
            s->EndFigure(D2D1_FIGURE_END_OPEN);
        }
    });

    // Telegram paper plane
    geoTelegram_ = makeGeo([](ID2D1GeometrySink* s) {
        s->BeginFigure(D2D1::Point2F(-0.74f, 0.04f), D2D1_FIGURE_BEGIN_FILLED);
        s->AddLine(D2D1::Point2F(0.68f, -0.58f));
        s->AddLine(D2D1::Point2F(0.36f, 0.62f));
        s->AddLine(D2D1::Point2F(-0.08f, 0.28f));
        s->AddLine(D2D1::Point2F(-0.34f, 0.50f));
        s->AddLine(D2D1::Point2F(-0.36f, 0.16f));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
    });
}

bool AppOptimizerSubView::NeedsAnimation() const noexcept {
    return scroll_.IsAnimating() || revealElapsed_ < 0.45f;
}

bool AppOptimizerSubView::UpdateAnimation(float dtSec) noexcept {
    bool dirty = false;
    if (scroll_.Update(dtSec)) dirty = true;
    if (revealElapsed_ < 0.45f) {
        revealElapsed_ = (std::min)(0.45f, revealElapsed_ + (std::clamp)(dtSec, 0.001f, 0.033f));
        dirty = true;
    }
    return dirty;
}

void AppOptimizerSubView::StartAsyncTask(std::function<void()> job) {
    if (closing_.load(std::memory_order_acquire)) return;
    if (busy_.exchange(true, std::memory_order_acq_rel)) return;
    {
        std::lock_guard<std::mutex> lk(workerMutex_);
        if (worker_.joinable()) {
            worker_.join();
        }
        worker_ = std::thread([this, fn = std::move(job)]() {
            ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            fn();
            busy_.store(false, std::memory_order_release);
            if (cb_.onRequestRepaint && !closing_.load(std::memory_order_acquire)) {
                cb_.onRequestRepaint();
            }
        });
    }
    if (cb_.onRequestRepaint) cb_.onRequestRepaint();
}

void AppOptimizerSubView::RunScanAsync() {
    StartAsyncTask([this]() {
        auto list = AppOptimizerEngine::ScanAllAppsSync();
        {
            std::lock_guard<std::mutex> lk(dataMutex_);
            apps_ = std::move(list);
        }
        hasScanned_.store(true, std::memory_order_release);
    });
}

void AppOptimizerSubView::DrawAppIcon(ID2D1RenderTarget* rt, OptimizerAppId id, const D2D1_RECT_F& box, float alpha) {
    const float cx = (box.left + box.right) * 0.5f;
    const float cy = (box.top + box.bottom) * 0.5f;
    const float r = (box.right - box.left) * 0.5f;
    const float s = r * 0.66f;
    const auto& pal = Theme::GetActiveTheme();

    D2D1_COLOR_F bg = Theme::BG_SURFACE_SUBTLE;
    D2D1_COLOR_F border = pal.cardBorder;
    switch (id) {
        case OptimizerAppId::Discord:  bg = D2D1::ColorF(0xEEF0FEu); border = D2D1::ColorF(0xC7CEFCu); break;
        case OptimizerAppId::Brave:    bg = D2D1::ColorF(0xFFF1E8u); border = D2D1::ColorF(0xFCD2B5u); break;
        case OptimizerAppId::Chrome:   bg = D2D1::ColorF(0xF4F7FCu); border = D2D1::ColorF(0xD4E2F6u); break;
        case OptimizerAppId::Edge:     bg = D2D1::ColorF(0xE8F7FCu); border = D2D1::ColorF(0xB3E5F7u); break;
        case OptimizerAppId::Obs:      bg = D2D1::ColorF(0xEDF1F7u); border = D2D1::ColorF(0xCBD5E1u); break;
        case OptimizerAppId::Steam:    bg = D2D1::ColorF(0xEBF1F8u); border = D2D1::ColorF(0xC2D2E8u); break;
        case OptimizerAppId::Spotify:  bg = D2D1::ColorF(0xE8F9EEu); border = D2D1::ColorF(0xB8EBC9u); break;
        case OptimizerAppId::Telegram: bg = D2D1::ColorF(0xE9F6FEu); border = D2D1::ColorF(0xB9E1FAu); break;
        default: break;
    }

    br_->SetColor(WithAlpha(bg, alpha));
    rt->FillRoundedRectangle(D2D1::RoundedRect(box, 10.5f, 10.5f), br_);
    br_->SetColor(WithAlpha(border, 0.9f * alpha));
    rt->DrawRoundedRectangle(D2D1::RoundedRect(box, 10.5f, 10.5f), br_, 1.0f);

    D2D1_MATRIX_3X2_F savedXf{};
    rt->GetTransform(&savedXf);
    rt->SetTransform(D2D1::Matrix3x2F::Scale(s, s) * D2D1::Matrix3x2F::Translation(cx, cy) * savedXf);

    if (id == OptimizerAppId::Discord && geoDiscord_) {
        br_->SetColor(WithAlpha(D2D1::ColorF(0x5865F2u), alpha));
        rt->FillGeometry(geoDiscord_, br_);
        br_->SetColor(WithAlpha(D2D1::ColorF(0xFFFFFFu), alpha));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(-0.30f, 0.02f), 0.16f, 0.20f), br_);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.30f, 0.02f), 0.16f, 0.20f), br_);
    } else if (id == OptimizerAppId::Brave && geoBraveShield_) {
        br_->SetColor(WithAlpha(D2D1::ColorF(0xFB542Bu), alpha));
        rt->FillGeometry(geoBraveShield_, br_);
        // Crisp stylized lion snout/eyes inside shield
        br_->SetColor(WithAlpha(D2D1::ColorF(0xFFFFFFu), alpha));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, -0.10f), 0.34f, 0.28f), br_);
        br_->SetColor(WithAlpha(D2D1::ColorF(0xFB542Bu), alpha));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(-0.20f, -0.18f), 0.08f, 0.09f), br_);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.20f, -0.18f), 0.08f, 0.09f), br_);
        br_->SetColor(WithAlpha(D2D1::ColorF(0xEA580Cu), alpha));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.26f), 0.16f, 0.13f), br_);
    } else if (id == OptimizerAppId::Chrome && geoChromeArcs_[0]) {
        static constexpr UINT32 kCols[3] = {0xEA4335u, 0xFBBC05u, 0x34A853u};
        for (int i = 0; i < 3; ++i) {
            if (geoChromeArcs_[i]) {
                br_->SetColor(WithAlpha(D2D1::ColorF(kCols[i]), alpha));
                rt->FillGeometry(geoChromeArcs_[i], br_);
            }
        }
        br_->SetColor(WithAlpha(D2D1::ColorF(0xFFFFFFu), alpha));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 0.38f, 0.38f), br_);
        br_->SetColor(WithAlpha(D2D1::ColorF(0x4285F4u), alpha));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 0.28f, 0.28f), br_);
    } else if (id == OptimizerAppId::Edge && geoEdgeWave_) {
        br_->SetColor(WithAlpha(D2D1::ColorF(0x0B63CEu), alpha));
        rt->DrawGeometry(geoEdgeWave_, br_, 0.28f, iconStrokeRound_);
        br_->SetColor(WithAlpha(D2D1::ColorF(0x06B6D4u), alpha));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.06f, 0.08f), 0.22f, 0.22f), br_);
    } else if (id == OptimizerAppId::Obs && geoObsBlades_) {
        br_->SetColor(WithAlpha(D2D1::ColorF(0x1E293Bu), alpha));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 0.84f, 0.84f), br_);
        br_->SetColor(WithAlpha(D2D1::ColorF(0xF8FAFCu), alpha));
        rt->FillGeometry(geoObsBlades_, br_);
    } else if (id == OptimizerAppId::Steam) {
        br_->SetColor(WithAlpha(D2D1::ColorF(0x1B365Du), alpha));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 0.82f, 0.82f), br_);
        br_->SetColor(WithAlpha(D2D1::ColorF(0xFFFFFFu), alpha));
        rt->DrawLine(D2D1::Point2F(-0.56f, 0.28f), D2D1::Point2F(0.28f, -0.22f), br_, 0.22f, iconStrokeRound_);
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(0.28f, -0.22f), 0.26f, 0.26f), br_, 0.14f);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(-0.20f, 0.28f), 0.18f, 0.18f), br_);
    } else if (id == OptimizerAppId::Spotify && geoSpotifyWaves_) {
        br_->SetColor(WithAlpha(D2D1::ColorF(0x1DB954u), alpha));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 0.82f, 0.82f), br_);
        br_->SetColor(WithAlpha(D2D1::ColorF(0xFFFFFFu), alpha));
        rt->DrawGeometry(geoSpotifyWaves_, br_, 0.14f, iconStrokeRound_);
    } else if (id == OptimizerAppId::Telegram && geoTelegram_) {
        br_->SetColor(WithAlpha(D2D1::ColorF(0x229ED9u), alpha));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 0.84f, 0.84f), br_);
        br_->SetColor(WithAlpha(D2D1::ColorF(0xFFFFFFu), alpha));
        rt->FillGeometry(geoTelegram_, br_);
    }

    rt->SetTransform(savedXf);
}

void AppOptimizerSubView::Render(ID2D1RenderTarget* rt, const D2D1_RECT_F& bounds, float dpiScale) {
    if (!rt || !dwFactory_) return;
    EnsureDeviceResources(rt);
    if (!br_) return;

    lastBounds_ = bounds;
    hitRects_.clear();

    const auto& pal = Theme::GetActiveTheme();
    const bool isBusy = busy_.load(std::memory_order_acquire);

    // Header
    const float padX = 4.0f;
    const float hdrTop = bounds.top + 4.0f;
    const float hdrH = 58.0f;

    br_->SetColor(Theme::TEXT_PRIMARY);
    const std::wstring title = L"Tối ưu App & Trình duyệt";
    rt->DrawTextW(title.c_str(), static_cast<UINT32>(title.size()), fmtTitle_,
                  D2D1::RectF(bounds.left + padX, hdrTop, bounds.right - 340.0f, hdrTop + 28.0f), br_);

    br_->SetColor(Theme::TEXT_SECONDARY);
    const std::wstring sub = L"Giảm RAM, CPU & GPU nền cho Discord, Brave, Chrome, Edge và OBS • Sao lưu gốc 100%";
    rt->DrawTextW(sub.c_str(), static_cast<UINT32>(sub.size()), fmtSub_,
                  D2D1::RectF(bounds.left + padX, hdrTop + 28.0f, bounds.right - 340.0f, hdrTop + 50.0f), br_);

    // Header action buttons
    auto drawBtn = [&](const D2D1_RECT_F& r, const std::wstring& txt, bool primary, bool hovered, bool disabled) {
        if (primary) {
            br_->SetColor(disabled ? WithAlpha(pal.accent, 0.45f)
                                   : (hovered ? pal.accentHover : pal.accent));
            rt->FillRoundedRectangle(D2D1::RoundedRect(r, 9.0f, 9.0f), br_);
            br_->SetColor(Theme::TEXT_ON_ACCENT);
        } else {
            br_->SetColor(hovered ? pal.accentSoftBg : Theme::BG_CARD_TOP);
            rt->FillRoundedRectangle(D2D1::RoundedRect(r, 9.0f, 9.0f), br_);
            br_->SetColor(hovered ? pal.accent : pal.cardBorder);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 9.0f, 9.0f), br_, 1.0f);
            br_->SetColor(disabled ? Theme::TEXT_MUTED : Theme::TEXT_PRIMARY);
        }
        rt->DrawTextW(txt.c_str(), static_cast<UINT32>(txt.size()), fmtBtnCenter_, r, br_);
    };

    const float btnY = hdrTop + 12.0f;
    const float btnH = 34.0f;
    const D2D1_RECT_F rcRestoreAll = D2D1::RectF(bounds.right - 122.0f, btnY, bounds.right - 4.0f, btnY + btnH);
    const D2D1_RECT_F rcApplyAll   = D2D1::RectF(rcRestoreAll.left - 134.0f, btnY, rcRestoreAll.left - 8.0f, btnY + btnH);
    const D2D1_RECT_F rcScanAll    = D2D1::RectF(rcApplyAll.left - 84.0f, btnY, rcApplyAll.left - 8.0f, btnY + btnH);

    drawBtn(rcScanAll, isBusy ? L"Đang..." : L"Quét lại", false, hoverKind_ == HitKind::ScanAll, isBusy);
    drawBtn(rcApplyAll, L"Tối ưu tất cả", true, hoverKind_ == HitKind::ApplyAll, isBusy);
    drawBtn(rcRestoreAll, L"Khôi phục gốc", false, hoverKind_ == HitKind::RestoreAll, isBusy);

    hitRects_.push_back({rcScanAll, HitKind::ScanAll, -1, -1});
    hitRects_.push_back({rcApplyAll, HitKind::ApplyAll, -1, -1});
    hitRects_.push_back({rcRestoreAll, HitKind::RestoreAll, -1, -1});

    // Scrollable card area
    const D2D1_RECT_F listVp = D2D1::RectF(bounds.left, hdrTop + hdrH + 8.0f, bounds.right, bounds.bottom);
    std::vector<AppOptEntry> snapshot;
    {
        std::lock_guard<std::mutex> lk(dataMutex_);
        snapshot = apps_;
    }

    float totalH = 0.0f;
    constexpr float kCardBaseH = 82.0f;
    constexpr float kItemRowH = 44.0f;
    constexpr float kCardGap = 12.0f;
    for (size_t i = 0; i < snapshot.size(); ++i) {
        float h = kCardBaseH;
        if (i < expanded_.size() && expanded_[i]) {
            h += 10.0f + static_cast<float>(snapshot[i].items.size()) * kItemRowH + 8.0f;
        }
        totalH += h + kCardGap;
    }
    totalH += 24.0f; // bottom breathing space above BottomDock margin

    const float vpH = (std::max)(1.0f, listVp.bottom - listVp.top);
    scroll_.SetMaxScroll((std::max)(0.0f, totalH - vpH));
    const float scrollY = scroll_.SnappedY(dpiScale);

    rt->PushAxisAlignedClip(listVp, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    if (snapshot.empty()) {
        br_->SetColor(Theme::TEXT_SECONDARY);
        const std::wstring msg = isBusy
            ? L"Đang quét Discord, Brave, Chrome, Edge và OBS..."
            : L"Chưa có dữ liệu ứng dụng — bấm 'Quét lại' để kiểm tra.";
        rt->DrawTextW(msg.c_str(), static_cast<UINT32>(msg.size()), fmtSub_,
                      D2D1::RectF(listVp.left + padX, listVp.top + 20.0f, listVp.right - 4.0f, listVp.top + 56.0f),
                      br_, D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
    }

    float y = listVp.top - scrollY;
    for (size_t i = 0; i < snapshot.size(); ++i) {
        const AppOptEntry& app = snapshot[i];
        const bool isExp = (i < expanded_.size() && expanded_[i]);
        const float cardH = kCardBaseH + (isExp ? (18.0f + static_cast<float>(app.items.size()) * kItemRowH) : 0.0f);

        // Staggered entrance offset
        const float staggerDelay = (std::min)(0.20f, static_cast<float>(i) * 0.035f);
        const float localT = EaseOutCubic((revealElapsed_ - staggerDelay) / 0.24f);
        const float yOff = (1.0f - localT) * 10.0f;

        const D2D1_RECT_F cardRect = D2D1::RectF(bounds.left + padX, y + yOff, bounds.right - 4.0f, y + yOff + cardH);
        y += cardH + kCardGap;

        if (cardRect.bottom < listVp.top || cardRect.top > listVp.bottom) {
            continue;
        }

        const bool hdrHov = (hoverKind_ == HitKind::CardHeader && hoverApp_ == static_cast<int>(i));
        br_->SetColor(WithAlpha(hdrHov ? Theme::BG_CARD_TINT : Theme::BG_CARD_TOP, localT));
        rt->FillRoundedRectangle(D2D1::RoundedRect(cardRect, 14.0f, 14.0f), br_);
        br_->SetColor(WithAlpha(hdrHov ? pal.accent : pal.cardBorder, localT));
        rt->DrawRoundedRectangle(D2D1::RoundedRect(cardRect, 14.0f, 14.0f), br_, 1.0f);

        // Header region
        const D2D1_RECT_F hdrRect = D2D1::RectF(cardRect.left, cardRect.top, cardRect.right - 220.0f, cardRect.top + kCardBaseH);
        hitRects_.push_back({hdrRect, HitKind::CardHeader, static_cast<int>(i), -1});

        // Vector icon box
        const D2D1_RECT_F iconBox = D2D1::RectF(cardRect.left + 16.0f, cardRect.top + 20.0f,
                                                cardRect.left + 58.0f, cardRect.top + 62.0f);
        DrawAppIcon(rt, app.id, iconBox, localT);

        // Title + Status badge
        const float tx = iconBox.right + 14.0f;
        br_->SetColor(WithAlpha(Theme::TEXT_PRIMARY, localT));
        rt->DrawTextW(app.name.c_str(), static_cast<UINT32>(app.name.size()), fmtCardTitle_,
                      D2D1::RectF(tx, cardRect.top + 16.0f, tx + 160.0f, cardRect.top + 38.0f),
                      br_, D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);

        // Status pill (theme-aware)
        D2D1_COLOR_F pillBg = Theme::BG_SURFACE_SUBTLE;
        D2D1_COLOR_F pillFg = Theme::TEXT_SECONDARY;
        if (app.running) {
            pillBg = Theme::STATUS_WARN_BG;
            pillFg = Theme::STATUS_WARN;
        } else if (app.installed) {
            pillBg = Theme::STATUS_OK_BG;
            pillFg = Theme::STATUS_OK;
        }
        const D2D1_RECT_F pillR = D2D1::RectF(tx + 145.0f, cardRect.top + 18.0f, tx + 245.0f, cardRect.top + 38.0f);
        br_->SetColor(WithAlpha(pillBg, localT));
        rt->FillRoundedRectangle(D2D1::RoundedRect(pillR, 6.0f, 6.0f), br_);
        br_->SetColor(WithAlpha(pillFg, localT));
        rt->DrawTextW(app.statusText.c_str(), static_cast<UINT32>(app.statusText.size()), fmtBadge_, pillR,
                      br_, D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);

        // Subtitle + progress summary
        const std::wstring countStr = L" • " + std::to_wstring(app.appliedCount) + L"/" +
                                      std::to_wstring(app.totalToggleCount) + L" mục đang bật" +
                                      (isExp ? L"  ▾" : L"  ▸");
        const std::wstring fullSub = app.subtitle + countStr;
        br_->SetColor(WithAlpha(Theme::TEXT_SECONDARY, localT));
        rt->DrawTextW(fullSub.c_str(), static_cast<UINT32>(fullSub.size()), fmtSmall_,
                      D2D1::RectF(tx, cardRect.top + 42.0f, cardRect.right - 230.0f, cardRect.top + 66.0f),
                      br_, D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);

        // Per-card quick buttons (shows "Đóng & Tối ưu" when target app is running)
        const float bY = cardRect.top + 25.0f;
        const D2D1_RECT_F rcCardRes = D2D1::RectF(cardRect.right - 98.0f, bY, cardRect.right - 14.0f, bY + 32.0f);
        const float optW = app.running ? 118.0f : 98.0f;
        const D2D1_RECT_F rcCardOpt = D2D1::RectF(rcCardRes.left - optW - 8.0f, bY, rcCardRes.left - 8.0f, bY + 32.0f);
        const HitKind optKind = app.running ? HitKind::CardCloseAndApply : HitKind::CardApply;
        drawBtn(rcCardOpt, app.running ? L"Đóng & Tối ưu" : L"Tối ưu nhanh", true,
                hoverKind_ == optKind && hoverApp_ == static_cast<int>(i), isBusy || !app.installed);
        drawBtn(rcCardRes, L"Khôi phục", false,
                hoverKind_ == HitKind::CardRestore && hoverApp_ == static_cast<int>(i), isBusy || !app.installed);

        if (app.installed && !isBusy) {
            hitRects_.push_back({rcCardOpt, optKind, static_cast<int>(i), -1});
            hitRects_.push_back({rcCardRes, HitKind::CardRestore, static_cast<int>(i), -1});
        }

        // Expanded detail rows
        if (isExp) {
            br_->SetColor(Theme::DIVIDER_SOFT);
            rt->DrawLine(D2D1::Point2F(cardRect.left + 16.0f, cardRect.top + kCardBaseH),
                         D2D1::Point2F(cardRect.right - 16.0f, cardRect.top + kCardBaseH), br_, 1.0f);
            float ry = cardRect.top + kCardBaseH + 8.0f;
            for (size_t j = 0; j < app.items.size(); ++j) {
                const auto& it = app.items[j];
                const D2D1_RECT_F rowR = D2D1::RectF(cardRect.left + 16.0f, ry, cardRect.right - 16.0f, ry + kItemRowH - 4.0f);
                const bool rowHov = (hoverKind_ == HitKind::ItemToggle &&
                                     hoverApp_ == static_cast<int>(i) &&
                                     hoverItem_ == static_cast<int>(j));
                if (rowHov) {
                    br_->SetColor(Theme::BG_CARD_TINT);
                    rt->FillRoundedRectangle(D2D1::RoundedRect(rowR, 8.0f, 8.0f), br_);
                }

                br_->SetColor(Theme::TEXT_PRIMARY);
                rt->DrawTextW(it.label.c_str(), static_cast<UINT32>(it.label.size()), fmtBody_,
                              D2D1::RectF(rowR.left + 10.0f, rowR.top + 2.0f, rowR.right - 100.0f, rowR.top + 22.0f),
                              br_, D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
                br_->SetColor(Theme::TEXT_SECONDARY);
                rt->DrawTextW(it.desc.c_str(), static_cast<UINT32>(it.desc.size()), fmtSmall_,
                              D2D1::RectF(rowR.left + 10.0f, rowR.top + 21.0f, rowR.right - 100.0f, rowR.bottom - 2.0f),
                              br_, D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);

                const D2D1_RECT_F actR = D2D1::RectF(rowR.right - 84.0f, rowR.top + 7.0f, rowR.right - 8.0f, rowR.bottom - 7.0f);
                if (it.isCacheAction) {
                    drawBtn(actR, L"Dọn ngay", false, rowHov, isBusy || !app.installed);
                } else {
                    const D2D1_RECT_F pillSw = D2D1::RectF(actR.right - 44.0f, actR.top + 2.0f, actR.right, actR.bottom - 2.0f);
                    br_->SetColor(it.applied ? pal.accent : Theme::TOGGLE_OFF_TRACK);
                    rt->FillRoundedRectangle(D2D1::RoundedRect(pillSw, 11.0f, 11.0f), br_);
                    const float kx = it.applied ? (pillSw.right - 11.0f) : (pillSw.left + 11.0f);
                    br_->SetColor(it.applied ? pal.onAccentText : Theme::BG_CARD_TOP);
                    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(kx, (pillSw.top + pillSw.bottom) * 0.5f), 8.5f, 8.5f), br_);
                }

                if (app.installed && !isBusy) {
                    hitRects_.push_back({rowR, HitKind::ItemToggle, static_cast<int>(i), static_cast<int>(j)});
                }
                ry += kItemRowH;
            }
        }
    }

    rt->PopAxisAlignedClip();
}

bool AppOptimizerSubView::OnMouseMove(float x, float y) {
    HitKind nk = HitKind::None;
    int na = -1, ni = -1;
    for (auto it = hitRects_.rbegin(); it != hitRects_.rend(); ++it) {
        if (PtIn(it->rect, x, y)) {
            nk = it->kind; na = it->appIdx; ni = it->itemIdx;
            break;
        }
    }
    if (nk != hoverKind_ || na != hoverApp_ || ni != hoverItem_) {
        hoverKind_ = nk; hoverApp_ = na; hoverItem_ = ni;
        return true;
    }
    return false;
}

bool AppOptimizerSubView::OnMouseLeave() {
    if (hoverKind_ != HitKind::None) {
        hoverKind_ = HitKind::None; hoverApp_ = -1; hoverItem_ = -1;
        return true;
    }
    return false;
}

bool AppOptimizerSubView::OnMouseDown(float x, float y) {
    for (auto it = hitRects_.rbegin(); it != hitRects_.rend(); ++it) {
        if (!PtIn(it->rect, x, y)) continue;
        if (it->kind == HitKind::CardHeader && it->appIdx >= 0 &&
            it->appIdx < static_cast<int>(expanded_.size())) {
            expanded_[it->appIdx] = !expanded_[it->appIdx];
            return true;
        }
        if (it->kind == HitKind::ScanAll) {
            RunScanAsync();
            return true;
        }
        if (it->kind == HitKind::ApplyAll) {
            StartAsyncTask([this]() {
                const auto r = AppOptimizerEngine::ApplyAllInstalledSync();
                auto list = AppOptimizerEngine::ScanAllAppsSync();
                { std::lock_guard<std::mutex> lk(dataMutex_); apps_ = std::move(list); }
                if (cb_.onToast) cb_.onToast(L"Tối ưu App & Trình duyệt", r.message, r.success);
            });
            return true;
        }
        if (it->kind == HitKind::RestoreAll) {
            StartAsyncTask([this]() {
                const auto r = AppOptimizerEngine::RestoreAllSync();
                auto list = AppOptimizerEngine::ScanAllAppsSync();
                { std::lock_guard<std::mutex> lk(dataMutex_); apps_ = std::move(list); }
                if (cb_.onToast) cb_.onToast(L"Khôi phục App & Trình duyệt", r.message, r.success);
            });
            return true;
        }
        if (it->kind == HitKind::CardApply && it->appIdx >= 0) {
            OptimizerAppId id = OptimizerAppId::Discord;
            {
                std::lock_guard<std::mutex> lk(dataMutex_);
                if (it->appIdx < static_cast<int>(apps_.size())) id = apps_[it->appIdx].id;
            }
            StartAsyncTask([this, id]() {
                const auto r = AppOptimizerEngine::ApplyAppQuickSync(id);
                auto list = AppOptimizerEngine::ScanAllAppsSync();
                { std::lock_guard<std::mutex> lk(dataMutex_); apps_ = std::move(list); }
                if (cb_.onToast) cb_.onToast(L"Tối ưu ứng dụng", r.message, r.success);
            });
            return true;
        }
        if (it->kind == HitKind::CardCloseAndApply && it->appIdx >= 0) {
            OptimizerAppId id = OptimizerAppId::Discord;
            {
                std::lock_guard<std::mutex> lk(dataMutex_);
                if (it->appIdx < static_cast<int>(apps_.size())) id = apps_[it->appIdx].id;
            }
            StartAsyncTask([this, id]() {
                const auto r = AppOptimizerEngine::CloseAndApplyAppSync(id);
                auto list = AppOptimizerEngine::ScanAllAppsSync();
                { std::lock_guard<std::mutex> lk(dataMutex_); apps_ = std::move(list); }
                if (cb_.onToast) cb_.onToast(L"Đóng & Tối ưu ứng dụng", r.message, r.success);
            });
            return true;
        }
        if (it->kind == HitKind::CardRestore && it->appIdx >= 0) {
            OptimizerAppId id = OptimizerAppId::Discord;
            {
                std::lock_guard<std::mutex> lk(dataMutex_);
                if (it->appIdx < static_cast<int>(apps_.size())) id = apps_[it->appIdx].id;
            }
            StartAsyncTask([this, id]() {
                const auto r = AppOptimizerEngine::RestoreAppSync(id);
                auto list = AppOptimizerEngine::ScanAllAppsSync();
                { std::lock_guard<std::mutex> lk(dataMutex_); apps_ = std::move(list); }
                if (cb_.onToast) cb_.onToast(L"Khôi phục ứng dụng", r.message, r.success);
            });
            return true;
        }
        if (it->kind == HitKind::ItemToggle && it->appIdx >= 0 && it->itemIdx >= 0) {
            std::string itemId;
            bool nextEnable = false;
            OptimizerAppId id = OptimizerAppId::Discord;
            {
                std::lock_guard<std::mutex> lk(dataMutex_);
                if (it->appIdx < static_cast<int>(apps_.size()) &&
                    it->itemIdx < static_cast<int>(apps_[it->appIdx].items.size())) {
                    id = apps_[it->appIdx].id;
                    const auto& item = apps_[it->appIdx].items[it->itemIdx];
                    itemId = item.id;
                    nextEnable = !item.applied;
                }
            }
            if (!itemId.empty()) {
                StartAsyncTask([this, id, itemId, nextEnable]() {
                    const auto r = AppOptimizerEngine::ToggleSingleItemSync(id, itemId, nextEnable);
                    auto list = AppOptimizerEngine::ScanAllAppsSync();
                    { std::lock_guard<std::mutex> lk(dataMutex_); apps_ = std::move(list); }
                    if (cb_.onToast) cb_.onToast(L"Tối ưu ứng dụng", r.message, r.success);
                });
            }
            return true;
        }
    }
    return false;
}

bool AppOptimizerSubView::OnMouseUp(float, float) { return false; }

bool AppOptimizerSubView::OnMouseWheel(float x, float y, float delta) {
    if (!PtIn(lastBounds_, x, y)) return false;
    scroll_.OnWheelDelta(delta);
    return scroll_.IsAnimating();
}

UiCursor AppOptimizerSubView::GetDesiredCursor() const noexcept {
    return (hoverKind_ != HitKind::None) ? UiCursor::Hand : UiCursor::Arrow;
}

} // namespace volt
