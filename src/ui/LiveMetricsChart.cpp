#include "ui/LiveMetricsChart.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "ui/Theme.h"

namespace volt {

namespace {

template <typename T>
struct ScopedCom {
    T* ptr = nullptr;
    ScopedCom() noexcept = default;
    ~ScopedCom() noexcept {
        if (ptr) {
            ptr->Release();
        }
    }
    ScopedCom(const ScopedCom&) = delete;
    ScopedCom& operator=(const ScopedCom&) = delete;
    T** Put() noexcept {
        if (ptr) {
            ptr->Release();
            ptr = nullptr;
        }
        return &ptr;
    }
};

void AddCatmullRomSegments(
    ID2D1GeometrySink* sink,
    const std::vector<D2D1_POINT_2F>& pts,
    float minY,
    float maxY) noexcept {
    const size_t n = pts.size();
    if (n < 2) {
        return;
    }

    for (size_t i = 0; i + 1 < n; ++i) {
        const D2D1_POINT_2F& p0 = pts[(i > 0) ? (i - 1) : 0];
        const D2D1_POINT_2F& p1 = pts[i];
        const D2D1_POINT_2F& p2 = pts[i + 1];
        const D2D1_POINT_2F& p3 = pts[(i + 2 < n) ? (i + 2) : (n - 1)];

        D2D1_POINT_2F c1{
            p1.x + (p2.x - p0.x) / 6.0f,
            (std::clamp)(p1.y + (p2.y - p0.y) / 6.0f, minY, maxY)
        };
        D2D1_POINT_2F c2{
            p2.x - (p3.x - p1.x) / 6.0f,
            (std::clamp)(p2.y - (p3.y - p1.y) / 6.0f, minY, maxY)
        };

        sink->AddBezier(D2D1::BezierSegment(c1, c2, p2));
    }
}

} // namespace

void LiveMetricsChart::RenderCard(
    const UiResources& ui,
    const D2D1_RECT_F& cardRect,
    const ChartCardSpec& spec) {
    if (!ui.rt || !ui.brush ||
        cardRect.right <= cardRect.left + 8.0f ||
        cardRect.bottom <= cardRect.top + 8.0f) {
        return;
    }

    const float alphaScale = (std::clamp)(ui.contentAlpha, 0.0f, 1.0f);
    if (alphaScale <= 0.001f) {
        return;
    }

    // 1. Soft Blended White -> Ice-Blue Card Shell (#FFFFFF -> #F7FBFF, 14px radius, 1px #D6E7F9 border)
    {
        bool filledGradient = false;
        D2D1_GRADIENT_STOP cardStops[2]{};
        cardStops[0].position = 0.0f;
        cardStops[0].color    = draw::ApplyContentAlpha(ui, Theme::BG_CARD_TOP);
        cardStops[1].position = 1.0f;
        cardStops[1].color    = draw::ApplyContentAlpha(ui, Theme::BG_CARD_BOTTOM);

        ScopedCom<ID2D1GradientStopCollection> cardStopColl;
        if (SUCCEEDED(ui.rt->CreateGradientStopCollection(
                cardStops,
                2,
                D2D1_GAMMA_2_2,
                D2D1_EXTEND_MODE_CLAMP,
                cardStopColl.Put())) && cardStopColl.ptr) {
            ScopedCom<ID2D1LinearGradientBrush> cardBrush;
            if (SUCCEEDED(ui.rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(
                        D2D1::Point2F(cardRect.left, cardRect.top),
                        D2D1::Point2F(cardRect.left, cardRect.bottom)
                    ),
                    cardStopColl.ptr,
                    cardBrush.Put())) && cardBrush.ptr) {
                ui.rt->FillRoundedRectangle(
                    D2D1::RoundedRect(cardRect, Theme::RADIUS_CARD, Theme::RADIUS_CARD),
                    cardBrush.ptr
                );
                filledGradient = true;
            }
        }
        if (!filledGradient) {
            draw::FillRoundRect(ui, cardRect, Theme::RADIUS_CARD, Theme::BG_CARD);
        }
        draw::DrawRoundRect(ui, cardRect, Theme::RADIUS_CARD, Theme::BORDER_DEFAULT, 1.0f);
    }

    constexpr float kPadX     = 18.0f;
    constexpr float kPadTop   = 14.0f;
    constexpr float kPadBot   = 14.0f;
    constexpr float kHeaderH  = 30.0f;

    const float innerL = cardRect.left + kPadX;
    const float innerR = cardRect.right - kPadX;
    const float headerT = cardRect.top + kPadTop;
    const float headerB = headerT + kHeaderH;

