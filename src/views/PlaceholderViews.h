#pragma once

#include <array>
#include <string_view>

#include "views/ViewBase.h"

namespace volt {

struct PlaceholderFeature {
    std::wstring_view title;
    std::wstring_view detail;
};

class PlaceholderViewBase : public ViewBase {
public:
    PlaceholderViewBase(std::wstring_view title,
                        std::wstring_view subtitle,
                        std::wstring_view phaseBadge,
                        std::wstring_view summary,
                        std::array<PlaceholderFeature, 3> features) noexcept;
    ~PlaceholderViewBase() override = default;

    void Render(const UiResources& ui, const D2D1_RECT_F& bounds) override;

private:
    std::wstring_view title_;
    std::wstring_view subtitle_;
    std::wstring_view phaseBadge_;
    std::wstring_view summary_;
    std::array<PlaceholderFeature, 3> features_;
};

class TweaksView final : public PlaceholderViewBase {
public:
    TweaksView() noexcept;
    ~TweaksView() override = default;
};

class GamesView final : public PlaceholderViewBase {
public:
    GamesView() noexcept;
    ~GamesView() override = default;
};

class SystemView final : public PlaceholderViewBase {
public:
    SystemView() noexcept;
    ~SystemView() override = default;
};

} // namespace volt
