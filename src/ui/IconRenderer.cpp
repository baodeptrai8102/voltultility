#include "ui/IconRenderer.h"

#include <algorithm>

namespace volt::icons {

namespace {

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

struct CachedIconResources {
    ID2D1Factory*       factory      = nullptr;
    ID2D1StrokeStyle*   roundStroke  = nullptr;

    // Pre-built normalized 24x24 viewBox geometries (ZERO per-frame D2D allocations!)
    ID2D1PathGeometry*  geoSparkle   = nullptr;
    ID2D1PathGeometry*  geoBell      = nullptr;
    ID2D1PathGeometry*  geoGaugeArc  = nullptr;
    ID2D1PathGeometry*  geoShield    = nullptr;
    ID2D1PathGeometry*  geoEye       = nullptr;
    ID2D1PathGeometry*  geoLayers    = nullptr;
    ID2D1PathGeometry*  geoWifi      = nullptr;
    ID2D1PathGeometry*  geoWrench      = nullptr;
    ID2D1PathGeometry*  geoWarnTri     = nullptr;
    ID2D1PathGeometry*  geoLockShackle = nullptr;

    void ReleaseAll() noexcept {
        SafeRelease(geoLockShackle);
        SafeRelease(geoWarnTri);
        SafeRelease(geoWrench);
        SafeRelease(geoWifi);
        SafeRelease(geoLayers);
        SafeRelease(geoEye);
        SafeRelease(geoShield);
        SafeRelease(geoGaugeArc);
        SafeRelease(geoBell);
        SafeRelease(geoSparkle);
        SafeRelease(roundStroke);
        factory = nullptr;
    }
};

CachedIconResources g_cache;

// Build a single open or closed path using a builder callback receiving ID2D1GeometrySink*.
template <typename Fn>
ID2D1PathGeometry* BuildPath(ID2D1Factory* factory, Fn&& buildFn) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }
    buildFn(sink);
    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

void BuildAllGeometries(ID2D1Factory* factory) noexcept {
    // 1. Sparkles: primary 4-point curved star centered at (10.2, 12.2)
    g_cache.geoSparkle = BuildPath(factory, [](ID2D1GeometrySink* s) {
        s->BeginFigure(D2D1::Point2F(10.2f, 4.2f), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(11.3f, 11.1f), D2D1::Point2F(17.8f, 12.2f)));
        s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(11.3f, 13.3f), D2D1::Point2F(10.2f, 20.2f)));
        s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(9.1f, 13.3f), D2D1::Point2F(2.6f, 12.2f)));
        s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(9.1f, 11.1f), D2D1::Point2F(10.2f, 4.2f)));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
    });

    // 2. Bell silhouette (dome + flared rim + clapper)
    g_cache.geoBell = BuildPath(factory, [](ID2D1GeometrySink* s) {
        // Bell body
        s->BeginFigure(D2D1::Point2F(6.5f, 10.5f), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddArc(D2D1::ArcSegment(
            D2D1::Point2F(17.5f, 10.5f),
            D2D1::SizeF(5.5f, 5.8f),
            0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE,
            D2D1_ARC_SIZE_SMALL
        ));
        s->AddLine(D2D1::Point2F(17.5f, 14.0f));
        s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(17.5f, 16.0f), D2D1::Point2F(19.6f, 16.8f)));
        s->AddLine(D2D1::Point2F(4.4f, 16.8f));
        s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(6.5f, 16.0f), D2D1::Point2F(6.5f, 14.0f)));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);

        // Bottom clapper arc
        s->BeginFigure(D2D1::Point2F(9.8f, 19.2f), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(12.0f, 21.4f), D2D1::Point2F(14.2f, 19.2f)));
        s->EndFigure(D2D1_FIGURE_END_OPEN);
    });

    // 3. Gauge outer speedometer arc (~240 degrees centered at (12, 13.8), r=8.2)
    g_cache.geoGaugeArc = BuildPath(factory, [](ID2D1GeometrySink* s) {
        // Start at 150 deg (lower-left) -> sweep clockwise 240 deg to 30 deg (lower-right)
        // cos(150)=-0.866, sin(150)=0.5 => (12 - 7.10, 13.8 + 4.10) = (4.90, 17.90)
        // cos(30)=+0.866,  sin(30)=0.5  => (12 + 7.10, 13.8 + 4.10) = (19.10, 17.90)
        s->BeginFigure(D2D1::Point2F(4.90f, 17.90f), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddArc(D2D1::ArcSegment(
            D2D1::Point2F(19.10f, 17.90f),
            D2D1::SizeF(8.2f, 8.2f),
            0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE,
            D2D1_ARC_SIZE_LARGE
        ));
        s->EndFigure(D2D1_FIGURE_END_OPEN);
    });

    // 5. Heraldic Shield
    g_cache.geoShield = BuildPath(factory, [](ID2D1GeometrySink* s) {
        s->BeginFigure(D2D1::Point2F(12.0f, 3.0f), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddLine(D2D1::Point2F(19.2f, 5.8f));
        s->AddLine(D2D1::Point2F(19.2f, 11.4f));
        s->AddBezier(D2D1::BezierSegment(
            D2D1::Point2F(19.2f, 16.0f),
            D2D1::Point2F(16.0f, 19.3f),
            D2D1::Point2F(12.0f, 21.0f)
        ));
        s->AddBezier(D2D1::BezierSegment(
            D2D1::Point2F(8.0f, 19.3f),
            D2D1::Point2F(4.8f, 16.0f),
            D2D1::Point2F(4.8f, 11.4f)
        ));
        s->AddLine(D2D1::Point2F(4.8f, 5.8f));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
    });

    // 6. Almond Eye outline
    g_cache.geoEye = BuildPath(factory, [](ID2D1GeometrySink* s) {
        s->BeginFigure(D2D1::Point2F(2.8f, 12.0f), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(12.0f, 4.6f), D2D1::Point2F(21.2f, 12.0f)));
        s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(12.0f, 19.4f), D2D1::Point2F(2.8f, 12.0f)));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
    });

    // 7. Layers (3 stacked isometric planes)
    g_cache.geoLayers = BuildPath(factory, [](ID2D1GeometrySink* s) {
        // Top diamond
        s->BeginFigure(D2D1::Point2F(12.0f, 3.6f), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddLine(D2D1::Point2F(20.4f, 7.9f));
        s->AddLine(D2D1::Point2F(12.0f, 12.2f));
        s->AddLine(D2D1::Point2F(3.6f, 7.9f));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);

        // Middle chevron
        s->BeginFigure(D2D1::Point2F(3.6f, 12.2f), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddLine(D2D1::Point2F(12.0f, 16.4f));
        s->AddLine(D2D1::Point2F(20.4f, 12.2f));
        s->EndFigure(D2D1_FIGURE_END_OPEN);

        // Bottom chevron
        s->BeginFigure(D2D1::Point2F(3.6f, 16.2f), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddLine(D2D1::Point2F(12.0f, 20.4f));
        s->AddLine(D2D1::Point2F(20.4f, 16.2f));
        s->EndFigure(D2D1_FIGURE_END_OPEN);
    });

    // 8. Wi-Fi (3 concentric upper arcs centered at (12, 18.2), spanning -135 deg to -45 deg)
    g_cache.geoWifi = BuildPath(factory, [](ID2D1GeometrySink* s) {
        constexpr float cx = 12.0f;
        constexpr float cy = 18.2f;
        constexpr float kDiag = 0.70710678f;

        const float radii[3] = { 12.0f, 8.2f, 4.4f };
        for (float r : radii) {
            const float dx = r * kDiag;
            const float dy = r * kDiag;
            s->BeginFigure(D2D1::Point2F(cx - dx, cy - dy), D2D1_FIGURE_BEGIN_HOLLOW);
            s->AddArc(D2D1::ArcSegment(
                D2D1::Point2F(cx + dx, cy - dy),
                D2D1::SizeF(r, r),
                0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE,
                D2D1_ARC_SIZE_SMALL
            ));
            s->EndFigure(D2D1_FIGURE_END_OPEN);
        }
    });

    // 9. Wrench (mathematically symmetric diagonal mechanic spanner along x + y = 24)
    g_cache.geoWrench = BuildPath(factory, [](ID2D1GeometrySink* s) {
        s->BeginFigure(D2D1::Point2F(15.8f, 4.4f), D2D1_FIGURE_BEGIN_HOLLOW);
        // Open C-jaw facing upper-right
        s->AddLine(D2D1::Point2F(13.0f, 7.2f));
        s->AddLine(D2D1::Point2F(16.8f, 11.0f));
        s->AddLine(D2D1::Point2F(19.6f, 8.2f));
        // Outer right cheek of spanner head
        s->AddBezier(D2D1::BezierSegment(
            D2D1::Point2F(21.4f, 11.0f),
            D2D1::Point2F(18.4f, 14.8f),
            D2D1::Point2F(14.4f, 13.4f)
        ));
        // Shaft down-left to rounded handle end
        s->AddLine(D2D1::Point2F(7.6f, 20.2f));
        s->AddArc(D2D1::ArcSegment(
            D2D1::Point2F(3.8f, 16.4f),
            D2D1::SizeF(2.7f, 2.7f),
            0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE,
            D2D1_ARC_SIZE_SMALL
        ));
        // Shaft up-right to left cheek of head
        s->AddLine(D2D1::Point2F(10.6f, 9.6f));
        s->AddBezier(D2D1::BezierSegment(
            D2D1::Point2F(9.2f, 5.6f),
            D2D1::Point2F(13.0f, 2.6f),
            D2D1::Point2F(15.8f, 4.4f)
        ));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
    });

    // 10. Warning Triangle (soft rounded corners)
    g_cache.geoWarnTri = BuildPath(factory, [](ID2D1GeometrySink* s) {
        s->BeginFigure(D2D1::Point2F(10.8f, 4.4f), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(12.0f, 2.5f), D2D1::Point2F(13.2f, 4.4f)));
        s->AddLine(D2D1::Point2F(20.6f, 17.8f));
        s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(21.5f, 19.6f), D2D1::Point2F(19.4f, 19.6f)));
        s->AddLine(D2D1::Point2F(4.6f, 19.6f));
        s->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(2.5f, 19.6f), D2D1::Point2F(3.4f, 17.8f)));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
    });

    // 11. Mini Padlock Shackle (rounded top arch)
    g_cache.geoLockShackle = BuildPath(factory, [](ID2D1GeometrySink* s) {
        s->BeginFigure(D2D1::Point2F(8.2f, 10.6f), D2D1_FIGURE_BEGIN_HOLLOW);
        s->AddLine(D2D1::Point2F(8.2f, 7.6f));
        s->AddArc(D2D1::ArcSegment(
            D2D1::Point2F(15.8f, 7.6f),
            D2D1::SizeF(3.8f, 3.8f),
            0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE,
            D2D1_ARC_SIZE_SMALL
        ));
        s->AddLine(D2D1::Point2F(15.8f, 10.6f));
        s->EndFigure(D2D1_FIGURE_END_OPEN);
    });
}

