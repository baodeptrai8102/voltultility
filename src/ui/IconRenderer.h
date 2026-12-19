#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d2d1.h>

#include "engine/TweakTypes.h"
#include "views/ViewBase.h"

namespace volt::icons {

// Pre-build & cache device-independent Direct2D stroke style + normalized vector path geometries.
// Safe to call multiple times; call DiscardResources() before releasing the ID2D1Factory.
void EnsureResources(ID2D1Factory* factory) noexcept;
void DiscardResources() noexcept;

// Draw any of the 21 contextual Direct2D tweak icons centered inside `rect`.
// Automatically respects draw::ApplyContentAlpha(ui, color) and preserves RT transform/AA state.
void DrawTweakIcon(
    const UiResources& ui,
    IconType icon,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color,
    float strokeWidth = 1.7f) noexcept;

// Draw one of the 4 sidebar group icons (Overview, Hardware, Network, Advanced).
void DrawGroupIcon(
    const UiResources& ui,
    TweakMainGroup group,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color,
    float strokeWidth = 1.7f) noexcept;

// Compact utility vector glyphs for 3-tier risk badges, search input, and primary action buttons.
void DrawShieldMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept;

void DrawShieldCheckMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept;

void DrawWarnTriangleMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept;

void DrawShieldAlertMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept;

void DrawSearchGlass(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept;

void DrawSparkleMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept;

// Legacy alias redirected cleanly to DrawSparkleMini (ZERO lightning bolts rendered anywhere).
void DrawBoltMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept;

void DrawLockMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    const D2D1_COLOR_F& color) noexcept;

void DrawChevronMini(
    const UiResources& ui,
    const D2D1_RECT_F& rect,
    bool expandedUp,
    const D2D1_COLOR_F& color) noexcept;

} // namespace volt::icons
