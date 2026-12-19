#include "views/PlaceholderViews.h"

namespace volt {

PlaceholderViewBase::PlaceholderViewBase(std::wstring_view title,
                                         std::wstring_view subtitle,
                                         std::wstring_view phaseBadge,
                                         std::wstring_view summary,
                                         std::array<PlaceholderFeature, 3> features) noexcept
    : title_(title),
      subtitle_(subtitle),
      phaseBadge_(phaseBadge),
      summary_(summary),
      features_(features) {}

void PlaceholderViewBase::Render(const UiResources& ui, const D2D1_RECT_F& bounds) {
    // Tabs 1, 2, 3, 4 are intentionally 100% blank in Phase 1.
    (void)ui;
    (void)bounds;
}

TweaksView::TweaksView() noexcept
    : PlaceholderViewBase(L"", L"", L"", L"", std::array<PlaceholderFeature, 3>{{{L"", L""}, {L"", L""}, {L"", L""}}}) {}

GamesView::GamesView() noexcept
    : PlaceholderViewBase(L"", L"", L"", L"", std::array<PlaceholderFeature, 3>{{{L"", L""}, {L"", L""}, {L"", L""}}}) {}

SystemView::SystemView() noexcept
    : PlaceholderViewBase(L"", L"", L"", L"", std::array<PlaceholderFeature, 3>{{{L"", L""}, {L"", L""}, {L"", L""}}}) {}

} // namespace volt