struct IconDrawScope {
    ID2D1RenderTarget*  rt      = nullptr;
    D2D1_MATRIX_3X2_F   prevTx{};
    D2D1_ANTIALIAS_MODE prevAa  = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE;
    float               localSw = 1.7f;
    bool                valid   = false;

    IconDrawScope(
        const UiResources& ui,
        const D2D1_RECT_F& rect,
        const D2D1_COLOR_F& color,
        float strokeWidth) noexcept {
        if (!ui.rt || !ui.brush || strokeWidth <= 0.0f) {
            return;
        }
        const float w = rect.right - rect.left;
        const float h = rect.bottom - rect.top;
        const float side = (std::min)(w, h);
        if (side <= 1.0f) {
            return;
        }

        const D2D1_COLOR_F effective = draw::ApplyContentAlpha(ui, color);
        if (effective.a <= 0.001f) {
            return;
        }

        if (ui.factory && (!g_cache.roundStroke || g_cache.factory != ui.factory)) {
            EnsureResources(ui.factory);
        }

        rt = ui.rt;
        rt->GetTransform(&prevTx);
        prevAa = rt->GetAntialiasMode();

        const float s  = side / 24.0f;
        const float ox = rect.left + (w - side) * 0.5f;
        const float oy = rect.top  + (h - side) * 0.5f;

        const D2D1::Matrix3x2F localTx =
            D2D1::Matrix3x2F::Scale(s, s) *
            D2D1::Matrix3x2F::Translation(ox, oy) *
            D2D1::Matrix3x2F(
                prevTx._11, prevTx._12,
                prevTx._21, prevTx._22,
                prevTx._31, prevTx._32
            );

        rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        rt->SetTransform(localTx);
        ui.brush->SetColor(effective);

        localSw = strokeWidth / s;
        valid = true;
    }