    // 2. Header Row: Color Dot (8px) + Title + Muted Subtitle | Right-aligned 24px SemiBold Value
    IDWriteTextFormat* valueFmt = ui.fontBigMetric ? ui.fontBigMetric : ui.fontMetric;
    const float valueW = valueFmt
        ? (std::min)(
              (innerR - innerL) * 0.55f,
              draw::MeasureTextWidth(ui, spec.valueText, valueFmt, 240.0f) + 6.0f)
        : 0.0f;

    const float leftZoneR = (std::max)(innerL + 24.0f, innerR - valueW - 10.0f);

    const float dotCx = innerL + 4.0f;
    const float dotCy = (headerT + headerB) * 0.5f;
    draw::FillCircle(ui, dotCx, dotCy, 4.0f, spec.lineColor);

    const float titleL = innerL + 15.0f;
    const float titleW = ui.fontCardTitle
        ? draw::MeasureTextWidth(ui, spec.title, ui.fontCardTitle, 140.0f) + 2.0f
        : 40.0f;
    const float titleR = (std::min)(titleL + titleW, leftZoneR);

    if (ui.fontCardTitle && titleR > titleL) {
        draw::DrawTextClipped(
            ui,
            spec.title,
            ui.fontCardTitle,
            D2D1::RectF(titleL, headerT, titleR, headerB),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    const float subL = titleR + 8.0f;
    if (ui.fontSmall && !spec.subtitle.empty() && leftZoneR > subL + 12.0f) {
        draw::DrawTextClipped(
            ui,
            spec.subtitle,
            ui.fontSmall,
            D2D1::RectF(subL, headerT + 1.0f, leftZoneR, headerB),
            Theme::TEXT_MUTED,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    if (valueFmt && !spec.valueText.empty()) {
        draw::DrawTextClipped(
            ui,
            spec.valueText,
            valueFmt,
            D2D1::RectF(leftZoneR + 4.0f, headerT - 2.0f, innerR, headerB + 2.0f),
            Theme::TEXT_PRIMARY,
            DWRITE_TEXT_ALIGNMENT_TRAILING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER
        );
    }

    // 3. Graph Area
    const float graphL = innerL;
    const float graphR = innerR;
    const float graphT = headerB + 10.0f;
    const float graphB = cardRect.bottom - kPadBot;
    const float graphW = graphR - graphL;
    const float graphH = graphB - graphT;

    if (graphW < 20.0f || graphH < 24.0f) {
        return;
    }

    // Resolve ID2D1Factory safely (prefer UiResources::factory, fallback to rt->GetFactory)
    ID2D1Factory* factory = ui.factory;
    ScopedCom<ID2D1Factory> fallbackFactory;
    if (!factory) {
        ui.rt->GetFactory(fallbackFactory.Put());
        factory = fallbackFactory.ptr;
    }
    if (!factory) {
        return;
    }

    // 3a. 3 Subtle Dashed Horizontal Gridlines at 25%, 50%, 75%
    {
        ScopedCom<ID2D1StrokeStyle> dashStyle;
        const float dashes[2] = {3.0f, 4.0f};
        const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_FLAT,
            D2D1_CAP_STYLE_FLAT,
            D2D1_CAP_STYLE_FLAT,
            D2D1_LINE_JOIN_MITER,
            10.0f,
            D2D1_DASH_STYLE_CUSTOM,
            0.0f
        );
        (void)factory->CreateStrokeStyle(props, dashes, 2, dashStyle.Put());

        ui.brush->SetColor(draw::ApplyContentAlpha(ui, Theme::CHART_GRID_LINE));
        const float levels[3] = {0.25f, 0.50f, 0.75f};
        for (float lvl : levels) {
            const float y = std::floor(graphB - lvl * graphH) + 0.5f;
            ui.rt->DrawLine(
                D2D1::Point2F(graphL, y),
                D2D1::Point2F(graphR, y),
                ui.brush,
                1.0f,
                dashStyle.ptr
            );
        }
    }

    // 3b. Build Chart Points (0..100 mapped cleanly into [graphT + 4, graphB - 4])
    if (!spec.points || spec.points->empty()) {
        return;
    }

    constexpr size_t kMaxSlots = 60;
    const auto& raw = *spec.points;
    const size_t total = raw.size();
    const size_t startIdx = (total > kMaxSlots) ? (total - kMaxSlots) : 0;
    const size_t count = total - startIdx;

    const float padV = 5.0f;
    const float usableH = (std::max)(8.0f, graphH - padV * 2.0f);
    const float minY = graphT + padV;
    const float maxY = graphB - padV;

    // Right-aligned fixed step across 60 slots (smooth rolling telemetry without rubber-banding)
    const float stepX = (graphW - 6.0f) / static_cast<float>(kMaxSlots - 1);
    const float anchorR = graphR - 5.0f;

    std::vector<D2D1_POINT_2F> pts;
    pts.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const float val = (std::clamp)(raw[startIdx + i], 0.0f, 100.0f);
        const float x = (std::max)(
            graphL,
            anchorR - static_cast<float>(count - 1 - i) * stepX
        );
        const float y = maxY - (val / 100.0f) * usableH;
        pts.push_back(D2D1::Point2F(x, y));
    }

    const D2D1_ANTIALIAS_MODE prevAa = ui.rt->GetAntialiasMode();
    ui.rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    if (pts.size() >= 2) {
        // 3c. Closed Soft Sky-Blue Vertical Gradient Area Fill (ZERO PushLayer)
        ScopedCom<ID2D1PathGeometry> fillGeo;
        if (SUCCEEDED(factory->CreatePathGeometry(fillGeo.Put())) && fillGeo.ptr) {
            ScopedCom<ID2D1GeometrySink> sink;
            if (SUCCEEDED(fillGeo.ptr->Open(sink.Put())) && sink.ptr) {
                sink.ptr->BeginFigure(D2D1::Point2F(pts.front().x, graphB), D2D1_FIGURE_BEGIN_FILLED);
                sink.ptr->AddLine(pts.front());
                AddCatmullRomSegments(sink.ptr, pts, minY, maxY);
                sink.ptr->AddLine(D2D1::Point2F(pts.back().x, graphB));
                sink.ptr->EndFigure(D2D1_FIGURE_END_CLOSED);

                if (SUCCEEDED(sink.ptr->Close())) {
                    D2D1_GRADIENT_STOP stops[2]{};
                    stops[0].position = 0.0f;
                    stops[0].color = Theme::WithAlpha(
                        spec.lineColor,
                        (std::clamp)(spec.fillTopAlpha, 0.0f, 1.0f) * alphaScale
                    );
                    stops[1].position = 1.0f;
                    stops[1].color = Theme::WithAlpha(spec.lineColor, 0.0f);

                    ScopedCom<ID2D1GradientStopCollection> stopColl;
                    if (SUCCEEDED(ui.rt->CreateGradientStopCollection(
                            stops,
                            2,
                            D2D1_GAMMA_2_2,
                            D2D1_EXTEND_MODE_CLAMP,
                            stopColl.Put())) && stopColl.ptr) {
                        ScopedCom<ID2D1LinearGradientBrush> gradBrush;
                        if (SUCCEEDED(ui.rt->CreateLinearGradientBrush(
                                D2D1::LinearGradientBrushProperties(
                                    D2D1::Point2F(0.0f, graphT),
                                    D2D1::Point2F(0.0f, graphB)
                                ),
                                stopColl.ptr,
                                gradBrush.Put())) && gradBrush.ptr) {
                            ui.rt->FillGeometry(fillGeo.ptr, gradBrush.ptr);
                        }
                    }
                }
            }
        }

        // 3d. Smooth Catmull-Rom Cubic Bezier Spline Stroke (2.0px)
        ScopedCom<ID2D1PathGeometry> lineGeo;
        if (SUCCEEDED(factory->CreatePathGeometry(lineGeo.Put())) && lineGeo.ptr) {
            ScopedCom<ID2D1GeometrySink> sink;
            if (SUCCEEDED(lineGeo.ptr->Open(sink.Put())) && sink.ptr) {
                sink.ptr->BeginFigure(pts.front(), D2D1_FIGURE_BEGIN_HOLLOW);
                AddCatmullRomSegments(sink.ptr, pts, minY, maxY);
                sink.ptr->EndFigure(D2D1_FIGURE_END_OPEN);

                if (SUCCEEDED(sink.ptr->Close())) {
                    ScopedCom<ID2D1StrokeStyle> roundStyle;
                    const D2D1_STROKE_STYLE_PROPERTIES lineProps = D2D1::StrokeStyleProperties(
                        D2D1_CAP_STYLE_ROUND,
                        D2D1_CAP_STYLE_ROUND,
                        D2D1_CAP_STYLE_ROUND,
                        D2D1_LINE_JOIN_ROUND
                    );
                    (void)factory->CreateStrokeStyle(lineProps, nullptr, 0, roundStyle.Put());

                    ui.brush->SetColor(draw::ApplyContentAlpha(ui, spec.lineColor));
                    ui.rt->DrawGeometry(lineGeo.ptr, ui.brush, 2.0f, roundStyle.ptr);
                }
            }
        }
    }

    // 3e. Latest-Point Indicator Dot (4.5px fill + 2px #FFFFFF outer ring)
    const D2D1_POINT_2F& latest = pts.back();
    draw::FillCircle(ui, latest.x, latest.y, 6.5f, Theme::BG_CARD);
    draw::FillCircle(ui, latest.x, latest.y, 4.5f, spec.lineColor);

    ui.rt->SetAntialiasMode(prevAa);
}

} // namespace volt
