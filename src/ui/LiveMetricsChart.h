#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d2d1.h>

#include <string>
#include <vector>

#include "views/ViewBase.h"

namespace volt {

struct ChartCardSpec {
    std::wstring title;                         // e.g. L"CPU" or L"RAM"
    std::wstring subtitle;                      // e.g. L"i3-1115G4 · 3.0 GHz" or L"1 kênh · 8.0 GB"
    std::wstring valueText;                     // e.g. L"24%" or L"4.1 / 7.7 GB"
    D2D1_COLOR_F lineColor{};                   // Theme::CHART_CPU_LINE or Theme::CHART_RAM_LINE
    float fillTopAlpha = 0.22f;                 // 0.22 for CPU, 0.20 for RAM
    const std::vector<float>* points = nullptr; // 0..100 values, up to 60 points
};

class LiveMetricsChart {
public:
    static void RenderCard(
        const UiResources& ui,
        const D2D1_RECT_F& cardRect,
        const ChartCardSpec& spec);
};

} // namespace volt