    ~IconDrawScope() noexcept {
        if (valid && rt) {
            rt->SetTransform(prevTx);
            rt->SetAntialiasMode(prevAa);
        }
    }

    IconDrawScope(const IconDrawScope&) = delete;
    IconDrawScope& operator=(const IconDrawScope&) = delete;
};

inline void Line(ID2D1RenderTarget* rt, ID2D1Brush* br, float x1, float y1, float x2, float y2, float sw) noexcept {
    rt->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), br, sw, g_cache.roundStroke);
}

inline void Circle(ID2D1RenderTarget* rt, ID2D1Brush* br, float cx, float cy, float r, float sw) noexcept {
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), br, sw, g_cache.roundStroke);
}

inline void FillDot(ID2D1RenderTarget* rt, ID2D1Brush* br, float cx, float cy, float r) noexcept {
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), br);
}

inline void RoundRect(ID2D1RenderTarget* rt, ID2D1Brush* br, float l, float t, float r, float b, float rad, float sw) noexcept {
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(l, t, r, b), rad, rad), br, sw, g_cache.roundStroke);
}

} // namespace

void EnsureResources(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return;
    }
    if (g_cache.factory == factory && g_cache.roundStroke != nullptr) {
        return;
    }

    g_cache.ReleaseAll();
    g_cache.factory = factory;

    const D2D1_STROKE_STYLE_PROPERTIES strokeProps = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND,
        D2D1_CAP_STYLE_ROUND,
        D2D1_CAP_STYLE_ROUND,
        D2D1_LINE_JOIN_ROUND,
        2.0f,
        D2D1_DASH_STYLE_SOLID,
        0.0f
    );
    (void)factory->CreateStrokeStyle(strokeProps, nullptr, 0, &g_cache.roundStroke);

    BuildAllGeometries(factory);
}

