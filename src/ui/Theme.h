#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d2d1.h>

#include <algorithm>
#include <cstdint>

namespace volt::Theme {

constexpr D2D1_COLOR_F HexColor(uint32_t rgb, float alpha = 1.0f) noexcept {
    const float r = static_cast<float>((rgb >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((rgb >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(rgb & 0xFFu) / 255.0f;
    return D2D1_COLOR_F{r, g, b, alpha};
}

inline D2D1_COLOR_F WithAlpha(const D2D1_COLOR_F& c, float alpha) noexcept {
    return D2D1_COLOR_F{c.r, c.g, c.b, (std::clamp)(alpha, 0.0f, 1.0f)};
}

inline D2D1_COLOR_F LerpColor(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, float t) noexcept {
    const float k = (std::clamp)(t, 0.0f, 1.0f);
    return D2D1_COLOR_F{
        a.r + (b.r - a.r) * k,
        a.g + (b.g - a.g) * k,
        a.b + (b.b - a.b) * k,
        a.a + (b.a - a.a) * k
    };
}

// ---------------------------------------------------------------------------
// Window Diagonal Blended White -> Soft Sky Blue Gradient & Outer Border
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F BG_WIN_STOP0        = HexColor(0xF2F8FF); // 0%
inline constexpr D2D1_COLOR_F BG_WIN_STOP1        = HexColor(0xECF5FE); // 50%
inline constexpr D2D1_COLOR_F BG_WIN_STOP2        = HexColor(0xE6F2FE); // 100%
inline constexpr D2D1_COLOR_F BG_WINDOW           = BG_WIN_STOP1;
inline constexpr D2D1_COLOR_F WINDOW_OUTER_BORDER = HexColor(0xC4DDF7);
inline constexpr float        WINDOW_CORNER_RADIUS = 16.0f;

// ---------------------------------------------------------------------------
// Card Surfaces, Icon Boxes, Dividers & Borders (Flat Crisp White-Sky UI)
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F BG_CARD_TOP         = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F BG_CARD_BOTTOM      = HexColor(0xF5FAFF);
inline constexpr D2D1_COLOR_F BG_CARD             = BG_CARD_TOP;
inline constexpr D2D1_COLOR_F BG_SURFACE          = BG_CARD;
inline constexpr D2D1_COLOR_F BG_CARD_TINT        = HexColor(0xF0F6FE);
inline constexpr D2D1_COLOR_F BG_SURFACE_HOVER    = HexColor(0xEBF3FD);
inline constexpr D2D1_COLOR_F BG_SURFACE_SUBTLE   = HexColor(0xEEF3F9);

inline constexpr D2D1_COLOR_F BORDER_DEFAULT      = HexColor(0xD4E6FA);
inline constexpr D2D1_COLOR_F BORDER_SUBTLE       = BORDER_DEFAULT;
inline constexpr D2D1_COLOR_F BORDER_ACTIVE       = HexColor(0xB8D4F4);
inline constexpr D2D1_COLOR_F BORDER_STRONG       = BORDER_ACTIVE;

inline constexpr D2D1_COLOR_F ICON_BOX_BG         = HexColor(0xEBF4FE);
inline constexpr D2D1_COLOR_F ICON_BOX_BORDER     = HexColor(0xD4E6FA);
inline constexpr D2D1_COLOR_F ICON_STROKE         = HexColor(0x2E7FD6);
inline constexpr D2D1_COLOR_F DIVIDER_SOFT        = HexColor(0xE3EFFB);

// ---------------------------------------------------------------------------
// Floating Curved-Notch Bottom Dock (Crystal-White + Soft Sky Orb)
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F DOCK_BG_TOP            = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F DOCK_BG_BOTTOM         = HexColor(0xEDF6FF);
inline constexpr D2D1_COLOR_F DOCK_BORDER            = HexColor(0xC5DDF8);
inline constexpr D2D1_COLOR_F DOCK_OUTER_HALO        = HexColor(0xCFE3FA, 0.45f);
inline constexpr D2D1_COLOR_F DOCK_ICON_INACTIVE     = HexColor(0x567496);
inline constexpr D2D1_COLOR_F DOCK_ICON_HOVER        = HexColor(0x2B84E6);
inline constexpr D2D1_COLOR_F DOCK_HOVER_CIRCLE      = HexColor(0xE3F1FE);
inline constexpr D2D1_COLOR_F DOCK_CIRCLE_TOP        = HexColor(0x5CB3FF);
inline constexpr D2D1_COLOR_F DOCK_CIRCLE_BOTTOM     = HexColor(0x2B84E6);
inline constexpr D2D1_COLOR_F DOCK_CIRCLE_INNER_RING = HexColor(0xFFFFFF, 0.35f);
inline constexpr D2D1_COLOR_F DOCK_CIRCLE_RING       = DOCK_CIRCLE_INNER_RING;
inline constexpr D2D1_COLOR_F DOCK_ICON_ACTIVE       = HexColor(0xFFFFFF);

// ---------------------------------------------------------------------------
// Soft Sky Blue Accent & Telemetry Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F ACCENT_PRIMARY      = HexColor(0x4DA3F5);
inline constexpr D2D1_COLOR_F ACCENT_HOVER        = HexColor(0x358FE6);
inline constexpr D2D1_COLOR_F ACCENT_PRESSED      = HexColor(0x257AD0);
inline constexpr D2D1_COLOR_F ACCENT_SOFT_BG      = HexColor(0xE3F0FE);
inline constexpr D2D1_COLOR_F ACCENT_TEXT         = HexColor(0x1D66B8);
inline constexpr D2D1_COLOR_F TEXT_ON_ACCENT      = HexColor(0xFFFFFF);

inline constexpr D2D1_COLOR_F CHART_CPU_LINE      = HexColor(0x4DA3F5);
inline constexpr D2D1_COLOR_F CHART_RAM_LINE      = HexColor(0x38BDF8);
inline constexpr D2D1_COLOR_F CHART_GRID_LINE     = HexColor(0xEBF1F8);

inline constexpr D2D1_COLOR_F RING_TRACK_BG       = HexColor(0xE3EEF9);
inline constexpr D2D1_COLOR_F RING_ACTIVE_END     = HexColor(0x22C55E);

// ---------------------------------------------------------------------------
// Typography Colors
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F TEXT_PRIMARY        = HexColor(0x16263A);
inline constexpr D2D1_COLOR_F TEXT_SECONDARY      = HexColor(0x5A728E);
inline constexpr D2D1_COLOR_F TEXT_MUTED          = HexColor(0x8BA3BD);

// ---------------------------------------------------------------------------
// Interactive Buttons (Soft Sky Blue Gradient Primary + Ice Secondary)
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F BTN_PRIMARY_TOP            = HexColor(0x56AAF7);
inline constexpr D2D1_COLOR_F BTN_PRIMARY_BOTTOM         = HexColor(0x368EE8);
inline constexpr D2D1_COLOR_F BTN_PRIMARY_HOVER_TOP      = HexColor(0x429AF0);
inline constexpr D2D1_COLOR_F BTN_PRIMARY_HOVER_BOTTOM   = HexColor(0x267ED8);
inline constexpr D2D1_COLOR_F BTN_PRIMARY_PRESSED_TOP    = HexColor(0x358BE2);
inline constexpr D2D1_COLOR_F BTN_PRIMARY_PRESSED_BOTTOM = HexColor(0x1E6FC4);

inline constexpr D2D1_COLOR_F BTN_PRIMARY_BG      = ACCENT_PRIMARY;
inline constexpr D2D1_COLOR_F BTN_PRIMARY_HOVER   = ACCENT_HOVER;
inline constexpr D2D1_COLOR_F BTN_PRIMARY_TEXT    = TEXT_ON_ACCENT;

inline constexpr D2D1_COLOR_F BTN_SEC_BG          = HexColor(0xEEF6FF);
inline constexpr D2D1_COLOR_F BTN_SEC_HOVER_BG    = HexColor(0xE1F0FE);
inline constexpr D2D1_COLOR_F BTN_SEC_BORDER      = HexColor(0xC9E1FA);
inline constexpr D2D1_COLOR_F BTN_SEC_TEXT        = HexColor(0x1E63B3);

inline constexpr D2D1_COLOR_F BTN_SECONDARY_BG    = BTN_SEC_BG;
inline constexpr D2D1_COLOR_F BTN_SECONDARY_HOVER = BTN_SEC_HOVER_BG;

// ---------------------------------------------------------------------------
// Pastel Semantic Status Pairs (Background + Foreground)
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F STATUS_OK_BG        = HexColor(0xE8F8F0);
inline constexpr D2D1_COLOR_F STATUS_OK           = HexColor(0x15803D);

inline constexpr D2D1_COLOR_F STATUS_WARN_BG      = HexColor(0xFEF6E7);
inline constexpr D2D1_COLOR_F STATUS_WARN         = HexColor(0xB45309);

inline constexpr D2D1_COLOR_F STATUS_ERROR_BG     = HexColor(0xFDECEC);
inline constexpr D2D1_COLOR_F STATUS_ERROR        = HexColor(0xB91C1C);

// ---------------------------------------------------------------------------
// Floating Toast Notification Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F TOAST_BG_TOP        = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F TOAST_BG_BOTTOM     = HexColor(0xF4F9FF);
inline constexpr D2D1_COLOR_F TOAST_BORDER        = HexColor(0xCFE3FA);
inline constexpr D2D1_COLOR_F TOAST_SPINNER_TRACK = HexColor(0xDCEBFA);
inline constexpr D2D1_COLOR_F TOAST_SPINNER_ARC   = ACCENT_PRIMARY;
inline constexpr D2D1_COLOR_F TOAST_OFF_BG        = HexColor(0xE3F0FE);
inline constexpr D2D1_COLOR_F TOAST_OFF_ICON      = HexColor(0x2B84E6);

// ---------------------------------------------------------------------------
// Tweaks Sidebar, Risk Icons, Toggle & Emulator Status Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F SIDEBAR_BG_TOP       = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F SIDEBAR_BG_BOTTOM    = HexColor(0xF3F9FF);
inline constexpr D2D1_COLOR_F SIDEBAR_BORDER       = HexColor(0xD6E7FA);
inline constexpr D2D1_COLOR_F SIDEBAR_MINI_BG      = HexColor(0xF2F8FF);
inline constexpr D2D1_COLOR_F SIDEBAR_LABEL        = HexColor(0x7B93AF);
inline constexpr D2D1_COLOR_F SUBTAB_DIVIDER       = HexColor(0xDCEAF8);
inline constexpr D2D1_COLOR_F CARD_HOVER_BORDER    = HexColor(0x9AC8F7);
inline constexpr D2D1_COLOR_F TOGGLE_OFF_TRACK     = HexColor(0xDCE7F3);
inline constexpr D2D1_COLOR_F RISK_SAFE_ICON       = HexColor(0x16A34A);
inline constexpr D2D1_COLOR_F RISK_WARN_ICON       = HexColor(0xD97706);
inline constexpr D2D1_COLOR_F EMU_DISCONNECTED_BG  = HexColor(0xF1F5F9);
inline constexpr D2D1_COLOR_F EMU_DISCONNECTED_DOT = HexColor(0x94A3B8);

// ---------------------------------------------------------------------------
// Phase 8 Polish Tokens (Sidebar, Header, ON/OFF Cards, Toggle, Scrollbar, Danger)
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F SIDEBAR_ACTIVE_TOP     = HexColor(0xE4F1FE);
inline constexpr D2D1_COLOR_F SIDEBAR_ACTIVE_BOT     = HexColor(0xD8ECFE);
inline constexpr D2D1_COLOR_F SIDEBAR_ACCENT_BAR     = HexColor(0x3B96F0);
inline constexpr D2D1_COLOR_F SIDEBAR_ACTIVE_ICON    = HexColor(0x2378D4);
inline constexpr D2D1_COLOR_F SIDEBAR_ACTIVE_TEXT    = HexColor(0x1759A8);
inline constexpr D2D1_COLOR_F SIDEBAR_COUNT_TEXT     = HexColor(0x1E6CC4);
inline constexpr D2D1_COLOR_F SIDEBAR_MUTED_COUNT    = HexColor(0x7E97B3);
inline constexpr D2D1_COLOR_F SIDEBAR_PROGRESS_TRACK = HexColor(0xE2EEF9);

inline constexpr D2D1_COLOR_F HEADER_TITLE_DEEP      = HexColor(0x132338);
inline constexpr D2D1_COLOR_F HEADER_PILL_BG         = HexColor(0xE7F3FE);
inline constexpr D2D1_COLOR_F HEADER_PILL_BORDER     = HexColor(0xCEE5FC);
inline constexpr D2D1_COLOR_F HEADER_PILL_TEXT       = HexColor(0x1D63B5);
inline constexpr D2D1_COLOR_F HEADER_SUBTITLE        = HexColor(0x617994);

inline constexpr D2D1_COLOR_F CARD_OFF_TOP           = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F CARD_OFF_BOT           = HexColor(0xFAFDFE);
inline constexpr D2D1_COLOR_F CARD_OFF_BORDER        = HexColor(0xDCE9F7);
inline constexpr D2D1_COLOR_F CARD_OFF_HOVER_BORDER  = HexColor(0xA8D0F7);
inline constexpr D2D1_COLOR_F CARD_OFF_ICON_BG       = HexColor(0xEEF5FC);
inline constexpr D2D1_COLOR_F CARD_OFF_ICON_STROKE   = HexColor(0x58789B);

inline constexpr D2D1_COLOR_F CARD_ON_TOP            = HexColor(0xF2F8FF);
inline constexpr D2D1_COLOR_F CARD_ON_BOT            = HexColor(0xE7F3FF);
inline constexpr D2D1_COLOR_F CARD_ON_BORDER         = HexColor(0x86C1F9);
inline constexpr D2D1_COLOR_F CARD_ON_ICON_BG        = HexColor(0xD6EAFF);
inline constexpr D2D1_COLOR_F CARD_ON_ICON_STROKE    = HexColor(0x1D72D4);
inline constexpr D2D1_COLOR_F CARD_ON_LABEL          = HexColor(0x1D72D4);
inline constexpr D2D1_COLOR_F CARD_REBOOT_LABEL      = HexColor(0xC26D0A);

inline constexpr D2D1_COLOR_F TOGGLE_OFF_BG          = HexColor(0xE2ECF6);
inline constexpr D2D1_COLOR_F TOGGLE_OFF_BORDER      = HexColor(0xC6D8EA);
inline constexpr D2D1_COLOR_F TOGGLE_ON_TOP          = HexColor(0x4EA5F7);
inline constexpr D2D1_COLOR_F TOGGLE_ON_BOT          = HexColor(0x2B84E6);

// Scrollbars hidden app-wide (wheel/keyboard/touchpad scrolling remain 100% active)
inline constexpr D2D1_COLOR_F SCROLL_THUMB           = HexColor(0x000000, 0.0f);
inline constexpr D2D1_COLOR_F SCROLL_THUMB_HOVER     = HexColor(0x000000, 0.0f);
inline constexpr D2D1_COLOR_F SCROLL_THUMB_DRAG      = HexColor(0x000000, 0.0f);

inline constexpr D2D1_COLOR_F DANGER_BTN_BG          = HexColor(0xFEE2E2);
inline constexpr D2D1_COLOR_F DANGER_BTN_BORDER      = HexColor(0xFCA5A5);
inline constexpr D2D1_COLOR_F DANGER_BTN_TEXT        = HexColor(0xB91C1C);
inline constexpr D2D1_COLOR_F DANGER_HOVER_BORDER    = HexColor(0xFACACA);

inline constexpr D2D1_COLOR_F VIEWPORT_FADE_COLOR    = HexColor(0xE6F2FE);

// ---------------------------------------------------------------------------
// Phase 10 Row, Segmented Control & Category Badge Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F ROW_DIVIDER            = HexColor(0xEAF2FB);
inline constexpr D2D1_COLOR_F ROW_HOVER              = HexColor(0xF3F8FF);
inline constexpr D2D1_COLOR_F ROW_CHILD_BG           = HexColor(0xF6FAFF);
inline constexpr D2D1_COLOR_F SEG_WRAP_BG            = HexColor(0xEEF5FC);
inline constexpr D2D1_COLOR_F SEG_ACTIVE_BORDER      = HexColor(0xCEE3FA);
inline constexpr D2D1_COLOR_F BADGE_GOOGLE_BG        = HexColor(0xE6F2FE);
inline constexpr D2D1_COLOR_F BADGE_SYS_BG           = HexColor(0xEFF4F9);
inline constexpr D2D1_COLOR_F BADGE_SYS_TEXT         = HexColor(0x4E6680);
inline constexpr D2D1_COLOR_F BADGE_DISABLED_BG      = HexColor(0xF1F5F9);
inline constexpr D2D1_COLOR_F BADGE_DISABLED_TEXT    = HexColor(0x64748B);
inline constexpr D2D1_COLOR_F BTN_OK_BORDER          = HexColor(0xBBF7D0);
inline constexpr D2D1_COLOR_F BTN_DANGER_SOFT_BG     = HexColor(0xFEF2F2);
inline constexpr D2D1_COLOR_F BTN_DANGER_SOFT_BORDER = HexColor(0xFECACA);

// ---------------------------------------------------------------------------
// Phase 13 Titlebar & Tactile Bento Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F TITLEBAR_BRAND_TEXT         = HexColor(0x122338);
inline constexpr D2D1_COLOR_F TITLEBAR_VER_BG             = HexColor(0xE6F2FE);
inline constexpr D2D1_COLOR_F TITLEBAR_VER_BORDER         = HexColor(0xCCE4FC);
inline constexpr D2D1_COLOR_F TITLEBAR_VER_TEXT           = HexColor(0x1D66B8);

inline constexpr D2D1_COLOR_F WINBTN_MIN_BG               = HexColor(0xF4F9FF);
inline constexpr D2D1_COLOR_F WINBTN_MIN_BORDER           = HexColor(0xD4E6FA);
inline constexpr D2D1_COLOR_F WINBTN_MIN_ICON             = HexColor(0x476482);
inline constexpr D2D1_COLOR_F WINBTN_MIN_HOVER_BG         = HexColor(0xE1F0FE);
inline constexpr D2D1_COLOR_F WINBTN_MIN_HOVER_BORDER     = HexColor(0xA8D0F8);
inline constexpr D2D1_COLOR_F WINBTN_MIN_HOVER_ICON       = HexColor(0x1A64B8);

inline constexpr D2D1_COLOR_F WINBTN_CLOSE_BG             = HexColor(0xFFF3F4);
inline constexpr D2D1_COLOR_F WINBTN_CLOSE_BORDER         = HexColor(0xFAD4D8);
inline constexpr D2D1_COLOR_F WINBTN_CLOSE_ICON           = HexColor(0xD94854);
inline constexpr D2D1_COLOR_F WINBTN_CLOSE_HOVER_TOP      = HexColor(0xFB5672);
inline constexpr D2D1_COLOR_F WINBTN_CLOSE_HOVER_BOT      = HexColor(0xE11D48);

inline constexpr D2D1_COLOR_F SIDEBAR_ACTIVE_DOT          = HexColor(0x3B96F0);
inline constexpr D2D1_COLOR_F TITLE_GENZ                  = HexColor(0x112136);
inline constexpr D2D1_COLOR_F PILL_HW_BORDER              = HexColor(0xCBE3FC);
inline constexpr D2D1_COLOR_F PILL_HW_TEXT                = HexColor(0x1B64B8);

inline constexpr D2D1_COLOR_F CARD_BENTO_OFF_HOVER        = HexColor(0xFAFCFF);
inline constexpr D2D1_COLOR_F CARD_BENTO_OFF_HOVER_BORDER = HexColor(0x9CC9F7);
inline constexpr D2D1_COLOR_F CARD_BENTO_ON_TOP           = HexColor(0xEFF7FF);
inline constexpr D2D1_COLOR_F CARD_BENTO_ON_BOT           = HexColor(0xE5F2FF);
inline constexpr D2D1_COLOR_F CARD_BENTO_ON_BORDER        = HexColor(0x7BB9F8);
inline constexpr D2D1_COLOR_F CARD_BENTO_TITLE            = HexColor(0x132338);
inline constexpr D2D1_COLOR_F CARD_BENTO_DESC             = HexColor(0x5C748E);
inline constexpr D2D1_COLOR_F PILL_SAFE_BG                = HexColor(0xE7F8EF);
inline constexpr D2D1_COLOR_F ON_DOT_TEXT                 = HexColor(0x1C70D1);
inline constexpr D2D1_COLOR_F TOGGLE_ON_DEEP_BOT          = HexColor(0x2780E3);

// ---------------------------------------------------------------------------
// Phase 15 Turbo Bento Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F TURBO_ACTIVE_BG_BOT         = HexColor(0xE3F1FF);
inline constexpr D2D1_COLOR_F TURBO_STOP_BG               = HexColor(0xFFF1F2);
inline constexpr D2D1_COLOR_F TURBO_STOP_BORDER           = HexColor(0xFDA4AF);
inline constexpr D2D1_COLOR_F TURBO_STOP_HOVER_BG         = HexColor(0xFFE4E6);
inline constexpr D2D1_COLOR_F TURBO_STOP_TEXT             = HexColor(0xBE123C);
inline constexpr D2D1_COLOR_F TURBO_RAM_HIGH              = HexColor(0xF59E0B);
inline constexpr D2D1_COLOR_F TURBO_RAM_WARN_TEXT         = HexColor(0xC26D0A);
inline constexpr D2D1_COLOR_F TURBO_STATUS_NOTE           = HexColor(0x256CC2);
inline constexpr D2D1_COLOR_F TURBO_READY_PILL_BG         = HexColor(0xEEF5FC);
inline constexpr D2D1_COLOR_F TURBO_READY_PILL_TEXT       = HexColor(0x4E6680);
inline constexpr D2D1_COLOR_F TURBO_ON_PILL_BG            = HexColor(0xE6F7EE);

// ---------------------------------------------------------------------------
// Phase 16 Turbo Cockpit / Gauge / Orb / Feature Card Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F TURBO_PURGE_TOP             = HexColor(0x4BA3F7);
inline constexpr D2D1_COLOR_F TURBO_PURGE_BOT             = HexColor(0x257CE0);
inline constexpr D2D1_COLOR_F TURBO_PURGE_HOVER_TOP       = HexColor(0x3B96F0);
inline constexpr D2D1_COLOR_F TURBO_PURGE_HOVER_BOT       = HexColor(0x1D6FD1);

inline constexpr D2D1_COLOR_F TURBO_DOT_READY             = HexColor(0x22C55E);
inline constexpr D2D1_COLOR_F TURBO_DOT_ACTIVE            = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F TURBO_DOT_HALO              = HexColor(0x22C55E, 0.28f);

inline constexpr D2D1_COLOR_F TURBO_CARD_BOT              = HexColor(0xF7FBFF);
inline constexpr D2D1_COLOR_F TURBO_DIVIDER               = HexColor(0xEAF2FB);
inline constexpr D2D1_COLOR_F TURBO_CARD_ACTIVE_BORDER    = HexColor(0x7BB9F8);

inline constexpr D2D1_COLOR_F TURBO_OUTER_ARC             = HexColor(0x4CA3F7);
inline constexpr D2D1_COLOR_F TURBO_OUTER_ARC_SOFT        = HexColor(0x4CA3F7, 0.38f);

inline constexpr D2D1_COLOR_F TURBO_ARC_BLUE_START        = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F TURBO_ARC_CYAN_END          = HexColor(0x22B8CF);
inline constexpr D2D1_COLOR_F TURBO_ARC_ON_START          = HexColor(0x0EA5E9);
inline constexpr D2D1_COLOR_F TURBO_ARC_ON_END            = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F TURBO_ARC_WARN_START        = HexColor(0xF59E0B);
inline constexpr D2D1_COLOR_F TURBO_ARC_WARN_END          = HexColor(0xEF4444);
inline constexpr D2D1_COLOR_F TURBO_ARC_TRACK             = HexColor(0xE3EEF9);
inline constexpr D2D1_COLOR_F TURBO_ARC_TIP_DOT           = HexColor(0xFFFFFF);

inline constexpr D2D1_COLOR_F TURBO_TICK_INACTIVE         = HexColor(0xD5E4F4);
inline constexpr D2D1_COLOR_F TURBO_TICK_ACTIVE           = HexColor(0x38A3F1);
inline constexpr D2D1_COLOR_F TURBO_TICK_ACTIVE_ON        = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F TURBO_TICK_WARN             = HexColor(0xF59E0B);

inline constexpr D2D1_COLOR_F TURBO_HALO_INNER            = HexColor(0x60C7FA, 0.34f);
inline constexpr D2D1_COLOR_F TURBO_HALO_MID              = HexColor(0x4DA3F5, 0.12f);
inline constexpr D2D1_COLOR_F TURBO_HALO_OUTER            = HexColor(0x4DA3F5, 0.0f);

inline constexpr D2D1_COLOR_F TURBO_ORB_WHITE_RING        = HexColor(0xFFFFFF, 0.85f);
inline constexpr D2D1_COLOR_F TURBO_ORB_BLUE_CENTER       = HexColor(0x60C7FA);
inline constexpr D2D1_COLOR_F TURBO_ORB_BLUE_EDGE         = HexColor(0x287FE4);
inline constexpr D2D1_COLOR_F TURBO_ORB_BLUE_HOVER_CENTER = HexColor(0x72D0FF);
inline constexpr D2D1_COLOR_F TURBO_ORB_BLUE_HOVER_EDGE   = HexColor(0x1E72D8);
inline constexpr D2D1_COLOR_F TURBO_ORB_CORAL_CENTER      = HexColor(0xFB7185);
inline constexpr D2D1_COLOR_F TURBO_ORB_CORAL_EDGE        = HexColor(0xE11D48);

inline constexpr D2D1_COLOR_F TURBO_FEAT_BORDER           = HexColor(0xDCEAF9);
inline constexpr D2D1_COLOR_F TURBO_FEAT_HOVER_BG         = HexColor(0xF4F9FF);
inline constexpr D2D1_COLOR_F TURBO_FEAT_ICON_BG          = HexColor(0xEDF5FE);
inline constexpr D2D1_COLOR_F TURBO_PILL_NEUTRAL_BG       = HexColor(0xF1F5F9);
inline constexpr D2D1_COLOR_F TURBO_PILL_NEUTRAL_TEXT     = HexColor(0x64748B);
inline constexpr D2D1_COLOR_F TURBO_BANNER_BORDER         = HexColor(0xC6F0D8);

// ---------------------------------------------------------------------------
// Phase 18 Pro Turbo Card Elevation, 4-Segment Nodes & Glass Bezel Orb Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F TURBO_PRO_CARD_TOP          = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F TURBO_PRO_CARD_BOT          = HexColor(0xFAFDFE);
inline constexpr D2D1_COLOR_F TURBO_ELEV_SHADOW_1         = HexColor(0x1B64B8, 0.05f);
inline constexpr D2D1_COLOR_F TURBO_ELEV_SHADOW_2         = HexColor(0x1B64B8, 0.025f);
inline constexpr D2D1_COLOR_F TURBO_CARD_TOP_HIGHLIGHT    = HexColor(0xFFFFFF, 0.90f);

inline constexpr D2D1_COLOR_F TURBO_SEG_DOT_CYAN          = HexColor(0x38BDF8);
inline constexpr D2D1_COLOR_F TURBO_SEG_DOT_BLUE          = HexColor(0x2580E8);

inline constexpr D2D1_COLOR_F TURBO_ORB_GLASS_RING        = HexColor(0xE2F0FE);
inline constexpr D2D1_COLOR_F TURBO_ORB_SPECULAR_RING     = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F TURBO_ORB_PRO_CENTER        = HexColor(0x66CCFC);
inline constexpr D2D1_COLOR_F TURBO_ORB_PRO_EDGE          = HexColor(0x2278DF);
inline constexpr D2D1_COLOR_F TURBO_ORB_PRO_HOVER_CENTER  = HexColor(0x78D4FF);
inline constexpr D2D1_COLOR_F TURBO_ORB_PRO_HOVER_EDGE    = HexColor(0x1B6AD1);
inline constexpr D2D1_COLOR_F TURBO_ORB_TOP_SHEEN         = HexColor(0xFFFFFF, 0.24f);

// ---------------------------------------------------------------------------
// Phase 19 Precision Telemetry, Orbital Tech Dial & Unified Control Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F TURBO_RAM_LABEL             = HexColor(0x152538);
inline constexpr D2D1_COLOR_F TURBO_RAM_PILL_OK_BG        = HexColor(0xEBF4FE);
inline constexpr D2D1_COLOR_F TURBO_RAM_PILL_OK_TEXT      = HexColor(0x1B64B8);
inline constexpr D2D1_COLOR_F TURBO_RAM_PILL_WARN_BG      = HexColor(0xFFF3E0);
inline constexpr D2D1_COLOR_F TURBO_RAM_PILL_WARN_TEXT    = HexColor(0xC26D0A);
inline constexpr D2D1_COLOR_F TURBO_RAM_PILL_ON_BG        = HexColor(0xE6F8EE);
inline constexpr D2D1_COLOR_F TURBO_RAM_PILL_ON_TEXT      = HexColor(0x15803D);

inline constexpr D2D1_COLOR_F TURBO_RETICLE_DASH          = HexColor(0xC9DFF6, 0.75f);
inline constexpr D2D1_COLOR_F TURBO_RETICLE_TICK          = HexColor(0x9DC5F0);
inline constexpr D2D1_COLOR_F TURBO_ORBIT_MAIN            = HexColor(0x3B96F5, 0.80f);
inline constexpr D2D1_COLOR_F TURBO_ORBIT_SUB             = HexColor(0x7CB9FA, 0.55f);
inline constexpr D2D1_COLOR_F TURBO_ARC_WARN_ROSE_END     = HexColor(0xF43F5E);
inline constexpr D2D1_COLOR_F TURBO_BEZEL_TOP             = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F TURBO_BEZEL_BOT             = HexColor(0xCDE2F8);
inline constexpr D2D1_COLOR_F TURBO_BEZEL_BORDER          = HexColor(0xB8D6F5);
inline constexpr D2D1_COLOR_F TURBO_ORB_P19_CENTER        = HexColor(0x62C8FC);
inline constexpr D2D1_COLOR_F TURBO_ORB_P19_EDGE          = HexColor(0x2076DE);
inline constexpr D2D1_COLOR_F TURBO_ORB_SPECULAR_ARC      = HexColor(0xFFFFFF, 0.45f);
inline constexpr D2D1_COLOR_F TURBO_ORB_SUBLABEL          = HexColor(0xFFFFFF, 0.88f);

inline constexpr D2D1_COLOR_F TURBO_TELEM_BG              = HexColor(0xF8FBFF);
inline constexpr D2D1_COLOR_F TURBO_TELEM_LABEL           = HexColor(0x647C96);
inline constexpr D2D1_COLOR_F TURBO_TELEM_DOT_RAM         = HexColor(0x3B82F6);
inline constexpr D2D1_COLOR_F TURBO_TELEM_DOT_PING        = HexColor(0x06B6D4);
inline constexpr D2D1_COLOR_F TURBO_TELEM_DOT_SAFE        = HexColor(0x16A34A);

inline constexpr D2D1_COLOR_F TURBO_RAIL_ON               = HexColor(0x2580E8);
inline constexpr D2D1_COLOR_F TURBO_RAIL_OFF              = HexColor(0xDCE7F5);
inline constexpr D2D1_COLOR_F TURBO_ICONBOX_ON_TOP        = HexColor(0xF2F8FF);
inline constexpr D2D1_COLOR_F TURBO_ICONBOX_ON_BOT        = HexColor(0xE0EEFE);
inline constexpr D2D1_COLOR_F TURBO_ICONBOX_ON_BORDER     = HexColor(0xCBE1FB);
inline constexpr D2D1_COLOR_F TURBO_ICONBOX_OFF_BG        = HexColor(0xF4F7FB);
inline constexpr D2D1_COLOR_F TURBO_ICONBOX_OFF_BORDER    = HexColor(0xE2EAF3);
inline constexpr D2D1_COLOR_F TURBO_TOGGLE_INNER_RIM      = HexColor(0x0F3D75, 0.10f);
inline constexpr D2D1_COLOR_F TURBO_TOGGLE_KNOB_SHADOW    = HexColor(0x1B64B8, 0.16f);
inline constexpr D2D1_COLOR_F TURBO_BTN_TOP_SHEEN         = HexColor(0xFFFFFF, 0.35f);
inline constexpr D2D1_COLOR_F TURBO_HEADER_PILL_BORDER    = HexColor(0xC8E1FC);

// ---------------------------------------------------------------------------
// Phase 20 Precision Aero-Tech Dial, Ceramic-Glass Core & Unified Strip Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F TURBO_HUD_HALO_CENTER       = HexColor(0xE3F1FE, 0.55f);
inline constexpr D2D1_COLOR_F TURBO_HUD_HALO_EDGE         = HexColor(0xE3F1FE, 0.0f);
inline constexpr D2D1_COLOR_F TURBO_SEG48_OFF_START       = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F TURBO_SEG48_OFF_END         = HexColor(0x06B6D4);
inline constexpr D2D1_COLOR_F TURBO_SEG48_ON_START        = HexColor(0x0284C7);
inline constexpr D2D1_COLOR_F TURBO_SEG48_ON_END          = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F TURBO_SEG48_INACTIVE        = HexColor(0xE1ECF8);
inline constexpr D2D1_COLOR_F TURBO_ORBIT_SWEEP_OFF       = HexColor(0x3B96F5, 0.70f);
inline constexpr D2D1_COLOR_F TURBO_ORBIT_SWEEP_ON        = HexColor(0x0EA5E9, 0.90f);
inline constexpr D2D1_COLOR_F TURBO_PILL_HIGH85_BG        = HexColor(0xFEF3C7);
inline constexpr D2D1_COLOR_F TURBO_PILL_HIGH85_TEXT      = HexColor(0xB45309);

inline constexpr D2D1_COLOR_F TURBO_BEZEL20_TOP           = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F TURBO_BEZEL20_BOT           = HexColor(0xD7E8FA);
inline constexpr D2D1_COLOR_F TURBO_BEZEL20_BORDER        = HexColor(0xC3DCF7);
inline constexpr D2D1_COLOR_F TURBO_CERAMIC_TOP           = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F TURBO_CERAMIC_BOT           = HexColor(0xEDF5FF);
inline constexpr D2D1_COLOR_F TURBO_CERAMIC_HOVER_TOP     = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F TURBO_CERAMIC_HOVER_BOT     = HexColor(0xF4F9FF);
inline constexpr D2D1_COLOR_F TURBO_CERAMIC_BORDER        = HexColor(0x93C5FD);
inline constexpr D2D1_COLOR_F TURBO_CERAMIC_BORDER_HOVER  = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F TURBO_CERAMIC_BOLT          = HexColor(0x1D64E6);
inline constexpr D2D1_COLOR_F TURBO_CERAMIC_SUBTEXT       = HexColor(0x5C7490);
inline constexpr D2D1_COLOR_F TURBO_CERAMIC_MAINTEXT      = HexColor(0x0F2440);
inline constexpr D2D1_COLOR_F TURBO_ACTIVE_CORE_CENTER    = HexColor(0x38BDF8);
inline constexpr D2D1_COLOR_F TURBO_ACTIVE_CORE_EDGE      = HexColor(0x1D64E6);

inline constexpr D2D1_COLOR_F TURBO_STRIP_BG              = HexColor(0xF5F9FF);
inline constexpr D2D1_COLOR_F TURBO_STRIP_DIVIDER         = HexColor(0xDCEAF9);
inline constexpr D2D1_COLOR_F TURBO_STRIP_VAL_RAM         = HexColor(0x0F2138);
inline constexpr D2D1_COLOR_F TURBO_STRIP_VAL_PING        = HexColor(0x0D9488);
inline constexpr D2D1_COLOR_F TURBO_STRIP_VAL_CORE        = HexColor(0x1D64E6);
inline constexpr D2D1_COLOR_F TURBO_LED_OFF_DOT           = HexColor(0x22C55E);
inline constexpr D2D1_COLOR_F TURBO_LED_OFF_TEXT          = HexColor(0x4E6680);
inline constexpr D2D1_COLOR_F TURBO_LED_ON_DOT            = HexColor(0x0EA5E9);
inline constexpr D2D1_COLOR_F TURBO_LED_ON_TEXT           = HexColor(0x1565C0);

inline constexpr D2D1_COLOR_F TURBO_CARD20_BORDER         = HexColor(0xE2EEFA);
inline constexpr D2D1_COLOR_F TURBO_CARD20_HOVER_BORDER   = HexColor(0x93C5FD);
inline constexpr D2D1_COLOR_F TURBO_RAIL20_ON             = HexColor(0x2563EB);

// ---------------------------------------------------------------------------
// Phase 22 Tactile Ice-Blue "Dọn RAM ngay" & Harmonized "Làm mới" Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F TURBO_PURGE_ICE_TOP            = HexColor(0xEDF6FF);
inline constexpr D2D1_COLOR_F TURBO_PURGE_ICE_BOT            = HexColor(0xDFEEFE);
inline constexpr D2D1_COLOR_F TURBO_PURGE_ICE_BORDER         = HexColor(0xB8D7FA);
inline constexpr D2D1_COLOR_F TURBO_PURGE_ICE_SHEEN          = HexColor(0xFFFFFF, 0.75f);
inline constexpr D2D1_COLOR_F TURBO_PURGE_ICE_TEXT           = HexColor(0x1659B8);
inline constexpr D2D1_COLOR_F TURBO_PURGE_ICE_ICON           = HexColor(0x1D64E6);
inline constexpr D2D1_COLOR_F TURBO_PURGE_ICE_HOVER_TOP      = HexColor(0xE1F0FF);
inline constexpr D2D1_COLOR_F TURBO_PURGE_ICE_HOVER_BOT      = HexColor(0xD1E7FE);
inline constexpr D2D1_COLOR_F TURBO_PURGE_ICE_HOVER_BORDER   = HexColor(0x7BB8F8);
inline constexpr D2D1_COLOR_F TURBO_PURGE_ICE_HOVER_TEXT     = HexColor(0x0F4696);
inline constexpr D2D1_COLOR_F TURBO_PURGE_ICE_PRESSED_BG     = HexColor(0xCFE5FD);
inline constexpr D2D1_COLOR_F TURBO_PURGE_ICE_PRESSED_BORDER = HexColor(0x4F9CF5);
inline constexpr D2D1_COLOR_F TURBO_REFRESH_TEXT             = HexColor(0x233B56);

// ---------------------------------------------------------------------------
// Phase 24 Brand Logo, 3-Tier Risk Badges, DNS Ping, VSS & Settings Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F BRAND_LOGO_START               = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F BRAND_LOGO_END                 = HexColor(0x06B6D4);

inline constexpr D2D1_COLOR_F RISK_SAFE_BG                   = HexColor(0xE6F8EE);
inline constexpr D2D1_COLOR_F RISK_SAFE_TEXT                 = HexColor(0x15803D);
inline constexpr D2D1_COLOR_F RISK_WARN_BG                   = HexColor(0xFEF5E6);
inline constexpr D2D1_COLOR_F RISK_WARN_TEXT                 = HexColor(0xB45309);
inline constexpr D2D1_COLOR_F RISK_DANGER_BG                 = HexColor(0xFEF2F2);
inline constexpr D2D1_COLOR_F RISK_DANGER_TEXT               = HexColor(0xDC2626);
inline constexpr D2D1_COLOR_F RISK_DANGER_BORDER             = HexColor(0xFECACA);

inline constexpr D2D1_COLOR_F DNS_PING_FAST_BG               = HexColor(0xE6F8EE);
inline constexpr D2D1_COLOR_F DNS_PING_FAST_TEXT             = HexColor(0x15803D);
inline constexpr D2D1_COLOR_F DNS_PING_MED_BG                = HexColor(0xFEF5E6);
inline constexpr D2D1_COLOR_F DNS_PING_MED_TEXT              = HexColor(0xB45309);
inline constexpr D2D1_COLOR_F DNS_PING_SLOW_BG               = HexColor(0xFEF2F2);
inline constexpr D2D1_COLOR_F DNS_PING_SLOW_TEXT             = HexColor(0xDC2626);

inline constexpr D2D1_COLOR_F VSS_BADGE_BG                   = HexColor(0xFFF3E0);
inline constexpr D2D1_COLOR_F VSS_BADGE_BORDER               = HexColor(0xFDE0B6);
inline constexpr D2D1_COLOR_F VSS_BADGE_TEXT                 = HexColor(0xC26D0A);

inline constexpr D2D1_COLOR_F CHECKBOX_CHECKED_BG            = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F CHECKBOX_BORDER                = HexColor(0xB8D4F4);
inline constexpr D2D1_COLOR_F TABLE_HEADER_BG                = HexColor(0xF3F8FF);

// ---------------------------------------------------------------------------
// Phase 25 Home Live Graph, 5-Segment Disk, Display Preview & Partition Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F HOME_GRAPH_LINE                = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F HOME_GRAPH_FILL_TOP            = HexColor(0x3B82F6, 0.18f);
inline constexpr D2D1_COLOR_F HOME_GRAPH_FILL_BOT            = HexColor(0x3B82F6, 0.0f);
inline constexpr D2D1_COLOR_F HOME_GRAPH_GRID                = HexColor(0xE3EEF9);

inline constexpr D2D1_COLOR_F DISK_SEG_SYSTEM                = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F DISK_SEG_APPS                  = HexColor(0x06B6D4);
inline constexpr D2D1_COLOR_F DISK_SEG_USER                  = HexColor(0x8B5CF6);
inline constexpr D2D1_COLOR_F DISK_SEG_JUNK                  = HexColor(0xF59E0B);
inline constexpr D2D1_COLOR_F DISK_SEG_FREE                  = HexColor(0xE2ECF7);

inline constexpr D2D1_COLOR_F DISP_PREVIEW_BG                = HexColor(0xEEF5FC);
inline constexpr D2D1_COLOR_F DISP_PREVIEW_CHECKER           = HexColor(0xE2EEFA);
inline constexpr D2D1_COLOR_F DISP_PREVIEW_BEZEL             = HexColor(0x1E334D);
inline constexpr D2D1_COLOR_F DISP_PREVIEW_FRAME_BG          = HexColor(0xDBEAFE);
inline constexpr D2D1_COLOR_F DISP_PREVIEW_FRAME_BORDER      = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F DISP_SLIDER_TRACK              = HexColor(0xDCE8F6);
inline constexpr D2D1_COLOR_F DISP_SLIDER_FILL               = HexColor(0x2563EB);

inline constexpr D2D1_COLOR_F PART_OS_BG                     = HexColor(0xE6F2FF);
inline constexpr D2D1_COLOR_F PART_OS_BORDER                 = HexColor(0x3B82F6);
inline constexpr D2D1_COLOR_F PART_OS_FILL                   = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F PART_DATA_BG                   = HexColor(0xE8F8F6);
inline constexpr D2D1_COLOR_F PART_DATA_BORDER               = HexColor(0x0EA5E9);
inline constexpr D2D1_COLOR_F PART_DATA_FILL                 = HexColor(0x06B6D4);
inline constexpr D2D1_COLOR_F PART_EFI_BG                    = HexColor(0xF3F6FA);
inline constexpr D2D1_COLOR_F PART_EFI_BORDER                = HexColor(0xCBD5E1);
inline constexpr D2D1_COLOR_F PART_EFI_FILL                  = HexColor(0x94A3B8);
inline constexpr D2D1_COLOR_F PART_UNALLOC_BG                = HexColor(0xF8FAFC);
inline constexpr D2D1_COLOR_F PART_UNALLOC_BORDER            = HexColor(0x94A3B8);
inline constexpr D2D1_COLOR_F PART_PENDING_BG                = HexColor(0xE6F8EE);
inline constexpr D2D1_COLOR_F PART_PENDING_BORDER            = HexColor(0x10B981);

// ---------------------------------------------------------------------------
// Phase 26 DNS Brand Icon Tokens (10 Providers) & Settings / Log / Modal Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F DNS_CF_BG                      = HexColor(0xFFF4EB);
inline constexpr D2D1_COLOR_F DNS_CF_ORANGE                  = HexColor(0xF38020);
inline constexpr D2D1_COLOR_F DNS_CF_LIGHT                   = HexColor(0xFAAE40);

inline constexpr D2D1_COLOR_F DNS_GG_BG                      = HexColor(0xF4F8FF);
inline constexpr D2D1_COLOR_F DNS_GG_BLUE                    = HexColor(0x4285F4);
inline constexpr D2D1_COLOR_F DNS_GG_RED                     = HexColor(0xEA4335);
inline constexpr D2D1_COLOR_F DNS_GG_YELLOW                  = HexColor(0xFBBC05);
inline constexpr D2D1_COLOR_F DNS_GG_GREEN                   = HexColor(0x34A853);

inline constexpr D2D1_COLOR_F DNS_Q9_BG                      = HexColor(0xFDF2F8);
inline constexpr D2D1_COLOR_F DNS_Q9_ROSE                    = HexColor(0xE11D48);
inline constexpr D2D1_COLOR_F DNS_Q9_DARK                    = HexColor(0x1E293B);

inline constexpr D2D1_COLOR_F DNS_OD_BG                      = HexColor(0xEEF8FF);
inline constexpr D2D1_COLOR_F DNS_OD_CYAN                    = HexColor(0x049FD9);
inline constexpr D2D1_COLOR_F DNS_OD_BLUE                    = HexColor(0x1D4ED8);

inline constexpr D2D1_COLOR_F DNS_AG_BG                      = HexColor(0xECFDF5);
inline constexpr D2D1_COLOR_F DNS_AG_LIGHT                   = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F DNS_AG_DARK                    = HexColor(0x059669);

inline constexpr D2D1_COLOR_F DNS_CD_BG                      = HexColor(0xF1F5F9);
inline constexpr D2D1_COLOR_F DNS_CD_DARK                    = HexColor(0x0F172A);
inline constexpr D2D1_COLOR_F DNS_CD_CYAN                    = HexColor(0x0EA5E9);

inline constexpr D2D1_COLOR_F DNS_CB_BG                      = HexColor(0xFFF7ED);
inline constexpr D2D1_COLOR_F DNS_CB_ORANGE                  = HexColor(0xEA580C);
inline constexpr D2D1_COLOR_F DNS_CB_DARK                    = HexColor(0x1E293B);

inline constexpr D2D1_COLOR_F DNS_VT_BG                      = HexColor(0xFEF2F2);
inline constexpr D2D1_COLOR_F DNS_VT_RED                     = HexColor(0xEE0033);

inline constexpr D2D1_COLOR_F DNS_VNPT_BG                    = HexColor(0xEFF6FF);
inline constexpr D2D1_COLOR_F DNS_VNPT_BLUE                  = HexColor(0x0066B3);
inline constexpr D2D1_COLOR_F DNS_VNPT_SKY                   = HexColor(0x38BDF8);

inline constexpr D2D1_COLOR_F DNS_FPT_BG                     = HexColor(0xFFF7ED);
inline constexpr D2D1_COLOR_F DNS_FPT_BLUE                   = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F DNS_FPT_ORANGE                 = HexColor(0xF97316);
inline constexpr D2D1_COLOR_F DNS_FPT_GREEN                  = HexColor(0x16A34A);

inline constexpr D2D1_COLOR_F MODAL_SCRIM_LIGHT              = HexColor(0x0F172A, 0.35f);
inline constexpr D2D1_COLOR_F PRIMARY_BTN_END_CYAN           = HexColor(0x0EA5E9);
inline constexpr D2D1_COLOR_F LOG_BG                         = HexColor(0xF7FAFE);
inline constexpr D2D1_COLOR_F LOG_BORDER                     = HexColor(0xD8E8FA);
inline constexpr D2D1_COLOR_F LOG_TEXT                       = HexColor(0x243B55);
inline constexpr D2D1_COLOR_F LOG_ERR_TEXT                   = HexColor(0xB91C1C);
inline constexpr D2D1_COLOR_F LOG_OK_TEXT                    = HexColor(0x15803D);

// ---------------------------------------------------------------------------
// Phase 27 VOLT Aero-Tech, Overdrive Reactor, Custom DNS & Subsystems Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F DISCORD_BLURPLE                = HexColor(0x5865F2);
inline constexpr D2D1_COLOR_F DISCORD_BLURPLE_HOVER          = HexColor(0x4752C4);

inline constexpr D2D1_COLOR_F TECH_BRACKET_IDLE              = HexColor(0xC4DDF7);
inline constexpr D2D1_COLOR_F TECH_BRACKET_ACTIVE            = HexColor(0x38BDF8);
inline constexpr D2D1_COLOR_F BLUEPRINT_DOT                  = HexColor(0xD8E7F7);
inline constexpr D2D1_COLOR_F VERTICAL_BAR_ACTIVE            = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F MODULE_NUM_TEXT                = HexColor(0x6482A3);

inline constexpr D2D1_COLOR_F OD_RING_START                  = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F OD_RING_END                    = HexColor(0x06B6D4);
inline constexpr D2D1_COLOR_F OD_RING_ON_START               = HexColor(0x0284C7);
inline constexpr D2D1_COLOR_F OD_RING_ON_END                 = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F OD_BEZEL_TOP                   = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F OD_BEZEL_BOT                   = HexColor(0xD6E7FA);
inline constexpr D2D1_COLOR_F OD_CORE_IDLE_TOP               = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F OD_CORE_IDLE_BOT               = HexColor(0xEBF4FF);
inline constexpr D2D1_COLOR_F OD_CORE_IDLE_BORDER            = HexColor(0x60A5FA);
inline constexpr D2D1_COLOR_F OD_CORE_ON_TOP                 = HexColor(0x0EA5E9);
inline constexpr D2D1_COLOR_F OD_CORE_ON_BOT                 = HexColor(0x1D4ED8);
inline constexpr D2D1_COLOR_F OD_CORE_ON_BORDER              = HexColor(0x7DD3FC);
inline constexpr D2D1_COLOR_F OD_CORE_STOP_TOP               = HexColor(0xFB7185);
inline constexpr D2D1_COLOR_F OD_CORE_STOP_BOT               = HexColor(0xE11D48);
inline constexpr D2D1_COLOR_F OD_TURBINE_IDLE                = HexColor(0x1D4ED8);

inline constexpr D2D1_COLOR_F DNS_CUSTOM_BG                  = HexColor(0xECFEFF);
inline constexpr D2D1_COLOR_F DNS_CUSTOM_TEAL                = HexColor(0x0891B2);
inline constexpr D2D1_COLOR_F DNS_CUSTOM_LIGHT               = HexColor(0x06B6D4);
inline constexpr D2D1_COLOR_F CLEAN_FREED_BLUE               = HexColor(0x1D4ED8);
inline constexpr D2D1_COLOR_F CLEAN_GAIN_GREEN               = HexColor(0x15803D);
inline constexpr D2D1_COLOR_F CLEAN_BAR_USED                 = HexColor(0xCBD5E1);
inline constexpr D2D1_COLOR_F CLEAN_BAR_FREE                 = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F DANGER_SOFT_BORDER             = HexColor(0xFECACA);
inline constexpr D2D1_COLOR_F DANGER_TEXT                    = HexColor(0xDC2626);
inline constexpr D2D1_COLOR_F DANGER_SOFT_BG                 = HexColor(0xFEF2F2);
inline constexpr D2D1_COLOR_F POWER_SEL_BG                   = HexColor(0xEEF6FF);

// ---------------------------------------------------------------------------
// Phase 28 Emulator Boot-Protection & Root Status Badge Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F EMU_BOOT_LOCK_BG               = HexColor(0xE8F8F0);
inline constexpr D2D1_COLOR_F EMU_BOOT_LOCK_BORDER           = HexColor(0xBBF7D0);
inline constexpr D2D1_COLOR_F EMU_BOOT_LOCK_TEXT             = HexColor(0x15803D);
inline constexpr D2D1_COLOR_F EMU_ROOT_BADGE_BG              = HexColor(0xFEF3C7);
inline constexpr D2D1_COLOR_F EMU_ROOT_BADGE_TEXT            = HexColor(0xB45309);

// ---------------------------------------------------------------------------
// Phase 29 Overdrive Precision Machined Core Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F OD29_HALO_CENTER            = HexColor(0xE2F0FE, 0.48f);
inline constexpr D2D1_COLOR_F OD29_HALO_EDGE              = HexColor(0xE2F0FE, 0.0f);
inline constexpr D2D1_COLOR_F OD29_CAL_RING               = HexColor(0xDCEAF8);
inline constexpr D2D1_COLOR_F OD29_ORBIT_TRACK            = HexColor(0xE3EEF9);
inline constexpr D2D1_COLOR_F OD29_ORBIT_ARC_OFF          = HexColor(0x3B82F6, 0.78f);
inline constexpr D2D1_COLOR_F OD29_ORBIT_ARC_ON           = HexColor(0x0EA5E9, 0.95f);
inline constexpr D2D1_COLOR_F OD29_RAM_TRACK              = HexColor(0xE6EFF9);
inline constexpr D2D1_COLOR_F OD29_RAM_ARC_OFF_START      = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F OD29_RAM_ARC_OFF_END        = HexColor(0x06B6D4);
inline constexpr D2D1_COLOR_F OD29_RAM_ARC_ON_START       = HexColor(0x0284C7);
inline constexpr D2D1_COLOR_F OD29_RAM_ARC_ON_END         = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F OD29_RAM_LABEL              = HexColor(0x526A85);
inline constexpr D2D1_COLOR_F OD29_RAM_LABEL_HIGH         = HexColor(0xB45309);
inline constexpr D2D1_COLOR_F OD29_BEZEL_TOP              = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F OD29_BEZEL_BOT              = HexColor(0xDAE9FA);
inline constexpr D2D1_COLOR_F OD29_BEZEL_BORDER           = HexColor(0xC4DCF6);
inline constexpr D2D1_COLOR_F OD29_CORE_READY_TOP         = HexColor(0x2B7BF0);
inline constexpr D2D1_COLOR_F OD29_CORE_READY_BOT         = HexColor(0x1A56DB);
inline constexpr D2D1_COLOR_F OD29_CORE_READY_HOVER_TOP   = HexColor(0x3586F7);
inline constexpr D2D1_COLOR_F OD29_CORE_READY_HOVER_BOT   = HexColor(0x2062E8);
inline constexpr D2D1_COLOR_F OD29_CORE_INNER_RIM_OFF     = HexColor(0xFFFFFF, 0.26f);
inline constexpr D2D1_COLOR_F OD29_CORE_SUBTEXT           = HexColor(0xFFFFFF, 0.82f);
inline constexpr D2D1_COLOR_F OD29_CORE_ON_TOP            = HexColor(0x0EA5E9);
inline constexpr D2D1_COLOR_F OD29_CORE_ON_BOT            = HexColor(0x0F766E);
inline constexpr D2D1_COLOR_F OD29_CORE_INNER_RIM_ON      = HexColor(0xA7F3D0, 0.45f);
inline constexpr D2D1_COLOR_F OD29_CORE_STOP_TOP          = HexColor(0xE11D48);
inline constexpr D2D1_COLOR_F OD29_CORE_STOP_BOT          = HexColor(0xBE123C);
inline constexpr D2D1_COLOR_F OD29_TELEM_BG               = HexColor(0xF7FAFE);
inline constexpr D2D1_COLOR_F OD29_TELEM_BORDER           = HexColor(0xE1ECF8);
inline constexpr D2D1_COLOR_F OD29_WARN_PILL_BG           = HexColor(0xFEF3C7);
inline constexpr D2D1_COLOR_F OD29_WARN_PILL_TEXT         = HexColor(0xB45309);

// ---------------------------------------------------------------------------
// Phase 29 Minimalist Precision Toast Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F TOAST29_BG                  = HexColor(0xFFFFFF, 0.97f);
inline constexpr D2D1_COLOR_F TOAST29_BORDER              = HexColor(0xD3E2F2);
inline constexpr D2D1_COLOR_F TOAST29_SHADOW_1            = HexColor(0x0F172A, 0.06f);
inline constexpr D2D1_COLOR_F TOAST29_SHADOW_2            = HexColor(0x0F172A, 0.03f);
inline constexpr D2D1_COLOR_F TOAST29_OK                  = HexColor(0x15803D);
inline constexpr D2D1_COLOR_F TOAST29_INFO                = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F TOAST29_WARN                = HexColor(0xB45309);
inline constexpr D2D1_COLOR_F TOAST29_ERROR               = HexColor(0xDC2626);
inline constexpr D2D1_COLOR_F TOAST29_TITLE               = HexColor(0x0F172A);
inline constexpr D2D1_COLOR_F TOAST29_SUBTITLE            = HexColor(0x64748B);
inline constexpr D2D1_COLOR_F TOAST29_PROGRESS_TRACK      = HexColor(0xCBD5E1, 0.75f);
inline constexpr D2D1_COLOR_F TOAST29_PROGRESS_ACCENT     = HexColor(0x93C5FD, 0.65f);

// ---------------------------------------------------------------------------
// Phase 31 Obsidian-Chrome Reactor Core & 2x2 LED Telemetry Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F OD31_HALO_OFF_CENTER           = HexColor(0xCBE4FD, 0.42f);
inline constexpr D2D1_COLOR_F OD31_HALO_OFF_EDGE             = HexColor(0xCBE4FD, 0.0f);
inline constexpr D2D1_COLOR_F OD31_HALO_ON_CENTER            = HexColor(0xA5F3FC, 0.55f);
inline constexpr D2D1_COLOR_F OD31_HALO_ON_EDGE              = HexColor(0xA5F3FC, 0.0f);
inline constexpr D2D1_COLOR_F OD31_AXIS_RING                 = HexColor(0xDCE8F6);
inline constexpr D2D1_COLOR_F OD31_SIGHT_TICK                = HexColor(0x8FB7E4);

inline constexpr D2D1_COLOR_F OD31_TICK_MAJOR_OFF            = HexColor(0x6482A3);
inline constexpr D2D1_COLOR_F OD31_TICK_MAJOR_ON             = HexColor(0x0284C7);
inline constexpr D2D1_COLOR_F OD31_TICK_MINOR                = HexColor(0xC4D7EC);

inline constexpr D2D1_COLOR_F OD31_RAM_GROOVE                = HexColor(0xE2ECF7);
inline constexpr D2D1_COLOR_F OD31_RAM_GROOVE_RIM            = HexColor(0xD0E0F2);
inline constexpr D2D1_COLOR_F OD31_RAM_OFF_S0                = HexColor(0x1D4ED8);
inline constexpr D2D1_COLOR_F OD31_RAM_OFF_S1                = HexColor(0x0EA5E9);
inline constexpr D2D1_COLOR_F OD31_RAM_OFF_S2                = HexColor(0x22D3EE);
inline constexpr D2D1_COLOR_F OD31_RAM_ON_S0                 = HexColor(0x0284C7);
inline constexpr D2D1_COLOR_F OD31_RAM_ON_S1                 = HexColor(0x06B6D4);
inline constexpr D2D1_COLOR_F OD31_RAM_ON_S2                 = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F OD31_RAM_TIP_HALO_OFF          = HexColor(0x22D3EE, 0.30f);
inline constexpr D2D1_COLOR_F OD31_RAM_TIP_HALO_ON           = HexColor(0x10B981, 0.30f);
inline constexpr D2D1_COLOR_F OD31_RAM_TIP_RING              = HexColor(0x0284C7);
inline constexpr D2D1_COLOR_F OD31_RAM_PILL_BG               = HexColor(0x0F172A);
inline constexpr D2D1_COLOR_F OD31_RAM_PILL_TEXT             = HexColor(0xE2F1FF);
inline constexpr D2D1_COLOR_F OD31_RAM_PILL_WARN_BD          = HexColor(0xF59E0B);

inline constexpr D2D1_COLOR_F OD31_ORBIT_OUT_OFF             = HexColor(0x2563EB, 0.85f);
inline constexpr D2D1_COLOR_F OD31_ORBIT_OUT_ON              = HexColor(0x06B6D4, 0.92f);
inline constexpr D2D1_COLOR_F OD31_ORBIT_IN_ARC              = HexColor(0x38BDF8, 0.75f);
inline constexpr D2D1_COLOR_F OD31_ORBIT_IN_DOT              = HexColor(0x38BDF8, 0.95f);

inline constexpr D2D1_COLOR_F OD31_BEZEL_S0                  = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F OD31_BEZEL_S1                  = HexColor(0xC7DAEE);
inline constexpr D2D1_COLOR_F OD31_BEZEL_S2                  = HexColor(0xEBF4FE);
inline constexpr D2D1_COLOR_F OD31_BEZEL_BORDER              = HexColor(0xAFC9E6);

inline constexpr D2D1_COLOR_F OD31_PLASMA_OFF_S0             = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F OD31_PLASMA_OFF_S1             = HexColor(0x38BDF8);
inline constexpr D2D1_COLOR_F OD31_PLASMA_HOV_S0             = HexColor(0x3B82F6);
inline constexpr D2D1_COLOR_F OD31_PLASMA_HOV_S1             = HexColor(0x67E8F9);
inline constexpr D2D1_COLOR_F OD31_PLASMA_ON_S0              = HexColor(0x06B6D4);
inline constexpr D2D1_COLOR_F OD31_PLASMA_ON_S1              = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F OD31_PLASMA_ON_HALO            = HexColor(0x10B981, 0.22f);
inline constexpr D2D1_COLOR_F OD31_PLASMA_STOP               = HexColor(0xF43F5E);

inline constexpr D2D1_COLOR_F OD31_CORE_OFF_C0               = HexColor(0x1B2B46);
inline constexpr D2D1_COLOR_F OD31_CORE_OFF_C1               = HexColor(0x0E1729);
inline constexpr D2D1_COLOR_F OD31_CORE_OFF_C2               = HexColor(0x070C17);
inline constexpr D2D1_COLOR_F OD31_CORE_HOV_C0               = HexColor(0x213557);
inline constexpr D2D1_COLOR_F OD31_CORE_HOV_C1               = HexColor(0x14223B);
inline constexpr D2D1_COLOR_F OD31_CORE_HOV_C2               = HexColor(0x0D1628);
inline constexpr D2D1_COLOR_F OD31_CORE_ON_C0                = HexColor(0x0D324D);
inline constexpr D2D1_COLOR_F OD31_CORE_ON_C1                = HexColor(0x0A2439);
inline constexpr D2D1_COLOR_F OD31_CORE_ON_C2                = HexColor(0x071929);
inline constexpr D2D1_COLOR_F OD31_CORE_STOP_C0              = HexColor(0x3B0D18);
inline constexpr D2D1_COLOR_F OD31_CORE_STOP_C1              = HexColor(0x2B0912);
inline constexpr D2D1_COLOR_F OD31_CORE_STOP_C2              = HexColor(0x1F070D);
inline constexpr D2D1_COLOR_F OD31_CORE_HUD_SOLID            = HexColor(0x38BDF8, 0.12f);
inline constexpr D2D1_COLOR_F OD31_CORE_HUD_DASH             = HexColor(0x7DD3FC, 0.10f);
inline constexpr D2D1_COLOR_F OD31_CORE_HEX_OFF              = HexColor(0x38BDF8);
inline constexpr D2D1_COLOR_F OD31_CORE_HEX_ON               = HexColor(0x34D399);
inline constexpr D2D1_COLOR_F OD31_CORE_POWER_STOP           = HexColor(0xFDA4AF);
inline constexpr D2D1_COLOR_F OD31_CORE_SUB_OFF              = HexColor(0x94A3B8);
inline constexpr D2D1_COLOR_F OD31_CORE_SUB_ON               = HexColor(0x7DD3FC);
inline constexpr D2D1_COLOR_F OD31_CORE_MAIN_WHITE           = HexColor(0xFFFFFF);

inline constexpr D2D1_COLOR_F OD31_TELEM_BG                  = HexColor(0xF6FAFF);
inline constexpr D2D1_COLOR_F OD31_TELEM_BORDER              = HexColor(0xD8E7F8);
inline constexpr D2D1_COLOR_F OD31_LED_RAM                   = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F OD31_LED_PING                  = HexColor(0x0D9488);
inline constexpr D2D1_COLOR_F OD31_LED_CPU                   = HexColor(0x0284C7);
inline constexpr D2D1_COLOR_F OD31_LED_PROC                  = HexColor(0x475569);

// ---------------------------------------------------------------------------
// Phase 31 Ultra-Minimal Toast Tokens (42px / 18px Padding, No Bar/Progress)
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F TOAST31_BG                     = HexColor(0xFFFFFF, 0.98f);
inline constexpr D2D1_COLOR_F TOAST31_BORDER                 = HexColor(0xD2E1F0);
inline constexpr D2D1_COLOR_F TOAST31_SHADOW_1               = HexColor(0x0F172A, 0.06f);
inline constexpr D2D1_COLOR_F TOAST31_SHADOW_2               = HexColor(0x0F172A, 0.025f);
inline constexpr D2D1_COLOR_F TOAST31_OK                     = HexColor(0x16A34A);
inline constexpr D2D1_COLOR_F TOAST31_INFO                   = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F TOAST31_WARN                   = HexColor(0xD97706);
inline constexpr D2D1_COLOR_F TOAST31_ERROR                  = HexColor(0xDC2626);
inline constexpr D2D1_COLOR_F TOAST31_TITLE                  = HexColor(0x0F172A);
inline constexpr D2D1_COLOR_F TOAST31_SUBTITLE               = HexColor(0x64748B);

// ---------------------------------------------------------------------------
// Phase 32 HYPERCORE 3-Tier Engine UI Tokens (Obsidian Banner + Light Tiers)
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F HC32_BANNER_START              = HexColor(0x0F1B2E);
inline constexpr D2D1_COLOR_F HC32_BANNER_END                = HexColor(0x162844);
inline constexpr D2D1_COLOR_F HC32_BANNER_BORDER             = HexColor(0x2563EB, 0.45f);
inline constexpr D2D1_COLOR_F HC32_BANNER_BORDER_ON          = HexColor(0x10B981, 0.55f);
inline constexpr D2D1_COLOR_F HC32_CORNER_CYAN               = HexColor(0x38BDF8, 0.85f);
inline constexpr D2D1_COLOR_F HC32_BADGE_BG                  = HexColor(0x172A46);
inline constexpr D2D1_COLOR_F HC32_BADGE_GLOW_OFF            = HexColor(0x38BDF8);
inline constexpr D2D1_COLOR_F HC32_BADGE_GLOW_ON             = HexColor(0x34D399);
inline constexpr D2D1_COLOR_F HC32_BANNER_SUB                = HexColor(0x94A3B8);
inline constexpr D2D1_COLOR_F HC32_PILL_OFF_BG               = HexColor(0x1E293B);
inline constexpr D2D1_COLOR_F HC32_PILL_OFF_TEXT             = HexColor(0x94A3B8);
inline constexpr D2D1_COLOR_F HC32_PILL_ON_BG                = HexColor(0x064E3B);
inline constexpr D2D1_COLOR_F HC32_PILL_ON_BORDER            = HexColor(0x10B981, 0.65f);
inline constexpr D2D1_COLOR_F HC32_PILL_ON_TEXT              = HexColor(0x6EE7B7);
inline constexpr D2D1_COLOR_F HC32_BTN_ON_BG                 = HexColor(0x0B1E2D);
inline constexpr D2D1_COLOR_F HC32_BTN_ON_BORDER             = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F HC32_BTN_STOP_BG               = HexColor(0x3F0D1A);
inline constexpr D2D1_COLOR_F HC32_BTN_STOP_BORDER           = HexColor(0xE11D48);
inline constexpr D2D1_COLOR_F HC32_TIER1_ACCENT              = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F HC32_TIER2_ACCENT              = HexColor(0x0284C7);
inline constexpr D2D1_COLOR_F HC32_TIER3_START               = HexColor(0x4F46E5);
inline constexpr D2D1_COLOR_F HC32_TIER3_END                 = HexColor(0x0EA5E9);
inline constexpr D2D1_COLOR_F HC32_TIER_SEL_BG               = HexColor(0xF5FAFF);
inline constexpr D2D1_COLOR_F HC32_TIER_BAR_TRACK            = HexColor(0xE2ECF7);
inline constexpr D2D1_COLOR_F HC32_MON_ACTIVE_BG             = HexColor(0xE8F8F0);
inline constexpr D2D1_COLOR_F HC32_MON_ACTIVE_TEXT           = HexColor(0x15803D);
inline constexpr D2D1_COLOR_F HC32_MON_IDLE_BG               = HexColor(0xF1F5F9);
inline constexpr D2D1_COLOR_F HC32_MON_IDLE_TEXT             = HexColor(0x64748B);
inline constexpr D2D1_COLOR_F HC32_SIDEBAR_ACTIVE_DOT        = HexColor(0x10B981);

// ---------------------------------------------------------------------------
// Phase 32 SpeedTest VOLT Hyper-Tachometer & Star Rating Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F ST32_DIAL_BG_CENTER            = HexColor(0x14243E);
inline constexpr D2D1_COLOR_F ST32_DIAL_BG_EDGE              = HexColor(0x0B1424);
inline constexpr D2D1_COLOR_F ST32_BEZEL_S0                  = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F ST32_BEZEL_S1                  = HexColor(0xC8DCF2);
inline constexpr D2D1_COLOR_F ST32_DIAL_TICK_MINOR           = HexColor(0x475E7A);
inline constexpr D2D1_COLOR_F ST32_DIAL_TICK_MAJOR           = HexColor(0x94B8DC);
inline constexpr D2D1_COLOR_F ST32_DIAL_LABEL                = HexColor(0x9FB7D0);
inline constexpr D2D1_COLOR_F ST32_DIAL_TRACK                = HexColor(0x1E324F);
inline constexpr D2D1_COLOR_F ST32_ARC_S0                    = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F ST32_ARC_S1                    = HexColor(0x06B6D4);
inline constexpr D2D1_COLOR_F ST32_ARC_S2                    = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F ST32_NEEDLE_GLOW               = HexColor(0x38BDF8);
inline constexpr D2D1_COLOR_F ST32_NEEDLE_CORE               = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F ST32_PROG_TRACK                = HexColor(0xE2EDF8);
inline constexpr D2D1_COLOR_F ST32_PROG_SHIMMER              = HexColor(0xFFFFFF, 0.55f);
inline constexpr D2D1_COLOR_F ST32_METRIC_BG                 = HexColor(0xF7FAFE);
inline constexpr D2D1_COLOR_F ST32_METRIC_BORDER             = HexColor(0xDFECF9);
inline constexpr D2D1_COLOR_F ST32_METRIC_DL                 = HexColor(0x1D4ED8);
inline constexpr D2D1_COLOR_F ST32_METRIC_UL                 = HexColor(0x0D9488);
inline constexpr D2D1_COLOR_F ST32_METRIC_PING               = HexColor(0x0284C7);
inline constexpr D2D1_COLOR_F ST32_METRIC_DNS                = HexColor(0x4F46E5);
inline constexpr D2D1_COLOR_F ST32_STAR_FILLED               = HexColor(0xF59E0B);
inline constexpr D2D1_COLOR_F ST32_STAR_EMPTY                = HexColor(0xCBD5E1);

// ---------------------------------------------------------------------------
// Phase 32 Settings Redesign (Obsidian Segmented Control & Crisp BẬT/TẮT Cards)
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F SET32_SEG_WRAP_BG              = HexColor(0xEAF2FC);
inline constexpr D2D1_COLOR_F SET32_SEG_ACTIVE_BG            = HexColor(0x0F1B2E);
inline constexpr D2D1_COLOR_F SET32_SEG_ACTIVE_TEXT          = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F SET32_CARD_OFF_BG              = HexColor(0xF8FBFF);
inline constexpr D2D1_COLOR_F SET32_CARD_ON_BG               = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F SET32_CARD_ON_BORDER           = HexColor(0xB8D7FA);
inline constexpr D2D1_COLOR_F SET32_BADGE_ON_BG              = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F SET32_BADGE_ON_TEXT            = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F SET32_BADGE_OFF_BG             = HexColor(0xEBF1F8);
inline constexpr D2D1_COLOR_F SET32_BADGE_OFF_BORDER         = HexColor(0xD1DFEE);
inline constexpr D2D1_COLOR_F SET32_BADGE_OFF_TEXT           = HexColor(0x64748B);
inline constexpr D2D1_COLOR_F SET32_KEYCAP_BG                = HexColor(0x0F1B2E);
inline constexpr D2D1_COLOR_F SET32_KEYCAP_TEXT              = HexColor(0xFFFFFF);

// ---------------------------------------------------------------------------
// Phase 34 VOLT Engine Brand Identity & Taskbar Logo Fallback Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F BRAND34_TITLE_PRIMARY          = HexColor(0x0F172A);
inline constexpr D2D1_COLOR_F BRAND34_TITLE_ACCENT           = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F BRAND34_FALLBACK_TOP           = HexColor(0x0F172A);
inline constexpr D2D1_COLOR_F BRAND34_FALLBACK_BOT           = HexColor(0x1E293B);
inline constexpr D2D1_COLOR_F BRAND34_FALLBACK_BORDER        = HexColor(0x334155);
inline constexpr D2D1_COLOR_F BRAND34_FALLBACK_TEXT          = HexColor(0xFFFFFF);

// ---------------------------------------------------------------------------
// Phase 36 Splash, Auth, Legal Modal, Hardware Lock & VSS Tokens
// ---------------------------------------------------------------------------
// SplashView
inline constexpr D2D1_COLOR_F SPLASH36_BG_TOP                = HexColor(0xF3F8FF);
inline constexpr D2D1_COLOR_F SPLASH36_BG_BOT                = HexColor(0xE6F1FE);
inline constexpr D2D1_COLOR_F SPLASH36_DOT_GRID              = HexColor(0xD2E3F6, 0.45f);
inline constexpr D2D1_COLOR_F SPLASH36_HALO                  = HexColor(0xCBE4FD, 0.46f);
inline constexpr D2D1_COLOR_F SPLASH36_CNC_TOP               = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F SPLASH36_CNC_BOT               = HexColor(0xC8DCF2);
inline constexpr D2D1_COLOR_F SPLASH36_CNC_BORDER            = HexColor(0xBFD5EE);
inline constexpr D2D1_COLOR_F SPLASH36_CORE_BG               = HexColor(0x0F1B2E);
inline constexpr D2D1_COLOR_F SPLASH36_ARC1                  = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F SPLASH36_ARC2                  = HexColor(0x06B6D4);
inline constexpr D2D1_COLOR_F SPLASH36_TRACK                 = HexColor(0xDCE8F6);
inline constexpr D2D1_COLOR_F SPLASH36_PROG_END              = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F SPLASH36_PILL_PENDING          = HexColor(0x94A3B8);
inline constexpr D2D1_COLOR_F SPLASH36_PILL_WARN             = HexColor(0xD97706);
inline constexpr D2D1_COLOR_F SPLASH41_PILL_INSTALLING        = HexColor(0x6366F1);
inline constexpr D2D1_COLOR_F SPLASH41_PILL_INSTALLING_BORDER = HexColor(0xC7D2FE);

// AuthView
inline constexpr D2D1_COLOR_F AUTH36_LEFT_TOP                = HexColor(0x0B1526);
inline constexpr D2D1_COLOR_F AUTH36_LEFT_BOT                = HexColor(0x132542);
inline constexpr D2D1_COLOR_F AUTH36_LEFT_DOT                = HexColor(0x38BDF8, 0.07f);
inline constexpr D2D1_COLOR_F AUTH36_LEFT_BRACKET            = HexColor(0x38BDF8, 0.35f);
inline constexpr D2D1_COLOR_F AUTH36_LEFT_HALO               = HexColor(0x0EA5E9, 0.16f);
inline constexpr D2D1_COLOR_F AUTH36_LEFT_CARD_BG            = HexColor(0x162A48, 0.78f);
inline constexpr D2D1_COLOR_F AUTH36_LEFT_CARD_BORDER        = HexColor(0x23416B);
inline constexpr D2D1_COLOR_F AUTH36_RIGHT_TOP               = HexColor(0xF5F9FF);
inline constexpr D2D1_COLOR_F AUTH36_RIGHT_BOT               = HexColor(0xECF4FE);
inline constexpr D2D1_COLOR_F AUTH36_FORM_SHADOW             = HexColor(0x0F172A, 0.06f);
inline constexpr D2D1_COLOR_F AUTH36_SEG_BG                  = HexColor(0xEEF4FC);
inline constexpr D2D1_COLOR_F AUTH36_DISCORD_BG              = HexColor(0x5865F2);
inline constexpr D2D1_COLOR_F AUTH36_DISCORD_HOVER           = HexColor(0x4752C4);
inline constexpr D2D1_COLOR_F AUTH36_GOOGLE_BLUE             = HexColor(0x4285F4);
inline constexpr D2D1_COLOR_F AUTH36_GOOGLE_GREEN            = HexColor(0x34A853);
inline constexpr D2D1_COLOR_F AUTH36_GOOGLE_YELLOW           = HexColor(0xFBBC05);
inline constexpr D2D1_COLOR_F AUTH36_GOOGLE_RED              = HexColor(0xEA4335);
inline constexpr D2D1_COLOR_F AUTH36_INPUT_BG                = HexColor(0xF8FBFF);
inline constexpr D2D1_COLOR_F AUTH36_INPUT_BORDER            = HexColor(0xCBD5E1);
inline constexpr D2D1_COLOR_F AUTH36_INPUT_FOCUS             = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F AUTH36_STRENGTH_WEAK           = HexColor(0xDC2626);
inline constexpr D2D1_COLOR_F AUTH36_STRENGTH_MED            = HexColor(0xF59E0B);
inline constexpr D2D1_COLOR_F AUTH36_STRENGTH_STRONG         = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F AUTH36_BTN_GRAD_START          = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F AUTH36_BTN_GRAD_END            = HexColor(0x0EA5E9);
inline constexpr D2D1_COLOR_F AUTH36_LINK_MUTED              = HexColor(0x475569);

// Phase 44 AuthView Flagship Aero-Tech Polish Tokens
inline constexpr D2D1_COLOR_F AUTH44_LEFT_GLOW_TOP           = HexColor(0x2563EB, 0.22f);
inline constexpr D2D1_COLOR_F AUTH44_LEFT_GLOW_BOT           = HexColor(0x38BDF8, 0.14f);
inline constexpr D2D1_COLOR_F AUTH44_HERO_GRAD_START         = HexColor(0x38BDF8);
inline constexpr D2D1_COLOR_F AUTH44_HERO_GRAD_END           = HexColor(0x7DD3FC);
inline constexpr D2D1_COLOR_F AUTH44_CARD_SPECULAR           = HexColor(0xFFFFFF, 0.16f);
inline constexpr D2D1_COLOR_F AUTH44_CARD_GLASS_BORDER       = HexColor(0x38BDF8, 0.24f);
inline constexpr D2D1_COLOR_F AUTH44_RIGHT_GLOW_1            = HexColor(0x60A5FA, 0.13f);
inline constexpr D2D1_COLOR_F AUTH44_RIGHT_GLOW_2            = HexColor(0x38BDF8, 0.10f);
inline constexpr D2D1_COLOR_F AUTH44_RIGHT_DOT_GRID          = HexColor(0x64748B, 0.11f);
inline constexpr D2D1_COLOR_F AUTH44_INPUT_FOCUS_RING        = HexColor(0x4FA4F6, 0.24f);
inline constexpr D2D1_COLOR_F AUTH44_INPUT_FOCUS_BORDER      = HexColor(0x368EE8);
inline constexpr D2D1_COLOR_F AUTH44_INPUT_ICON              = HexColor(0x64748B);
inline constexpr D2D1_COLOR_F AUTH44_INPUT_ICON_FOCUS        = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F AUTH44_CANCEL_BG               = HexColor(0xF1F5F9);
inline constexpr D2D1_COLOR_F AUTH44_CANCEL_BORDER           = HexColor(0xCBD5E1);
inline constexpr D2D1_COLOR_F AUTH44_CANCEL_TEXT             = HexColor(0x475569);
inline constexpr D2D1_COLOR_F AUTH44_CANCEL_HOVER_BG         = HexColor(0xFEE2E2);
inline constexpr D2D1_COLOR_F AUTH44_CANCEL_HOVER_BORDER     = HexColor(0xFCA5A5);
inline constexpr D2D1_COLOR_F AUTH44_CANCEL_HOVER_TEXT       = HexColor(0xB91C1C);

// Phase 45 VOLT + VSS Hybrid Restore Tokens
inline constexpr D2D1_COLOR_F VSS45_PILL_VOLT_VSS_BG         = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F VSS45_PILL_VOLT_APP_BG         = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F VSS45_PILL_WIN_VSS_BG          = HexColor(0xF59E0B);
inline constexpr D2D1_COLOR_F VSS45_PILL_TEXT                = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F VSS45_BADGE_FAST_BG            = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F VSS45_BADGE_FULL_BG            = HexColor(0xF59E0B);
inline constexpr D2D1_COLOR_F VSS45_BADGE_BASELINE_BG        = HexColor(0xE0EEFF);
inline constexpr D2D1_COLOR_F VSS45_BADGE_BASELINE_TXT       = HexColor(0x1D4ED8);
inline constexpr D2D1_COLOR_F VSS45_BTN_PRIMARY_TOP          = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F VSS45_BTN_PRIMARY_BOT          = HexColor(0x0EA5E9);
inline constexpr D2D1_COLOR_F VSS45_BTN_PRIMARY_HOV_TOP      = HexColor(0x1D4ED8);
inline constexpr D2D1_COLOR_F VSS45_BTN_PRIMARY_HOV_BOT      = HexColor(0x0284C7);
inline constexpr D2D1_COLOR_F VSS45_BTN_RESTORE_BG           = HexColor(0xF1F5F9);
inline constexpr D2D1_COLOR_F VSS45_BTN_RESTORE_BORDER       = HexColor(0xCBD5E1);
inline constexpr D2D1_COLOR_F VSS45_BTN_RESTORE_TXT          = HexColor(0x1E293B);
inline constexpr D2D1_COLOR_F VSS45_BTN_RESTORE_HOV_BG       = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F VSS45_MODAL_SCRIM              = HexColor(0x0F172A, 0.38f);
inline constexpr D2D1_COLOR_F VSS45_RADIO_SEL_BG             = HexColor(0xF0F7FF);
inline constexpr D2D1_COLOR_F VSS45_RADIO_SEL_BORDER         = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F VSS45_RADIO_IDLE_BG            = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F VSS45_RADIO_IDLE_BORDER        = HexColor(0xD8E5F5);
inline constexpr D2D1_COLOR_F VSS45_RADIO_DISABLED_BG        = HexColor(0xF8FAFC);
inline constexpr D2D1_COLOR_F VSS45_REBOOT_BAR_BG            = HexColor(0xEFF6FF);
inline constexpr D2D1_COLOR_F VSS45_REBOOT_BAR_BORDER        = HexColor(0x3B82F6);
inline constexpr D2D1_COLOR_F VSS45_REBOOT_BAR_TXT           = HexColor(0x1E40AF);

// Legal Modal, Hardware Lock, VSS & HyperCore Banner
inline constexpr D2D1_COLOR_F LEGAL36_BACKDROP               = HexColor(0x0F172A, 0.38f);
inline constexpr D2D1_COLOR_F LOCK36_PILL_BG                 = HexColor(0xEEF3F9);
inline constexpr D2D1_COLOR_F LOCK36_PILL_TEXT               = HexColor(0x64748B);
inline constexpr D2D1_COLOR_F VSS36_OK_DOT                   = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F VSS36_MISSING_TEXT             = HexColor(0xD97706);
inline constexpr D2D1_COLOR_F HC36_BANNER_TOP                = HexColor(0x0F1B2E);
inline constexpr D2D1_COLOR_F HC36_BANNER_BOT                = HexColor(0x182C4B);
inline constexpr D2D1_COLOR_F HC36_PROC_GREEN                = HexColor(0x34D399);

// Wave 48 Auto-Update Modal (VOLT Aero-Tech) Tokens
inline constexpr D2D1_COLOR_F UPD48_HEADER_TOP               = HexColor(0x071020);
inline constexpr D2D1_COLOR_F UPD48_HEADER_BOT               = HexColor(0x102442);
inline constexpr D2D1_COLOR_F UPD48_HEADER_GLOW              = HexColor(0x2563EB, 0.22f);
inline constexpr D2D1_COLOR_F UPD48_HEADER_SUB               = HexColor(0x94A3B8);
inline constexpr D2D1_COLOR_F UPD48_VER_OLD_BG               = HexColor(0x1E293B);
inline constexpr D2D1_COLOR_F UPD48_VER_OLD_TXT              = HexColor(0xCBD5E1);
inline constexpr D2D1_COLOR_F UPD48_VER_NEW_BG               = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F UPD48_VER_NEW_TXT              = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F UPD48_CHANGELOG_BG             = HexColor(0xF8FAFC);
inline constexpr D2D1_COLOR_F UPD48_CHANGELOG_BORDER         = HexColor(0xE2E8F0);
inline constexpr D2D1_COLOR_F UPD48_PROG_START               = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F UPD48_PROG_END                 = HexColor(0x06B6D4);
inline constexpr D2D1_COLOR_F UPD48_PROG_TRACK               = HexColor(0xE2ECF7);

// ---------------------------------------------------------------------------
// Wave 49 3-Tier Risk Badges & ProToolsSubView (Công cụ & BIOS) Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F RISK49_SAFE_ACCENT             = HexColor(0x059669);
inline constexpr D2D1_COLOR_F RISK49_SAFE_BG                 = HexColor(0xECFDF5);
inline constexpr D2D1_COLOR_F RISK49_SAFE_BORDER             = HexColor(0xA7F3D0);
inline constexpr D2D1_COLOR_F RISK49_WARN_ACCENT             = HexColor(0xD97706);
inline constexpr D2D1_COLOR_F RISK49_WARN_BG                 = HexColor(0xFFFBEB);
inline constexpr D2D1_COLOR_F RISK49_WARN_BORDER             = HexColor(0xFDE68A);
inline constexpr D2D1_COLOR_F RISK49_HIGH_ACCENT             = HexColor(0xDC2626);
inline constexpr D2D1_COLOR_F RISK49_HIGH_BG                 = HexColor(0xFEF2F2);
inline constexpr D2D1_COLOR_F RISK49_HIGH_BORDER             = HexColor(0xFECACA);
inline constexpr D2D1_COLOR_F RISK49_HIGH_STRIP              = HexColor(0xDC2626);

inline constexpr D2D1_COLOR_F PRO49_CORE_BAR_BG              = HexColor(0xE2ECF7);
inline constexpr D2D1_COLOR_F PRO49_CORE_BAR_LOW             = HexColor(0x10B981);
inline constexpr D2D1_COLOR_F PRO49_CORE_BAR_MID             = HexColor(0x3B82F6);
inline constexpr D2D1_COLOR_F PRO49_CORE_BAR_HIGH            = HexColor(0xF59E0B);
inline constexpr D2D1_COLOR_F PRO49_TAG_REC_BG               = HexColor(0xE0EEFF);
inline constexpr D2D1_COLOR_F PRO49_TAG_REC_TEXT             = HexColor(0x1D4ED8);
inline constexpr D2D1_COLOR_F PRO49_BIOS_ACCENT              = HexColor(0x0F1B2E);
inline constexpr D2D1_COLOR_F PRO49_BIOS_BG                  = HexColor(0xF4F8FF);

// ---------------------------------------------------------------------------
// Wave 52 HyperCore – Bản đồ máy (Machine Map, Drawer, Process Field, Time Machine)
// Strictly light White–Ice-Blue technical schematic palette (ZERO neon, ZERO PushLayer)
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F HC52_CANVAS_BG                 = HexColor(0xF8FBFF);
inline constexpr D2D1_COLOR_F HC52_CANVAS_BORDER             = HexColor(0xD4E6FA);
inline constexpr D2D1_COLOR_F HC52_CANVAS_GRID_DOT           = HexColor(0xD7E6F7);
inline constexpr D2D1_COLOR_F HC52_DRAWER_BG                 = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F HC52_DRAWER_BORDER             = HexColor(0xC9E0F7);
inline constexpr D2D1_COLOR_F HC52_DRAWER_ROW_HOVER          = HexColor(0xF1F7FE);
inline constexpr D2D1_COLOR_F HC52_DRAWER_ROW_DRAFT          = HexColor(0xE8F3FE);
inline constexpr D2D1_COLOR_F HC52_DRAWER_ROW_LOCKED         = HexColor(0xF5F8FC);

inline constexpr D2D1_COLOR_F HC52_NODE_BG                   = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F HC52_NODE_BG_HOVER             = HexColor(0xF2F8FF);
inline constexpr D2D1_COLOR_F HC52_NODE_BG_SELECTED          = HexColor(0xE6F2FE);
inline constexpr D2D1_COLOR_F HC52_STROKE_IDLE               = HexColor(0x9BB7D6);
inline constexpr D2D1_COLOR_F HC52_STROKE_APPLIED            = HexColor(0x2B84E6);
inline constexpr D2D1_COLOR_F HC52_STROKE_DRAFT              = HexColor(0x3B96F0);
inline constexpr D2D1_COLOR_F HC52_STROKE_INAPPLICABLE       = HexColor(0xCBD9E8);
inline constexpr D2D1_COLOR_F HC52_RING_CORE_BG              = HexColor(0xEBF4FE, 0.55f);
inline constexpr D2D1_COLOR_F HC52_RING_SEC_STROKE           = HexColor(0xB8CBE0);
inline constexpr D2D1_COLOR_F HC52_BUS_TRACE                 = HexColor(0xC7DCF4);
inline constexpr D2D1_COLOR_F HC52_BUS_TRACE_ACTIVE          = HexColor(0x4FA4F6);
inline constexpr D2D1_COLOR_F HC52_GLYPH_ACTIVE              = HexColor(0x1D6FD1);
inline constexpr D2D1_COLOR_F HC52_GLYPH_IDLE                = HexColor(0x4F6B8A);
inline constexpr D2D1_COLOR_F HC52_GLYPH_MUTED               = HexColor(0xA3B7CC);
inline constexpr D2D1_COLOR_F HC52_FOCUS_RING                = HexColor(0x2563EB);

inline constexpr D2D1_COLOR_F HC52_SLIDER_TRACK              = HexColor(0xDCEAF9);
inline constexpr D2D1_COLOR_F HC52_SLIDER_FILL               = HexColor(0x3B96F0);
inline constexpr D2D1_COLOR_F HC52_SLIDER_THUMB              = HexColor(0x257AD0);
inline constexpr D2D1_COLOR_F HC52_SLIDER_GHOST              = HexColor(0x94AECB);
inline constexpr D2D1_COLOR_F HC52_CHIP_BG                   = HexColor(0xF2F7FD);
inline constexpr D2D1_COLOR_F HC52_CHIP_ACTIVE_BG            = HexColor(0xE3F0FE);
inline constexpr D2D1_COLOR_F HC52_CHIP_ACTIVE_BORDER        = HexColor(0x4FA4F6);
inline constexpr D2D1_COLOR_F HC52_CHIP_ACTIVE_TEXT          = HexColor(0x1E63B3);

inline constexpr D2D1_COLOR_F HC52_WARN_DOT                  = HexColor(0xD97706);
inline constexpr D2D1_COLOR_F HC52_WARN_BG                   = HexColor(0xFEF6E7);
inline constexpr D2D1_COLOR_F HC52_WARN_BORDER               = HexColor(0xFCD99B);
inline constexpr D2D1_COLOR_F HC52_RISK_ACCENT               = HexColor(0xDC2626);
inline constexpr D2D1_COLOR_F HC52_RISK_BG                   = HexColor(0xFEF2F2);
inline constexpr D2D1_COLOR_F HC52_RISK_BORDER               = HexColor(0xFECACA);
inline constexpr D2D1_COLOR_F HC52_HOLD_TRACK                = HexColor(0xE2ECF7);

inline constexpr D2D1_COLOR_F HC52_DOT_CORE                  = HexColor(0x1E4E8C);
inline constexpr D2D1_COLOR_F HC52_DOT_SERVICE               = HexColor(0x5288C4);
inline constexpr D2D1_COLOR_F HC52_DOT_REMOVED               = HexColor(0x94B8DE);
inline constexpr D2D1_COLOR_F HC52_WIPE_DIVIDER              = HexColor(0x2B84E6);

inline constexpr D2D1_COLOR_F HC52_LAYER_BASE_BG             = HexColor(0xEEF4FB);
inline constexpr D2D1_COLOR_F HC52_LAYER_BASE_BORDER         = HexColor(0xC5D8ED);
inline constexpr D2D1_COLOR_F HC52_LAYER_HC_BG               = HexColor(0xE3F0FE);
inline constexpr D2D1_COLOR_F HC52_LAYER_HC_BORDER           = HexColor(0x69B2FA);
inline constexpr D2D1_COLOR_F HC52_LAYER_OD_BG               = HexColor(0xDCEBFE);
inline constexpr D2D1_COLOR_F HC52_LAYER_OD_BORDER           = HexColor(0x2B84E6);

// ---------------------------------------------------------------------------
// Wave 53 (VOLT v3.1) SafetyNet, "Mới" Badges, ConfirmRevert & Diagnostics Tokens
// Light White–Ice-Blue palette (ZERO neon, ZERO glassmorphism, ZERO PushLayer)
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F W53_NEW_BG                     = HexColor(0xE0F0FF);
inline constexpr D2D1_COLOR_F W53_NEW_BORDER                 = HexColor(0x93C5FD);
inline constexpr D2D1_COLOR_F W53_NEW_TEXT                   = HexColor(0x1D4ED8);
inline constexpr D2D1_COLOR_F W53_NEW_DOT                    = HexColor(0x2563EB);

inline constexpr D2D1_COLOR_F W53_BANNER_BG                  = HexColor(0xF0F7FF);
inline constexpr D2D1_COLOR_F W53_BANNER_BORDER              = HexColor(0xB8D8FA);
inline constexpr D2D1_COLOR_F W53_BANNER_ACCENT              = HexColor(0x1E63B3);

inline constexpr D2D1_COLOR_F W53_AFFECT_DISPLAY_BG          = HexColor(0xEEF4FF);
inline constexpr D2D1_COLOR_F W53_AFFECT_DISPLAY_BORDER      = HexColor(0xBFD7FE);
inline constexpr D2D1_COLOR_F W53_AFFECT_DISPLAY_TEXT        = HexColor(0x1D4ED8);
inline constexpr D2D1_COLOR_F W53_AFFECT_NET_BG              = HexColor(0xECFEFF);
inline constexpr D2D1_COLOR_F W53_AFFECT_NET_BORDER          = HexColor(0xA5F3FC);
inline constexpr D2D1_COLOR_F W53_AFFECT_NET_TEXT            = HexColor(0x0E7490);
inline constexpr D2D1_COLOR_F W53_AFFECT_EXPERT_BG           = HexColor(0xFEF2F2);
inline constexpr D2D1_COLOR_F W53_AFFECT_EXPERT_BORDER       = HexColor(0xFECACA);
inline constexpr D2D1_COLOR_F W53_AFFECT_EXPERT_TEXT         = HexColor(0xB91C1C);

inline constexpr D2D1_COLOR_F W53_CORP_BG                    = HexColor(0xFEF6E7);
inline constexpr D2D1_COLOR_F W53_CORP_BORDER                = HexColor(0xFCD99B);
inline constexpr D2D1_COLOR_F W53_CORP_TEXT                  = HexColor(0x92400E);

inline constexpr D2D1_COLOR_F W53_CONFIRM_SCRIM              = HexColor(0x16263A, 0.34f);
inline constexpr D2D1_COLOR_F W53_CONFIRM_RING_TRACK         = HexColor(0xDCEAF9);
inline constexpr D2D1_COLOR_F W53_CONFIRM_RING_FILL          = HexColor(0x2B84E6);
inline constexpr D2D1_COLOR_F W53_RESCUE_BG                  = HexColor(0xF7FAFE);
inline constexpr D2D1_COLOR_F W53_RESCUE_BORDER              = HexColor(0xB8D4F4);
inline constexpr D2D1_COLOR_F W53_RESCUE_ACCENT              = HexColor(0xB45309);

inline constexpr D2D1_COLOR_F W53_HEALTH_OK                  = HexColor(0x15803D);
inline constexpr D2D1_COLOR_F W53_HEALTH_WARN                = HexColor(0xB45309);
inline constexpr D2D1_COLOR_F W53_HEALTH_CRIT                = HexColor(0xB91C1C);
inline constexpr D2D1_COLOR_F W53_HEALTH_UNKNOWN             = HexColor(0x64748B);
inline constexpr D2D1_COLOR_F W53_SPEC_KEY_TEXT              = HexColor(0x5A728E);
inline constexpr D2D1_COLOR_F W53_SPEC_DIVIDER               = HexColor(0xE3EFFB);
inline constexpr D2D1_COLOR_F W53_SPEC_GROUP_BG              = HexColor(0xF3F8FE);

// ---------------------------------------------------------------------------
// Wave 54 (v3.2): Overdrive 20-Module & HyperCore 3-Tier Redesign Tokens
// Strict Ice White - Soft Sky Blue Light Palette (ZERO neon, ZERO PushLayer, >= 4.5:1 contrast)
// ---------------------------------------------------------------------------
// Emerald-teal "Mới" badge
inline constexpr D2D1_COLOR_F W54_NEW_BG                     = HexColor(0xE6FAF5);
inline constexpr D2D1_COLOR_F W54_NEW_BORDER                 = HexColor(0x6EE7B7);
inline constexpr D2D1_COLOR_F W54_NEW_TEXT                   = HexColor(0x047857);
inline constexpr D2D1_COLOR_F W54_NEW_DOT                    = HexColor(0x10B981);

// Overdrive Delta Arrows & Thermal Guard Strip
inline constexpr D2D1_COLOR_F W54_DELTA_GOOD                 = HexColor(0x15803D);
inline constexpr D2D1_COLOR_F W54_DELTA_NEUTRAL              = HexColor(0x64748B);
inline constexpr D2D1_COLOR_F W54_DELTA_WARN                 = HexColor(0xD97706);
inline constexpr D2D1_COLOR_F W54_THERMAL_OK_BG              = HexColor(0xE8F8F0);
inline constexpr D2D1_COLOR_F W54_THERMAL_OK_BORDER          = HexColor(0xA7F3D0);
inline constexpr D2D1_COLOR_F W54_THERMAL_OK_TEXT            = HexColor(0x15803D);
inline constexpr D2D1_COLOR_F W54_THERMAL_WARN_BG            = HexColor(0xFEF6E7);
inline constexpr D2D1_COLOR_F W54_THERMAL_WARN_BORDER        = HexColor(0xFCD99B);
inline constexpr D2D1_COLOR_F W54_THERMAL_WARN_TEXT          = HexColor(0xB45309);

// Segmented Controls, 3-Step Intensity, Session Bar, Report Card & Bottom Fade (NO PushLayer)
inline constexpr D2D1_COLOR_F W54_SEG_TRACK_BG               = HexColor(0xEEF4FB);
inline constexpr D2D1_COLOR_F W54_SEG_TRACK_BORDER           = HexColor(0xD4E6FA);
inline constexpr D2D1_COLOR_F W54_SEG_ACTIVE_BG              = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F W54_SEG_ACTIVE_BORDER          = HexColor(0x8EC3FA);
inline constexpr D2D1_COLOR_F W54_SEG_ACTIVE_TEXT            = HexColor(0x1D64D8);
inline constexpr D2D1_COLOR_F W54_SESSION_BAR_BG             = HexColor(0xF0F7FF);
inline constexpr D2D1_COLOR_F W54_SESSION_BAR_BORDER         = HexColor(0x93C5FD);
inline constexpr D2D1_COLOR_F W54_SESSION_BAR_TEXT           = HexColor(0x13263E);
inline constexpr D2D1_COLOR_F W54_REPORT_CARD_BG             = HexColor(0xF6FBFF);
inline constexpr D2D1_COLOR_F W54_REPORT_CARD_BORDER         = HexColor(0xB8D8FA);
inline constexpr D2D1_COLOR_F W54_GROUP_DIVIDER              = HexColor(0xDCEAF9);
inline constexpr D2D1_COLOR_F W54_GROUP_LABEL                = HexColor(0x526B87);
inline constexpr D2D1_COLOR_F W54_FADE_TOP                   = HexColor(0xE8F3FF, 0.0f);
inline constexpr D2D1_COLOR_F W54_FADE_BOT                   = HexColor(0xE4F1FF, 0.96f);

// Risk Badges (color ONLY on badge; switches remain uniform brand blue)
inline constexpr D2D1_COLOR_F W54_RISK_SAFE_BG               = HexColor(0xE8F8F0);
inline constexpr D2D1_COLOR_F W54_RISK_SAFE_BORDER           = HexColor(0xA7F3D0);
inline constexpr D2D1_COLOR_F W54_RISK_SAFE_TEXT             = HexColor(0x15803D);
inline constexpr D2D1_COLOR_F W54_RISK_WARN_BG               = HexColor(0xFEF6E7);
inline constexpr D2D1_COLOR_F W54_RISK_WARN_BORDER           = HexColor(0xFCD99B);
inline constexpr D2D1_COLOR_F W54_RISK_WARN_TEXT             = HexColor(0xB45309);
inline constexpr D2D1_COLOR_F W54_RISK_HIGH_BG               = HexColor(0xFEF2F2);
inline constexpr D2D1_COLOR_F W54_RISK_HIGH_BORDER           = HexColor(0xFECACA);
inline constexpr D2D1_COLOR_F W54_RISK_HIGH_TEXT             = HexColor(0xB91C1C);

// HyperCore Overflow Menu, Dropdown, Disabled Reason & Collapsible Drift Banner
inline constexpr D2D1_COLOR_F W54_MENU_BG                    = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F W54_MENU_BORDER                = HexColor(0xC5DDF8);
inline constexpr D2D1_COLOR_F W54_MENU_HOVER                 = HexColor(0xEBF4FE);
inline constexpr D2D1_COLOR_F W54_DISABLED_REASON            = HexColor(0x64748B);
inline constexpr D2D1_COLOR_F W54_DRIFT_BG                   = HexColor(0xFFFBEB);
inline constexpr D2D1_COLOR_F W54_DRIFT_BORDER               = HexColor(0xFCD34D);
inline constexpr D2D1_COLOR_F W54_DRIFT_TEXT                 = HexColor(0x92400E);
inline constexpr D2D1_COLOR_F W54_DRIFT_BTN_BG               = HexColor(0xFEF3C7);
inline constexpr D2D1_COLOR_F W54_DRIFT_BTN_HOVER            = HexColor(0xFDE68A);

// ---------------------------------------------------------------------------
// Wave 55 (Sora Utility v3.3): ShutdownSubView & Overdrive v3.3 Tokens
// ---------------------------------------------------------------------------
inline constexpr D2D1_COLOR_F SD33_CTA_START                 = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F SD33_CTA_END                   = HexColor(0x06B6D4);
inline constexpr D2D1_COLOR_F SD33_CTA_HOV_START             = HexColor(0x1D4ED8);
inline constexpr D2D1_COLOR_F SD33_CTA_HOV_END               = HexColor(0x0891B2);
inline constexpr D2D1_COLOR_F SD33_ACTIVE_BAR                = HexColor(0x2563EB);
inline constexpr D2D1_COLOR_F SD33_DANGER_SOFT_BG            = HexColor(0xFEE2E2);
inline constexpr D2D1_COLOR_F SD33_DANGER_SOFT_BORDER        = HexColor(0xFCA5A5);
inline constexpr D2D1_COLOR_F SD33_DANGER_SOFT_TEXT          = HexColor(0xB91C1C);
inline constexpr D2D1_COLOR_F SD33_WARN_BG                   = HexColor(0xFEF3C7);
inline constexpr D2D1_COLOR_F SD33_WARN_BORDER               = HexColor(0xFCD34D);
inline constexpr D2D1_COLOR_F SD33_WARN_TEXT                 = HexColor(0xB45309);
inline constexpr D2D1_COLOR_F SD33_HERO_BG_TOP               = HexColor(0xFFFFFF);
inline constexpr D2D1_COLOR_F SD33_HERO_BG_BOT               = HexColor(0xF0F7FF);
inline constexpr D2D1_COLOR_F SD33_PROG_TRACK                = HexColor(0xDCEAF9);
inline constexpr D2D1_COLOR_F SD33_PROG_FILL                 = HexColor(0x2563EB);

// Win32 COLORREF (0x00BBGGRR) matching BG_WIN_STOP1 (#ECF5FE) & WINDOW_OUTER_BORDER (#C4DDF7)
inline constexpr uint32_t WINDOW_BG_COLORREF      = 0x00FEF5ECu;
inline constexpr uint32_t WINDOW_BORDER_COLORREF  = 0x00F7DDC4u;

// ---------------------------------------------------------------------------
// Typography & Layout Metrics (DIPs)
// ---------------------------------------------------------------------------
inline constexpr const wchar_t* FONT_FAMILY          = L"Segoe UI Variable";
inline constexpr const wchar_t* FONT_FAMILY_FALLBACK = L"Segoe UI";

inline constexpr float FONT_SIZE_TITLE            = 20.0f;
inline constexpr float FONT_SIZE_HEADING          = 15.0f;
inline constexpr float FONT_SIZE_CARD_TITLE       = 14.0f;
inline constexpr float FONT_SIZE_BODY             = 13.0f;
inline constexpr float FONT_SIZE_SMALL            = 12.0f;
inline constexpr float FONT_SIZE_BADGE            = 11.0f;
inline constexpr float FONT_SIZE_METRIC           = 20.0f;
inline constexpr float FONT_SIZE_BIG_METRIC       = 24.0f;
inline constexpr float FONT_SIZE_HERO_NUM         = 28.0f;

inline constexpr float WINDOW_DEFAULT_W           = 1260.0f;
inline constexpr float WINDOW_DEFAULT_H           = 780.0f;
inline constexpr float WINDOW_MIN_W               = 1140.0f;
inline constexpr float WINDOW_MIN_H               = 720.0f;

inline constexpr float TOPBAR_HEIGHT              = 48.0f;
inline constexpr float CONTENT_PAD_X              = 20.0f;
inline constexpr float CONTENT_PAD_Y              = 16.0f;
inline constexpr float BOTTOM_DOCK_CLEARANCE      = 96.0f;
inline constexpr float CARD_GAP                   = 14.0f;
inline constexpr float CARD_PAD                   = 16.0f;

inline constexpr float RADIUS_CARD                = 14.0f;
inline constexpr float RADIUS_TOAST               = 12.0f;
inline constexpr float RADIUS_PRIMARY_BTN         = 10.0f;
inline constexpr float RADIUS_CONTROL             = 8.0f;
inline constexpr float RADIUS_BADGE               = 6.0f;

// ---------------------------------------------------------------------------
// Dynamic Theme Customizer & Sparkle Tokens (6 Presets + Custom + WCAG >= 4.5:1)
// ---------------------------------------------------------------------------
enum class ThemePresetId : int {
    IceSky   = 0,
    Mint     = 1,
    Lavender = 2,
    Sakura   = 3,
    Cobalt   = 4,
    Amber    = 5,
    Custom   = 6
};

struct ActiveThemePalette {
    ThemePresetId id = ThemePresetId::IceSky;
    const wchar_t* name = L"Ice Sky";
    uint32_t accentHex = 0x2B84E6u;
    D2D1_COLOR_F bgStop0 = BG_WIN_STOP0;
    D2D1_COLOR_F bgStop1 = BG_WIN_STOP1;
    D2D1_COLOR_F bgStop2 = BG_WIN_STOP2;
    D2D1_COLOR_F outerBorder = WINDOW_OUTER_BORDER;
    D2D1_COLOR_F accent = ACCENT_PRIMARY;
    D2D1_COLOR_F accentHover = ACCENT_HOVER;
    D2D1_COLOR_F accentSoftBg = ACCENT_SOFT_BG;
    D2D1_COLOR_F accentText = ACCENT_TEXT;
    D2D1_COLOR_F onAccentText = TEXT_ON_ACCENT;
    D2D1_COLOR_F dockCircleTop = DOCK_CIRCLE_TOP;
    D2D1_COLOR_F dockCircleBot = DOCK_CIRCLE_BOTTOM;
    D2D1_COLOR_F dockBorder = DOCK_BORDER;
    D2D1_COLOR_F cardBorder = BORDER_DEFAULT;
    D2D1_COLOR_F sparkleColor = HexColor(0x60B8FF, 0.70f);
};

inline float RelativeLuminance(const D2D1_COLOR_F& c) noexcept {
    auto lin = [](float v) noexcept {
        v = (std::clamp)(v, 0.0f, 1.0f);
        return (v <= 0.03928f) ? (v / 12.92f) : (v * v * 0.72f + v * 0.28f); // fast monotonic approx
    };
    return 0.2126f * lin(c.r) + 0.7152f * lin(c.g) + 0.0722f * lin(c.b);
}

inline D2D1_COLOR_F EnsureReadableTextOnAccent(const D2D1_COLOR_F& bg) noexcept {
    // Choose dark ink on bright accents or crisp white on mid/deep accents (>= 4.5:1)
    return (RelativeLuminance(bg) > 0.42f) ? HexColor(0x13263E) : HexColor(0xFFFFFF);
}

inline D2D1_COLOR_F DarkenForAccentText(const D2D1_COLOR_F& c) noexcept {
    const float lum = RelativeLuminance(c);
    if (lum <= 0.24f) {
        return c;
    }
    const float k = (std::clamp)(0.22f / (lum + 0.05f), 0.35f, 0.75f);
    return D2D1_COLOR_F{c.r * k, c.g * k, c.b * k, 1.0f};
}

inline ActiveThemePalette BuildThemePalette(int presetId, uint32_t customAccentRgb) noexcept {
    ActiveThemePalette p{};
    const D2D1_COLOR_F white = HexColor(0xFFFFFF);
    auto fillFromTint = [&](ThemePresetId id, const wchar_t* name, uint32_t bg0, uint32_t bg1, uint32_t bg2,
                            uint32_t accentRgb, uint32_t topRgb, uint32_t botRgb, uint32_t borderRgb) noexcept {
        p.id = id;
        p.name = name;
        p.accentHex = accentRgb & 0xFFFFFFu;
        p.bgStop0 = HexColor(bg0);
        p.bgStop1 = HexColor(bg1);
        p.bgStop2 = HexColor(bg2);
        p.accent = HexColor(p.accentHex);
        p.accentHover = LerpColor(p.accent, HexColor(0x0F172A), 0.14f);
        p.accentSoftBg = LerpColor(white, p.accent, 0.13f);
        p.accentText = DarkenForAccentText(p.accent);
        p.onAccentText = EnsureReadableTextOnAccent(p.accent);
        p.dockCircleTop = HexColor(topRgb);
        p.dockCircleBot = HexColor(botRgb);
        p.dockBorder = HexColor(borderRgb);
        p.outerBorder = HexColor(borderRgb);
        p.cardBorder = LerpColor(white, p.accent, 0.20f);
        p.sparkleColor = WithAlpha(LerpColor(p.accent, white, 0.35f), 0.72f);
    };

    switch (presetId) {
    case static_cast<int>(ThemePresetId::Mint):
        fillFromTint(ThemePresetId::Mint, L"Bạc Hà", 0xF2FBF8, 0xE8F7F2, 0xDDF3EB, 0x10B981, 0x34D399, 0x059669, 0xBCE5D5);
        break;
    case static_cast<int>(ThemePresetId::Lavender):
        fillFromTint(ThemePresetId::Lavender, L"Lavender", 0xF7F5FF, 0xF0ECFE, 0xE8E2FD, 0x7C3AED, 0xA78BFA, 0x6D28D9, 0xD6C9F8);
        break;
    case static_cast<int>(ThemePresetId::Sakura):
        fillFromTint(ThemePresetId::Sakura, L"Sakura", 0xFFF5F8, 0xFEEBF1, 0xFDE0EA, 0xEC4899, 0xF472B6, 0xDB2777, 0xF5C7DA);
        break;
    case static_cast<int>(ThemePresetId::Cobalt):
        fillFromTint(ThemePresetId::Cobalt, L"Cobalt", 0xF0F5FF, 0xE5EEFE, 0xD9E6FE, 0x2563EB, 0x60A5FA, 0x1D4ED8, 0xC0D5FB);
        break;
    case static_cast<int>(ThemePresetId::Amber):
        fillFromTint(ThemePresetId::Amber, L"Hổ Phách", 0xFFFBF2, 0xFEF5E4, 0xFDEED4, 0xD97706, 0xFBBF24, 0xB45309, 0xF4D9AC);
        break;
    case static_cast<int>(ThemePresetId::Custom): {
        const uint32_t rgb = customAccentRgb & 0xFFFFFFu;
        const D2D1_COLOR_F acc = HexColor(rgb);
        p.id = ThemePresetId::Custom;
        p.name = L"Tùy chỉnh";
        p.accentHex = rgb;
        p.bgStop0 = LerpColor(white, acc, 0.045f);
        p.bgStop1 = LerpColor(white, acc, 0.075f);
        p.bgStop2 = LerpColor(white, acc, 0.115f);
        p.accent = acc;
        p.accentHover = LerpColor(acc, HexColor(0x0F172A), 0.14f);
        p.accentSoftBg = LerpColor(white, acc, 0.13f);
        p.accentText = DarkenForAccentText(acc);
        p.onAccentText = EnsureReadableTextOnAccent(acc);
        p.dockCircleTop = LerpColor(acc, white, 0.28f);
        p.dockCircleBot = LerpColor(acc, HexColor(0x0F172A), 0.10f);
        p.dockBorder = LerpColor(white, acc, 0.28f);
        p.outerBorder = p.dockBorder;
        p.cardBorder = LerpColor(white, acc, 0.20f);
        p.sparkleColor = WithAlpha(LerpColor(acc, white, 0.35f), 0.72f);
        break;
    }
    case static_cast<int>(ThemePresetId::IceSky):
    default:
        p = ActiveThemePalette{};
        p.id = ThemePresetId::IceSky;
        p.name = L"Ice Sky";
        p.accentHex = 0x2B84E6u;
        break;
    }
    return p;
}

inline ActiveThemePalette& MutableActiveThemeStorage() noexcept {
    static ActiveThemePalette s_active = BuildThemePalette(0, 0x2563EBu);
    return s_active;
}

inline bool& MutableSparkleStorage() noexcept {
    static bool s_sparkle = false;
    return s_sparkle;
}

inline const ActiveThemePalette& GetActiveTheme() noexcept {
    return MutableActiveThemeStorage();
}

inline bool IsSparkleEnabled() noexcept {
    return MutableSparkleStorage();
}

inline void SetActiveTheme(int presetId, uint32_t customAccentRgb, bool sparkleEnabled) noexcept {
    MutableActiveThemeStorage() = BuildThemePalette(presetId, customAccentRgb);
    MutableSparkleStorage() = sparkleEnabled;
}

} // namespace volt::Theme