void DiscardResources() noexcept {
    g_cache.ReleaseAll();
}

void DrawTweakIcon(
    const UiResources& ui,
    IconType icon,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color,
    float strokeWidth) noexcept {
    IconDrawScope scope(ui, rect, color, strokeWidth);
    if (!scope.valid) {
        return;
    }

    ID2D1RenderTarget* rt = scope.rt;
    ID2D1Brush* br        = ui.brush;
    const float sw        = scope.localSw;
    ID2D1StrokeStyle* st  = g_cache.roundStroke;

    switch (icon) {
        case IconType::Sparkles: {
            if (g_cache.geoSparkle) {
                rt->DrawGeometry(g_cache.geoSparkle, br, sw, st);
            }
            // Secondary crisp mini-star upper-right
            Line(rt, br, 18.6f, 3.6f, 18.6f, 8.0f, sw * 0.88f);
            Line(rt, br, 16.4f, 5.8f, 20.8f, 5.8f, sw * 0.88f);
            // Tiny accent sparkle dot lower-right
            FillDot(rt, br, 18.8f, 17.8f, sw * 0.60f);
            break;
        }

        case IconType::Sliders: {
            // Track 1 (knob at x = 8.8)
            Line(rt, br, 3.4f, 6.2f, 6.6f, 6.2f, sw);
            Circle(rt, br, 8.8f, 6.2f, 2.1f, sw);
            Line(rt, br, 11.0f, 6.2f, 20.6f, 6.2f, sw);
            // Track 2 (knob at x = 15.6)
            Line(rt, br, 3.4f, 12.0f, 13.4f, 12.0f, sw);
            Circle(rt, br, 15.6f, 12.0f, 2.1f, sw);
            Line(rt, br, 17.8f, 12.0f, 20.6f, 12.0f, sw);
            // Track 3 (knob at x = 10.6)
            Line(rt, br, 3.4f, 17.8f, 8.4f, 17.8f, sw);
            Circle(rt, br, 10.6f, 17.8f, 2.1f, sw);
            Line(rt, br, 12.8f, 17.8f, 20.6f, 17.8f, sw);
            break;
        }

        case IconType::Layout: {
            RoundRect(rt, br, 3.4f, 4.0f, 20.6f, 20.0f, 2.4f, sw);
            Line(rt, br, 3.4f, 9.4f, 20.6f, 9.4f, sw);
            Line(rt, br, 9.4f, 9.4f, 9.4f, 20.0f, sw);
            break;
        }

        case IconType::Search: {
            Circle(rt, br, 10.6f, 10.6f, 6.2f, sw);
            Line(rt, br, 15.2f, 15.2f, 20.2f, 20.2f, sw);
            break;
        }

        case IconType::BellOff: {
            if (g_cache.geoBell) {
                rt->DrawGeometry(g_cache.geoBell, br, sw, st);
            }
            Line(rt, br, 3.8f, 3.8f, 20.2f, 20.2f, sw);
            break;
        }

        case IconType::Zap:
        case IconType::Gauge: {
            if (g_cache.geoGaugeArc) {
                rt->DrawGeometry(g_cache.geoGaugeArc, br, sw, st);
            }
            // Subtle top & side dial ticks
            Line(rt, br, 12.0f, 5.8f, 12.0f, 7.6f, sw * 0.85f);
            Line(rt, br, 5.4f, 12.6f, 7.1f, 13.0f, sw * 0.85f);
            Line(rt, br, 18.6f, 12.6f, 16.9f, 13.0f, sw * 0.85f);
            // Needle + center hub
            Line(rt, br, 12.0f, 14.4f, 16.6f, 9.4f, sw);
            FillDot(rt, br, 12.0f, 14.4f, sw * 0.72f);
            break;
        }

        case IconType::Shield: {
            if (g_cache.geoShield) {
                rt->DrawGeometry(g_cache.geoShield, br, sw, st);
            }
            break;
        }

        case IconType::EyeOff: {
            if (g_cache.geoEye) {
                rt->DrawGeometry(g_cache.geoEye, br, sw, st);
            }
            Circle(rt, br, 12.0f, 12.0f, 2.5f, sw);
            Line(rt, br, 3.8f, 3.8f, 20.2f, 20.2f, sw);
            break;
        }

        case IconType::Apps: {
            RoundRect(rt, br, 3.8f, 3.8f, 10.2f, 10.2f, 1.8f, sw);
            RoundRect(rt, br, 13.8f, 3.8f, 20.2f, 10.2f, 1.8f, sw);
            RoundRect(rt, br, 3.8f, 13.8f, 10.2f, 20.2f, 1.8f, sw);
            RoundRect(rt, br, 13.8f, 13.8f, 20.2f, 20.2f, 1.8f, sw);
            break;
        }

        case IconType::Clock: {
            Circle(rt, br, 12.0f, 12.0f, 8.4f, sw);
            Line(rt, br, 12.0f, 12.0f, 12.0f, 7.0f, sw);
            Line(rt, br, 12.0f, 12.0f, 15.8f, 14.2f, sw);
            break;
        }

        case IconType::Mouse: {
            RoundRect(rt, br, 6.6f, 3.2f, 17.4f, 20.8f, 5.4f, sw);
            Line(rt, br, 12.0f, 7.0f, 12.0f, 10.6f, sw);
            break;
        }

        case IconType::Keyboard: {
            RoundRect(rt, br, 2.8f, 5.6f, 21.2f, 18.4f, 2.2f, sw);
            // Row 1 keys
            Line(rt, br, 6.2f, 9.6f, 7.0f, 9.6f, sw);
            Line(rt, br, 10.0f, 9.6f, 10.8f, 9.6f, sw);
            Line(rt, br, 13.6f, 9.6f, 14.4f, 9.6f, sw);
            Line(rt, br, 17.2f, 9.6f, 18.0f, 9.6f, sw);
            // Row 2 keys
            Line(rt, br, 6.8f, 12.6f, 7.6f, 12.6f, sw);
            Line(rt, br, 10.6f, 12.6f, 11.4f, 12.6f, sw);
            Line(rt, br, 14.4f, 12.6f, 15.2f, 12.6f, sw);
            Line(rt, br, 17.4f, 12.6f, 18.0f, 12.6f, sw);
            // Spacebar
            Line(rt, br, 8.0f, 15.6f, 16.0f, 15.6f, sw);
            break;
        }

        case IconType::Layers: {
            if (g_cache.geoLayers) {
                rt->DrawGeometry(g_cache.geoLayers, br, sw, st);
            }
            break;
        }

        case IconType::Cpu: {
            RoundRect(rt, br, 6.6f, 6.6f, 17.4f, 17.4f, 1.8f, sw);
            RoundRect(rt, br, 9.8f, 9.8f, 14.2f, 14.2f, 0.7f, sw * 0.85f);
            // Top & bottom pins
            Line(rt, br, 9.6f, 3.4f, 9.6f, 6.4f, sw);
            Line(rt, br, 14.4f, 3.4f, 14.4f, 6.4f, sw);
            Line(rt, br, 9.6f, 17.6f, 9.6f, 20.6f, sw);
            Line(rt, br, 14.4f, 17.6f, 14.4f, 20.6f, sw);
            // Left & right pins
            Line(rt, br, 3.4f, 9.6f, 6.4f, 9.6f, sw);
            Line(rt, br, 3.4f, 14.4f, 6.4f, 14.4f, sw);
            Line(rt, br, 17.6f, 9.6f, 20.6f, 9.6f, sw);
            Line(rt, br, 17.6f, 14.4f, 20.6f, 14.4f, sw);
            break;
        }

        case IconType::Monitor: {
            RoundRect(rt, br, 3.0f, 4.2f, 21.0f, 15.8f, 2.0f, sw);
            Line(rt, br, 12.0f, 15.8f, 12.0f, 19.6f, sw);
            Line(rt, br, 8.0f, 19.6f, 16.0f, 19.6f, sw);
            break;
        }

        case IconType::MemoryStick: {
            RoundRect(rt, br, 3.0f, 6.8f, 21.0f, 16.0f, 1.8f, sw);
            // 3 memory IC modules
            RoundRect(rt, br, 5.6f, 9.6f, 8.4f, 13.2f, 0.6f, sw * 0.82f);
            RoundRect(rt, br, 10.6f, 9.6f, 13.4f, 13.2f, 0.6f, sw * 0.82f);
            RoundRect(rt, br, 15.6f, 9.6f, 18.4f, 13.2f, 0.6f, sw * 0.82f);
            // Bottom contact pins
            Line(rt, br, 6.4f, 16.2f, 6.4f, 19.0f, sw);
            Line(rt, br, 10.2f, 16.2f, 10.2f, 19.0f, sw);
            Line(rt, br, 13.8f, 16.2f, 13.8f, 19.0f, sw);
            Line(rt, br, 17.6f, 16.2f, 17.6f, 19.0f, sw);
            break;
        }

        case IconType::HardDrive: {
            RoundRect(rt, br, 3.2f, 4.4f, 20.8f, 19.6f, 2.2f, sw);
            Line(rt, br, 3.4f, 13.6f, 20.6f, 13.6f, sw);
            // Subtle platter arc hint in upper bay
            Circle(rt, br, 12.0f, 9.0f, 2.0f, sw * 0.80f);
            // Front bay activity slot & LEDs
            Line(rt, br, 6.4f, 16.6f, 10.8f, 16.6f, sw);
            FillDot(rt, br, 14.4f, 16.6f, sw * 0.56f);
            FillDot(rt, br, 17.4f, 16.6f, sw * 0.56f);
            break;
        }

        case IconType::Wifi: {
            if (g_cache.geoWifi) {
                rt->DrawGeometry(g_cache.geoWifi, br, sw, st);
            }
            FillDot(rt, br, 12.0f, 18.2f, sw * 0.72f);
            break;
        }

        case IconType::Globe: {
            Circle(rt, br, 12.0f, 12.0f, 8.4f, sw);
            // Meridian ellipse
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(12.0f, 12.0f), 4.0f, 8.4f), br, sw * 0.90f, st);
            // Equator & subtle latitude chords
            Line(rt, br, 3.6f, 12.0f, 20.4f, 12.0f, sw * 0.90f);
            Line(rt, br, 5.2f, 8.0f, 18.8f, 8.0f, sw * 0.78f);
            Line(rt, br, 5.2f, 16.0f, 18.8f, 16.0f, sw * 0.78f);
            break;
        }

        case IconType::Wrench: {
            if (g_cache.geoWrench) {
                rt->DrawGeometry(g_cache.geoWrench, br, sw, st);
            }
            break;
        }

        default: {
            // Safe fallback: Sliders
            Line(rt, br, 3.4f, 8.0f, 20.6f, 8.0f, sw);
            Line(rt, br, 3.4f, 16.0f, 20.6f, 16.0f, sw);
            Circle(rt, br, 9.0f, 8.0f, 2.0f, sw);
            Circle(rt, br, 15.0f, 16.0f, 2.0f, sw);
            break;
        }
    }
}

void DrawGroupIcon(
    const UiResources& ui,
    TweakMainGroup group,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color,
    float strokeWidth) noexcept {
    switch (group) {
        case TweakMainGroup::Overview:
            DrawTweakIcon(ui, IconType::Gauge, rect, color, strokeWidth);
            break;
        case TweakMainGroup::Hardware:
            DrawTweakIcon(ui, IconType::Cpu, rect, color, strokeWidth);
            break;
        case TweakMainGroup::Network:
            DrawTweakIcon(ui, IconType::Globe, rect, color, strokeWidth);
            break;
        case TweakMainGroup::Advanced:
        default:
            DrawTweakIcon(ui, IconType::Wrench, rect, color, strokeWidth);
            break;
    }
}

void DrawShieldCheckMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept {
    IconDrawScope scope(ui, rect, color, 1.6f);
    if (!scope.valid) {
        return;
    }
    if (g_cache.geoShield) {
        scope.rt->DrawGeometry(g_cache.geoShield, ui.brush, scope.localSw, g_cache.roundStroke);
    }
    // Delicate mini checkmark inside the safe shield
    Line(scope.rt, ui.brush, 8.8f, 12.2f, 11.1f, 14.5f, scope.localSw * 0.92f);
    Line(scope.rt, ui.brush, 11.1f, 14.5f, 15.6f, 9.6f, scope.localSw * 0.92f);
}

void DrawShieldMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept {
    DrawShieldCheckMini(ui, rect, color);
}

void DrawWarnTriangleMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept {
    IconDrawScope scope(ui, rect, color, 1.6f);
    if (!scope.valid) {
        return;
    }
    if (g_cache.geoWarnTri) {
        scope.rt->DrawGeometry(g_cache.geoWarnTri, ui.brush, scope.localSw, g_cache.roundStroke);
    }
    Line(scope.rt, ui.brush, 12.0f, 9.2f, 12.0f, 13.6f, scope.localSw * 0.95f);
    FillDot(scope.rt, ui.brush, 12.0f, 16.5f, scope.localSw * 0.62f);
}

void DrawShieldAlertMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept {
    IconDrawScope scope(ui, rect, color, 1.6f);
    if (!scope.valid) {
        return;
    }
    if (g_cache.geoShield) {
        scope.rt->DrawGeometry(g_cache.geoShield, ui.brush, scope.localSw, g_cache.roundStroke);
    }
    // Crisp exclamation mark inside danger shield
    Line(scope.rt, ui.brush, 12.0f, 8.0f, 12.0f, 13.2f, scope.localSw * 0.95f);
    FillDot(scope.rt, ui.brush, 12.0f, 16.2f, scope.localSw * 0.64f);
}

void DrawSearchGlass(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept {
    DrawTweakIcon(ui, IconType::Search, rect, color, 1.65f);
}

void DrawSparkleMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept {
    IconDrawScope scope(ui, rect, color, 1.6f);
    if (!scope.valid) {
        return;
    }
    if (g_cache.geoSparkle) {
        scope.rt->DrawGeometry(g_cache.geoSparkle, ui.brush, scope.localSw, g_cache.roundStroke);
    }
    Line(scope.rt, ui.brush, 18.6f, 3.8f, 18.6f, 8.2f, scope.localSw * 0.88f);
    Line(scope.rt, ui.brush, 16.4f, 6.0f, 20.8f, 6.0f, scope.localSw * 0.88f);
}

void DrawBoltMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept {
    DrawSparkleMini(ui, rect, color);
}

void DrawLockMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept {
    IconDrawScope scope(ui, rect, color, 1.65f);
    if (!scope.valid) {
        return;
    }
    if (g_cache.geoLockShackle) {
        scope.rt->DrawGeometry(g_cache.geoLockShackle, ui.brush, scope.localSw, g_cache.roundStroke);
    }
    RoundRect(scope.rt, ui.brush, 5.2f, 10.6f, 18.8f, 20.4f, 2.2f, scope.localSw);
    FillDot(scope.rt, ui.brush, 12.0f, 15.5f, scope.localSw * 0.70f);
}

void DrawChevronMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    bool expandedUp,
    const D2D1_COLOR_F& color) noexcept {
    IconDrawScope scope(ui, rect, color, 1.75f);
    if (!scope.valid) {
        return;
    }
    if (expandedUp) {
        Line(scope.rt, ui.brush, 6.5f, 14.5f, 12.0f, 9.0f, scope.localSw);
        Line(scope.rt, ui.brush, 12.0f, 9.0f, 17.5f, 14.5f, scope.localSw);
    } else {
        Line(scope.rt, ui.brush, 6.5f, 9.5f, 12.0f, 15.0f, scope.localSw);
        Line(scope.rt, ui.brush, 12.0f, 15.0f, 17.5f, 9.5f, scope.localSw);
    }
}

} // namespace volt::icons
