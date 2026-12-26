#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <d2d1.h>

#include <algorithm>
#include <cmath>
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
inline D2D1_COLOR_F BG_WIN_STOP0 = HexColor(0xF2F8FF); // 0%
inline D2D1_COLOR_F BG_WIN_STOP1 = HexColor(0xECF5FE); // 50%
inline D2D1_COLOR_F BG_WIN_STOP2 = HexColor(0xE6F2FE); // 100%
inline D2D1_COLOR_F BG_WINDOW = BG_WIN_STOP1;
inline D2D1_COLOR_F WINDOW_OUTER_BORDER = HexColor(0xC4DDF7);
inline constexpr float        WINDOW_CORNER_RADIUS = 16.0f;

// ---------------------------------------------------------------------------
// Card Surfaces, Icon Boxes, Dividers & Borders (Flat Crisp White-Sky UI)
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F BG_CARD_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F BG_CARD_BOTTOM = HexColor(0xF5FAFF);
inline D2D1_COLOR_F BG_CARD = BG_CARD_TOP;
inline D2D1_COLOR_F BG_SURFACE = BG_CARD;
inline D2D1_COLOR_F BG_CARD_TINT = HexColor(0xF0F6FE);
inline D2D1_COLOR_F BG_SURFACE_HOVER = HexColor(0xEBF3FD);
inline D2D1_COLOR_F BG_SURFACE_SUBTLE = HexColor(0xEEF3F9);

inline D2D1_COLOR_F BORDER_DEFAULT = HexColor(0xD4E6FA);
inline D2D1_COLOR_F BORDER_SUBTLE = BORDER_DEFAULT;
inline D2D1_COLOR_F BORDER_ACTIVE = HexColor(0xB8D4F4);
inline D2D1_COLOR_F BORDER_STRONG = BORDER_ACTIVE;

inline D2D1_COLOR_F ICON_BOX_BG = HexColor(0xEBF4FE);
inline D2D1_COLOR_F ICON_BOX_BORDER = HexColor(0xD4E6FA);
inline D2D1_COLOR_F ICON_STROKE = HexColor(0x2E7FD6);
inline D2D1_COLOR_F DIVIDER_SOFT = HexColor(0xE3EFFB);

// ---------------------------------------------------------------------------
// Floating Curved-Notch Bottom Dock (Crystal-White + Soft Sky Orb)
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F DOCK_BG_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F DOCK_BG_BOTTOM = HexColor(0xEDF6FF);
inline D2D1_COLOR_F DOCK_BORDER = HexColor(0xC5DDF8);
inline D2D1_COLOR_F DOCK_OUTER_HALO = HexColor(0xCFE3FA, 0.45f);
inline D2D1_COLOR_F DOCK_ICON_INACTIVE = HexColor(0x567496);
inline D2D1_COLOR_F DOCK_ICON_HOVER = HexColor(0x2B84E6);
inline D2D1_COLOR_F DOCK_HOVER_CIRCLE = HexColor(0xE3F1FE);
inline D2D1_COLOR_F DOCK_CIRCLE_TOP = HexColor(0x5CB3FF);
inline D2D1_COLOR_F DOCK_CIRCLE_BOTTOM = HexColor(0x2B84E6);
inline D2D1_COLOR_F DOCK_CIRCLE_INNER_RING = HexColor(0xFFFFFF, 0.35f);
inline D2D1_COLOR_F DOCK_CIRCLE_RING = DOCK_CIRCLE_INNER_RING;
inline D2D1_COLOR_F DOCK_ICON_ACTIVE = HexColor(0xFFFFFF);

// ---------------------------------------------------------------------------
// Soft Sky Blue Accent & Telemetry Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F ACCENT_PRIMARY = HexColor(0x4DA3F5);
inline D2D1_COLOR_F ACCENT_HOVER = HexColor(0x358FE6);
inline D2D1_COLOR_F ACCENT_PRESSED = HexColor(0x257AD0);
inline D2D1_COLOR_F ACCENT_SOFT_BG = HexColor(0xE3F0FE);
inline D2D1_COLOR_F ACCENT_TEXT = HexColor(0x1D66B8);
inline D2D1_COLOR_F TEXT_ON_ACCENT = HexColor(0xFFFFFF);

inline D2D1_COLOR_F CHART_CPU_LINE = HexColor(0x4DA3F5);
inline D2D1_COLOR_F CHART_RAM_LINE = HexColor(0x38BDF8);
inline D2D1_COLOR_F CHART_GRID_LINE = HexColor(0xEBF1F8);

inline D2D1_COLOR_F RING_TRACK_BG = HexColor(0xE3EEF9);
inline D2D1_COLOR_F RING_ACTIVE_END = HexColor(0x22C55E);

// ---------------------------------------------------------------------------
// Typography Colors
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F TEXT_PRIMARY = HexColor(0x16263A);
inline D2D1_COLOR_F TEXT_SECONDARY = HexColor(0x5A728E);
inline D2D1_COLOR_F TEXT_MUTED = HexColor(0x8BA3BD);

// ---------------------------------------------------------------------------
// Interactive Buttons (Soft Sky Blue Gradient Primary + Ice Secondary)
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F BTN_PRIMARY_TOP = HexColor(0x56AAF7);
inline D2D1_COLOR_F BTN_PRIMARY_BOTTOM = HexColor(0x368EE8);
inline D2D1_COLOR_F BTN_PRIMARY_HOVER_TOP = HexColor(0x429AF0);
inline D2D1_COLOR_F BTN_PRIMARY_HOVER_BOTTOM = HexColor(0x267ED8);
inline D2D1_COLOR_F BTN_PRIMARY_PRESSED_TOP = HexColor(0x358BE2);
inline D2D1_COLOR_F BTN_PRIMARY_PRESSED_BOTTOM = HexColor(0x1E6FC4);

inline D2D1_COLOR_F BTN_PRIMARY_BG = ACCENT_PRIMARY;
inline D2D1_COLOR_F BTN_PRIMARY_HOVER = ACCENT_HOVER;
inline D2D1_COLOR_F BTN_PRIMARY_TEXT = TEXT_ON_ACCENT;

inline D2D1_COLOR_F BTN_SEC_BG = HexColor(0xEEF6FF);
inline D2D1_COLOR_F BTN_SEC_HOVER_BG = HexColor(0xE1F0FE);
inline D2D1_COLOR_F BTN_SEC_BORDER = HexColor(0xC9E1FA);
inline D2D1_COLOR_F BTN_SEC_TEXT = HexColor(0x1E63B3);

inline D2D1_COLOR_F BTN_SECONDARY_BG = BTN_SEC_BG;
inline D2D1_COLOR_F BTN_SECONDARY_HOVER = BTN_SEC_HOVER_BG;

// ---------------------------------------------------------------------------
// Pastel Semantic Status Pairs (Background + Foreground)
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F STATUS_OK_BG = HexColor(0xE8F8F0);
inline D2D1_COLOR_F STATUS_OK = HexColor(0x15803D);

inline D2D1_COLOR_F STATUS_WARN_BG = HexColor(0xFEF6E7);
inline D2D1_COLOR_F STATUS_WARN = HexColor(0xB45309);

inline D2D1_COLOR_F STATUS_ERROR_BG = HexColor(0xFDECEC);
inline D2D1_COLOR_F STATUS_ERROR = HexColor(0xB91C1C);

// ---------------------------------------------------------------------------
// Floating Toast Notification Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F TOAST_BG_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F TOAST_BG_BOTTOM = HexColor(0xF4F9FF);
inline D2D1_COLOR_F TOAST_BORDER = HexColor(0xCFE3FA);
inline D2D1_COLOR_F TOAST_SPINNER_TRACK = HexColor(0xDCEBFA);
inline D2D1_COLOR_F TOAST_SPINNER_ARC = ACCENT_PRIMARY;
inline D2D1_COLOR_F TOAST_OFF_BG = HexColor(0xE3F0FE);
inline D2D1_COLOR_F TOAST_OFF_ICON = HexColor(0x2B84E6);

// ---------------------------------------------------------------------------
// Tweaks Sidebar, Risk Icons, Toggle & Emulator Status Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F SIDEBAR_BG_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F SIDEBAR_BG_BOTTOM = HexColor(0xF3F9FF);
inline D2D1_COLOR_F SIDEBAR_BORDER = HexColor(0xD6E7FA);
inline D2D1_COLOR_F SIDEBAR_MINI_BG = HexColor(0xF2F8FF);
inline D2D1_COLOR_F SIDEBAR_LABEL = HexColor(0x7B93AF);
inline D2D1_COLOR_F SUBTAB_DIVIDER = HexColor(0xDCEAF8);
inline D2D1_COLOR_F CARD_HOVER_BORDER = HexColor(0x9AC8F7);
inline D2D1_COLOR_F TOGGLE_OFF_TRACK = HexColor(0xDCE7F3);
inline D2D1_COLOR_F RISK_SAFE_ICON = HexColor(0x16A34A);
inline D2D1_COLOR_F RISK_WARN_ICON = HexColor(0xD97706);
inline D2D1_COLOR_F EMU_DISCONNECTED_BG = HexColor(0xF1F5F9);
inline D2D1_COLOR_F EMU_DISCONNECTED_DOT = HexColor(0x94A3B8);

// ---------------------------------------------------------------------------
// Phase 8 Polish Tokens (Sidebar, Header, ON/OFF Cards, Toggle, Scrollbar, Danger)
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F SIDEBAR_ACTIVE_TOP = HexColor(0xE4F1FE);
inline D2D1_COLOR_F SIDEBAR_ACTIVE_BOT = HexColor(0xD8ECFE);
inline D2D1_COLOR_F SIDEBAR_ACCENT_BAR = HexColor(0x3B96F0);
inline D2D1_COLOR_F SIDEBAR_ACTIVE_ICON = HexColor(0x2378D4);
inline D2D1_COLOR_F SIDEBAR_ACTIVE_TEXT = HexColor(0x1759A8);
inline D2D1_COLOR_F SIDEBAR_COUNT_TEXT = HexColor(0x1E6CC4);
inline D2D1_COLOR_F SIDEBAR_MUTED_COUNT = HexColor(0x7E97B3);
inline D2D1_COLOR_F SIDEBAR_PROGRESS_TRACK = HexColor(0xE2EEF9);

inline D2D1_COLOR_F HEADER_TITLE_DEEP = HexColor(0x132338);
inline D2D1_COLOR_F HEADER_PILL_BG = HexColor(0xE7F3FE);
inline D2D1_COLOR_F HEADER_PILL_BORDER = HexColor(0xCEE5FC);
inline D2D1_COLOR_F HEADER_PILL_TEXT = HexColor(0x1D63B5);
inline D2D1_COLOR_F HEADER_SUBTITLE = HexColor(0x617994);

inline D2D1_COLOR_F CARD_OFF_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F CARD_OFF_BOT = HexColor(0xFAFDFE);
inline D2D1_COLOR_F CARD_OFF_BORDER = HexColor(0xDCE9F7);
inline D2D1_COLOR_F CARD_OFF_HOVER_BORDER = HexColor(0xA8D0F7);
inline D2D1_COLOR_F CARD_OFF_ICON_BG = HexColor(0xEEF5FC);
inline D2D1_COLOR_F CARD_OFF_ICON_STROKE = HexColor(0x58789B);

inline D2D1_COLOR_F CARD_ON_TOP = HexColor(0xF2F8FF);
inline D2D1_COLOR_F CARD_ON_BOT = HexColor(0xE7F3FF);
inline D2D1_COLOR_F CARD_ON_BORDER = HexColor(0x86C1F9);
inline D2D1_COLOR_F CARD_ON_ICON_BG = HexColor(0xD6EAFF);
inline D2D1_COLOR_F CARD_ON_ICON_STROKE = HexColor(0x1D72D4);
inline D2D1_COLOR_F CARD_ON_LABEL = HexColor(0x1D72D4);
inline D2D1_COLOR_F CARD_REBOOT_LABEL = HexColor(0xC26D0A);

inline D2D1_COLOR_F TOGGLE_OFF_BG = HexColor(0xE2ECF6);
inline D2D1_COLOR_F TOGGLE_OFF_BORDER = HexColor(0xC6D8EA);
inline D2D1_COLOR_F TOGGLE_ON_TOP = HexColor(0x4EA5F7);
inline D2D1_COLOR_F TOGGLE_ON_BOT = HexColor(0x2B84E6);

// Scrollbars hidden app-wide (wheel/keyboard/touchpad scrolling remain 100% active)
inline D2D1_COLOR_F SCROLL_THUMB = HexColor(0x000000, 0.0f);
inline D2D1_COLOR_F SCROLL_THUMB_HOVER = HexColor(0x000000, 0.0f);
inline D2D1_COLOR_F SCROLL_THUMB_DRAG = HexColor(0x000000, 0.0f);

inline D2D1_COLOR_F DANGER_BTN_BG = HexColor(0xFEE2E2);
inline D2D1_COLOR_F DANGER_BTN_BORDER = HexColor(0xFCA5A5);
inline D2D1_COLOR_F DANGER_BTN_TEXT = HexColor(0xB91C1C);
inline D2D1_COLOR_F DANGER_HOVER_BORDER = HexColor(0xFACACA);

inline D2D1_COLOR_F VIEWPORT_FADE_COLOR = HexColor(0xE6F2FE);

// ---------------------------------------------------------------------------
// Phase 10 Row, Segmented Control & Category Badge Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F ROW_DIVIDER = HexColor(0xEAF2FB);
inline D2D1_COLOR_F ROW_HOVER = HexColor(0xF3F8FF);
inline D2D1_COLOR_F ROW_CHILD_BG = HexColor(0xF6FAFF);
inline D2D1_COLOR_F SEG_WRAP_BG = HexColor(0xEEF5FC);
inline D2D1_COLOR_F SEG_ACTIVE_BORDER = HexColor(0xCEE3FA);
inline D2D1_COLOR_F BADGE_GOOGLE_BG = HexColor(0xE6F2FE);
inline D2D1_COLOR_F BADGE_SYS_BG = HexColor(0xEFF4F9);
inline D2D1_COLOR_F BADGE_SYS_TEXT = HexColor(0x4E6680);
inline D2D1_COLOR_F BADGE_DISABLED_BG = HexColor(0xF1F5F9);
inline D2D1_COLOR_F BADGE_DISABLED_TEXT = HexColor(0x64748B);
inline D2D1_COLOR_F BTN_OK_BORDER = HexColor(0xBBF7D0);
inline D2D1_COLOR_F BTN_DANGER_SOFT_BG = HexColor(0xFEF2F2);
inline D2D1_COLOR_F BTN_DANGER_SOFT_BORDER = HexColor(0xFECACA);

// ---------------------------------------------------------------------------
// Phase 13 Titlebar & Tactile Bento Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F TITLEBAR_BRAND_TEXT = HexColor(0x122338);
inline D2D1_COLOR_F TITLEBAR_VER_BG = HexColor(0xE6F2FE);
inline D2D1_COLOR_F TITLEBAR_VER_BORDER = HexColor(0xCCE4FC);
inline D2D1_COLOR_F TITLEBAR_VER_TEXT = HexColor(0x1D66B8);

inline D2D1_COLOR_F WINBTN_MIN_BG = HexColor(0xF4F9FF);
inline D2D1_COLOR_F WINBTN_MIN_BORDER = HexColor(0xD4E6FA);
inline D2D1_COLOR_F WINBTN_MIN_ICON = HexColor(0x476482);
inline D2D1_COLOR_F WINBTN_MIN_HOVER_BG = HexColor(0xE1F0FE);
inline D2D1_COLOR_F WINBTN_MIN_HOVER_BORDER = HexColor(0xA8D0F8);
inline D2D1_COLOR_F WINBTN_MIN_HOVER_ICON = HexColor(0x1A64B8);

inline D2D1_COLOR_F WINBTN_CLOSE_BG = HexColor(0xFFF3F4);
inline D2D1_COLOR_F WINBTN_CLOSE_BORDER = HexColor(0xFAD4D8);
inline D2D1_COLOR_F WINBTN_CLOSE_ICON = HexColor(0xD94854);
inline D2D1_COLOR_F WINBTN_CLOSE_HOVER_TOP = HexColor(0xFB5672);
inline D2D1_COLOR_F WINBTN_CLOSE_HOVER_BOT = HexColor(0xE11D48);

inline D2D1_COLOR_F SIDEBAR_ACTIVE_DOT = HexColor(0x3B96F0);
inline D2D1_COLOR_F TITLE_GENZ = HexColor(0x112136);
inline D2D1_COLOR_F PILL_HW_BORDER = HexColor(0xCBE3FC);
inline D2D1_COLOR_F PILL_HW_TEXT = HexColor(0x1B64B8);

inline D2D1_COLOR_F CARD_BENTO_OFF_HOVER = HexColor(0xFAFCFF);
inline D2D1_COLOR_F CARD_BENTO_OFF_HOVER_BORDER = HexColor(0x9CC9F7);
inline D2D1_COLOR_F CARD_BENTO_ON_TOP = HexColor(0xEFF7FF);
inline D2D1_COLOR_F CARD_BENTO_ON_BOT = HexColor(0xE5F2FF);
inline D2D1_COLOR_F CARD_BENTO_ON_BORDER = HexColor(0x7BB9F8);
inline D2D1_COLOR_F CARD_BENTO_TITLE = HexColor(0x132338);
inline D2D1_COLOR_F CARD_BENTO_DESC = HexColor(0x5C748E);
inline D2D1_COLOR_F PILL_SAFE_BG = HexColor(0xE7F8EF);
inline D2D1_COLOR_F ON_DOT_TEXT = HexColor(0x1C70D1);
inline D2D1_COLOR_F TOGGLE_ON_DEEP_BOT = HexColor(0x2780E3);

// ---------------------------------------------------------------------------
// Phase 15 Turbo Bento Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F TURBO_ACTIVE_BG_BOT = HexColor(0xE3F1FF);
inline D2D1_COLOR_F TURBO_STOP_BG = HexColor(0xFFF1F2);
inline D2D1_COLOR_F TURBO_STOP_BORDER = HexColor(0xFDA4AF);
inline D2D1_COLOR_F TURBO_STOP_HOVER_BG = HexColor(0xFFE4E6);
inline D2D1_COLOR_F TURBO_STOP_TEXT = HexColor(0xBE123C);
inline D2D1_COLOR_F TURBO_RAM_HIGH = HexColor(0xF59E0B);
inline D2D1_COLOR_F TURBO_RAM_WARN_TEXT = HexColor(0xC26D0A);
inline D2D1_COLOR_F TURBO_STATUS_NOTE = HexColor(0x256CC2);
inline D2D1_COLOR_F TURBO_READY_PILL_BG = HexColor(0xEEF5FC);
inline D2D1_COLOR_F TURBO_READY_PILL_TEXT = HexColor(0x4E6680);
inline D2D1_COLOR_F TURBO_ON_PILL_BG = HexColor(0xE6F7EE);

// ---------------------------------------------------------------------------
// Phase 16 Turbo Cockpit / Gauge / Orb / Feature Card Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F TURBO_PURGE_TOP = HexColor(0x4BA3F7);
inline D2D1_COLOR_F TURBO_PURGE_BOT = HexColor(0x257CE0);
inline D2D1_COLOR_F TURBO_PURGE_HOVER_TOP = HexColor(0x3B96F0);
inline D2D1_COLOR_F TURBO_PURGE_HOVER_BOT = HexColor(0x1D6FD1);

inline D2D1_COLOR_F TURBO_DOT_READY = HexColor(0x22C55E);
inline D2D1_COLOR_F TURBO_DOT_ACTIVE = HexColor(0x10B981);
inline D2D1_COLOR_F TURBO_DOT_HALO = HexColor(0x22C55E, 0.28f);

inline D2D1_COLOR_F TURBO_CARD_BOT = HexColor(0xF7FBFF);
inline D2D1_COLOR_F TURBO_DIVIDER = HexColor(0xEAF2FB);
inline D2D1_COLOR_F TURBO_CARD_ACTIVE_BORDER = HexColor(0x7BB9F8);

inline D2D1_COLOR_F TURBO_OUTER_ARC = HexColor(0x4CA3F7);
inline D2D1_COLOR_F TURBO_OUTER_ARC_SOFT = HexColor(0x4CA3F7, 0.38f);

inline D2D1_COLOR_F TURBO_ARC_BLUE_START = HexColor(0x2563EB);
inline D2D1_COLOR_F TURBO_ARC_CYAN_END = HexColor(0x22B8CF);
inline D2D1_COLOR_F TURBO_ARC_ON_START = HexColor(0x0EA5E9);
inline D2D1_COLOR_F TURBO_ARC_ON_END = HexColor(0x10B981);
inline D2D1_COLOR_F TURBO_ARC_WARN_START = HexColor(0xF59E0B);
inline D2D1_COLOR_F TURBO_ARC_WARN_END = HexColor(0xEF4444);
inline D2D1_COLOR_F TURBO_ARC_TRACK = HexColor(0xE3EEF9);
inline D2D1_COLOR_F TURBO_ARC_TIP_DOT = HexColor(0xFFFFFF);

inline D2D1_COLOR_F TURBO_TICK_INACTIVE = HexColor(0xD5E4F4);
inline D2D1_COLOR_F TURBO_TICK_ACTIVE = HexColor(0x38A3F1);
inline D2D1_COLOR_F TURBO_TICK_ACTIVE_ON = HexColor(0x10B981);
inline D2D1_COLOR_F TURBO_TICK_WARN = HexColor(0xF59E0B);

inline D2D1_COLOR_F TURBO_HALO_INNER = HexColor(0x60C7FA, 0.34f);
inline D2D1_COLOR_F TURBO_HALO_MID = HexColor(0x4DA3F5, 0.12f);
inline D2D1_COLOR_F TURBO_HALO_OUTER = HexColor(0x4DA3F5, 0.0f);

inline D2D1_COLOR_F TURBO_ORB_WHITE_RING = HexColor(0xFFFFFF, 0.85f);
inline D2D1_COLOR_F TURBO_ORB_BLUE_CENTER = HexColor(0x60C7FA);
inline D2D1_COLOR_F TURBO_ORB_BLUE_EDGE = HexColor(0x287FE4);
inline D2D1_COLOR_F TURBO_ORB_BLUE_HOVER_CENTER = HexColor(0x72D0FF);
inline D2D1_COLOR_F TURBO_ORB_BLUE_HOVER_EDGE = HexColor(0x1E72D8);
inline D2D1_COLOR_F TURBO_ORB_CORAL_CENTER = HexColor(0xFB7185);
inline D2D1_COLOR_F TURBO_ORB_CORAL_EDGE = HexColor(0xE11D48);

inline D2D1_COLOR_F TURBO_FEAT_BORDER = HexColor(0xDCEAF9);
inline D2D1_COLOR_F TURBO_FEAT_HOVER_BG = HexColor(0xF4F9FF);
inline D2D1_COLOR_F TURBO_FEAT_ICON_BG = HexColor(0xEDF5FE);
inline D2D1_COLOR_F TURBO_PILL_NEUTRAL_BG = HexColor(0xF1F5F9);
inline D2D1_COLOR_F TURBO_PILL_NEUTRAL_TEXT = HexColor(0x64748B);
inline D2D1_COLOR_F TURBO_BANNER_BORDER = HexColor(0xC6F0D8);

// ---------------------------------------------------------------------------
// Phase 18 Pro Turbo Card Elevation, 4-Segment Nodes & Glass Bezel Orb Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F TURBO_PRO_CARD_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F TURBO_PRO_CARD_BOT = HexColor(0xFAFDFE);
inline D2D1_COLOR_F TURBO_ELEV_SHADOW_1 = HexColor(0x1B64B8, 0.05f);
inline D2D1_COLOR_F TURBO_ELEV_SHADOW_2 = HexColor(0x1B64B8, 0.025f);
inline D2D1_COLOR_F TURBO_CARD_TOP_HIGHLIGHT = HexColor(0xFFFFFF, 0.90f);

inline D2D1_COLOR_F TURBO_SEG_DOT_CYAN = HexColor(0x38BDF8);
inline D2D1_COLOR_F TURBO_SEG_DOT_BLUE = HexColor(0x2580E8);

inline D2D1_COLOR_F TURBO_ORB_GLASS_RING = HexColor(0xE2F0FE);
inline D2D1_COLOR_F TURBO_ORB_SPECULAR_RING = HexColor(0xFFFFFF);
inline D2D1_COLOR_F TURBO_ORB_PRO_CENTER = HexColor(0x66CCFC);
inline D2D1_COLOR_F TURBO_ORB_PRO_EDGE = HexColor(0x2278DF);
inline D2D1_COLOR_F TURBO_ORB_PRO_HOVER_CENTER = HexColor(0x78D4FF);
inline D2D1_COLOR_F TURBO_ORB_PRO_HOVER_EDGE = HexColor(0x1B6AD1);
inline D2D1_COLOR_F TURBO_ORB_TOP_SHEEN = HexColor(0xFFFFFF, 0.24f);

// ---------------------------------------------------------------------------
// Phase 19 Precision Telemetry, Orbital Tech Dial & Unified Control Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F TURBO_RAM_LABEL = HexColor(0x152538);
inline D2D1_COLOR_F TURBO_RAM_PILL_OK_BG = HexColor(0xEBF4FE);
inline D2D1_COLOR_F TURBO_RAM_PILL_OK_TEXT = HexColor(0x1B64B8);
inline D2D1_COLOR_F TURBO_RAM_PILL_WARN_BG = HexColor(0xFFF3E0);
inline D2D1_COLOR_F TURBO_RAM_PILL_WARN_TEXT = HexColor(0xC26D0A);
inline D2D1_COLOR_F TURBO_RAM_PILL_ON_BG = HexColor(0xE6F8EE);
inline D2D1_COLOR_F TURBO_RAM_PILL_ON_TEXT = HexColor(0x15803D);

inline D2D1_COLOR_F TURBO_RETICLE_DASH = HexColor(0xC9DFF6, 0.75f);
inline D2D1_COLOR_F TURBO_RETICLE_TICK = HexColor(0x9DC5F0);
inline D2D1_COLOR_F TURBO_ORBIT_MAIN = HexColor(0x3B96F5, 0.80f);
inline D2D1_COLOR_F TURBO_ORBIT_SUB = HexColor(0x7CB9FA, 0.55f);
inline D2D1_COLOR_F TURBO_ARC_WARN_ROSE_END = HexColor(0xF43F5E);
inline D2D1_COLOR_F TURBO_BEZEL_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F TURBO_BEZEL_BOT = HexColor(0xCDE2F8);
inline D2D1_COLOR_F TURBO_BEZEL_BORDER = HexColor(0xB8D6F5);
inline D2D1_COLOR_F TURBO_ORB_P19_CENTER = HexColor(0x62C8FC);
inline D2D1_COLOR_F TURBO_ORB_P19_EDGE = HexColor(0x2076DE);
inline D2D1_COLOR_F TURBO_ORB_SPECULAR_ARC = HexColor(0xFFFFFF, 0.45f);
inline D2D1_COLOR_F TURBO_ORB_SUBLABEL = HexColor(0xFFFFFF, 0.88f);

inline D2D1_COLOR_F TURBO_TELEM_BG = HexColor(0xF8FBFF);
inline D2D1_COLOR_F TURBO_TELEM_LABEL = HexColor(0x647C96);
inline D2D1_COLOR_F TURBO_TELEM_DOT_RAM = HexColor(0x3B82F6);
inline D2D1_COLOR_F TURBO_TELEM_DOT_PING = HexColor(0x06B6D4);
inline D2D1_COLOR_F TURBO_TELEM_DOT_SAFE = HexColor(0x16A34A);

inline D2D1_COLOR_F TURBO_RAIL_ON = HexColor(0x2580E8);
inline D2D1_COLOR_F TURBO_RAIL_OFF = HexColor(0xDCE7F5);
inline D2D1_COLOR_F TURBO_ICONBOX_ON_TOP = HexColor(0xF2F8FF);
inline D2D1_COLOR_F TURBO_ICONBOX_ON_BOT = HexColor(0xE0EEFE);
inline D2D1_COLOR_F TURBO_ICONBOX_ON_BORDER = HexColor(0xCBE1FB);
inline D2D1_COLOR_F TURBO_ICONBOX_OFF_BG = HexColor(0xF4F7FB);
inline D2D1_COLOR_F TURBO_ICONBOX_OFF_BORDER = HexColor(0xE2EAF3);
inline D2D1_COLOR_F TURBO_TOGGLE_INNER_RIM = HexColor(0x0F3D75, 0.10f);
inline D2D1_COLOR_F TURBO_TOGGLE_KNOB_SHADOW = HexColor(0x1B64B8, 0.16f);
inline D2D1_COLOR_F TURBO_BTN_TOP_SHEEN = HexColor(0xFFFFFF, 0.35f);
inline D2D1_COLOR_F TURBO_HEADER_PILL_BORDER = HexColor(0xC8E1FC);

// ---------------------------------------------------------------------------
// Phase 20 Precision Aero-Tech Dial, Ceramic-Glass Core & Unified Strip Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F TURBO_HUD_HALO_CENTER = HexColor(0xE3F1FE, 0.55f);
inline D2D1_COLOR_F TURBO_HUD_HALO_EDGE = HexColor(0xE3F1FE, 0.0f);
inline D2D1_COLOR_F TURBO_SEG48_OFF_START = HexColor(0x2563EB);
inline D2D1_COLOR_F TURBO_SEG48_OFF_END = HexColor(0x06B6D4);
inline D2D1_COLOR_F TURBO_SEG48_ON_START = HexColor(0x0284C7);
inline D2D1_COLOR_F TURBO_SEG48_ON_END = HexColor(0x10B981);
inline D2D1_COLOR_F TURBO_SEG48_INACTIVE = HexColor(0xE1ECF8);
inline D2D1_COLOR_F TURBO_ORBIT_SWEEP_OFF = HexColor(0x3B96F5, 0.70f);
inline D2D1_COLOR_F TURBO_ORBIT_SWEEP_ON = HexColor(0x0EA5E9, 0.90f);
inline D2D1_COLOR_F TURBO_PILL_HIGH85_BG = HexColor(0xFEF3C7);
inline D2D1_COLOR_F TURBO_PILL_HIGH85_TEXT = HexColor(0xB45309);

inline D2D1_COLOR_F TURBO_BEZEL20_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F TURBO_BEZEL20_BOT = HexColor(0xD7E8FA);
inline D2D1_COLOR_F TURBO_BEZEL20_BORDER = HexColor(0xC3DCF7);
inline D2D1_COLOR_F TURBO_CERAMIC_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F TURBO_CERAMIC_BOT = HexColor(0xEDF5FF);
inline D2D1_COLOR_F TURBO_CERAMIC_HOVER_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F TURBO_CERAMIC_HOVER_BOT = HexColor(0xF4F9FF);
inline D2D1_COLOR_F TURBO_CERAMIC_BORDER = HexColor(0x93C5FD);
inline D2D1_COLOR_F TURBO_CERAMIC_BORDER_HOVER = HexColor(0x2563EB);
inline D2D1_COLOR_F TURBO_CERAMIC_BOLT = HexColor(0x1D64E6);
inline D2D1_COLOR_F TURBO_CERAMIC_SUBTEXT = HexColor(0x5C7490);
inline D2D1_COLOR_F TURBO_CERAMIC_MAINTEXT = HexColor(0x0F2440);
inline D2D1_COLOR_F TURBO_ACTIVE_CORE_CENTER = HexColor(0x38BDF8);
inline D2D1_COLOR_F TURBO_ACTIVE_CORE_EDGE = HexColor(0x1D64E6);

inline D2D1_COLOR_F TURBO_STRIP_BG = HexColor(0xF5F9FF);
inline D2D1_COLOR_F TURBO_STRIP_DIVIDER = HexColor(0xDCEAF9);
inline D2D1_COLOR_F TURBO_STRIP_VAL_RAM = HexColor(0x0F2138);
inline D2D1_COLOR_F TURBO_STRIP_VAL_PING = HexColor(0x0D9488);
inline D2D1_COLOR_F TURBO_STRIP_VAL_CORE = HexColor(0x1D64E6);
inline D2D1_COLOR_F TURBO_LED_OFF_DOT = HexColor(0x22C55E);
inline D2D1_COLOR_F TURBO_LED_OFF_TEXT = HexColor(0x4E6680);
inline D2D1_COLOR_F TURBO_LED_ON_DOT = HexColor(0x0EA5E9);
inline D2D1_COLOR_F TURBO_LED_ON_TEXT = HexColor(0x1565C0);

inline D2D1_COLOR_F TURBO_CARD20_BORDER = HexColor(0xE2EEFA);
inline D2D1_COLOR_F TURBO_CARD20_HOVER_BORDER = HexColor(0x93C5FD);
inline D2D1_COLOR_F TURBO_RAIL20_ON = HexColor(0x2563EB);

// ---------------------------------------------------------------------------
// Phase 22 Tactile Ice-Blue "Dọn RAM ngay" & Harmonized "Làm mới" Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F TURBO_PURGE_ICE_TOP = HexColor(0xEDF6FF);
inline D2D1_COLOR_F TURBO_PURGE_ICE_BOT = HexColor(0xDFEEFE);
inline D2D1_COLOR_F TURBO_PURGE_ICE_BORDER = HexColor(0xB8D7FA);
inline D2D1_COLOR_F TURBO_PURGE_ICE_SHEEN = HexColor(0xFFFFFF, 0.75f);
inline D2D1_COLOR_F TURBO_PURGE_ICE_TEXT = HexColor(0x1659B8);
inline D2D1_COLOR_F TURBO_PURGE_ICE_ICON = HexColor(0x1D64E6);
inline D2D1_COLOR_F TURBO_PURGE_ICE_HOVER_TOP = HexColor(0xE1F0FF);
inline D2D1_COLOR_F TURBO_PURGE_ICE_HOVER_BOT = HexColor(0xD1E7FE);
inline D2D1_COLOR_F TURBO_PURGE_ICE_HOVER_BORDER = HexColor(0x7BB8F8);
inline D2D1_COLOR_F TURBO_PURGE_ICE_HOVER_TEXT = HexColor(0x0F4696);
inline D2D1_COLOR_F TURBO_PURGE_ICE_PRESSED_BG = HexColor(0xCFE5FD);
inline D2D1_COLOR_F TURBO_PURGE_ICE_PRESSED_BORDER = HexColor(0x4F9CF5);
inline D2D1_COLOR_F TURBO_REFRESH_TEXT = HexColor(0x233B56);

// ---------------------------------------------------------------------------
// Phase 24 Brand Logo, 3-Tier Risk Badges, DNS Ping, VSS & Settings Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F BRAND_LOGO_START = HexColor(0x2563EB);
inline D2D1_COLOR_F BRAND_LOGO_END = HexColor(0x06B6D4);

inline D2D1_COLOR_F RISK_SAFE_BG = HexColor(0xE6F8EE);
inline D2D1_COLOR_F RISK_SAFE_TEXT = HexColor(0x15803D);
inline D2D1_COLOR_F RISK_WARN_BG = HexColor(0xFEF5E6);
inline D2D1_COLOR_F RISK_WARN_TEXT = HexColor(0xB45309);
inline D2D1_COLOR_F RISK_DANGER_BG = HexColor(0xFEF2F2);
inline D2D1_COLOR_F RISK_DANGER_TEXT = HexColor(0xDC2626);
inline D2D1_COLOR_F RISK_DANGER_BORDER = HexColor(0xFECACA);

inline D2D1_COLOR_F DNS_PING_FAST_BG = HexColor(0xE6F8EE);
inline D2D1_COLOR_F DNS_PING_FAST_TEXT = HexColor(0x15803D);
inline D2D1_COLOR_F DNS_PING_MED_BG = HexColor(0xFEF5E6);
inline D2D1_COLOR_F DNS_PING_MED_TEXT = HexColor(0xB45309);
inline D2D1_COLOR_F DNS_PING_SLOW_BG = HexColor(0xFEF2F2);
inline D2D1_COLOR_F DNS_PING_SLOW_TEXT = HexColor(0xDC2626);

inline D2D1_COLOR_F VSS_BADGE_BG = HexColor(0xFFF3E0);
inline D2D1_COLOR_F VSS_BADGE_BORDER = HexColor(0xFDE0B6);
inline D2D1_COLOR_F VSS_BADGE_TEXT = HexColor(0xC26D0A);

inline D2D1_COLOR_F CHECKBOX_CHECKED_BG = HexColor(0x2563EB);
inline D2D1_COLOR_F CHECKBOX_BORDER = HexColor(0xB8D4F4);
inline D2D1_COLOR_F TABLE_HEADER_BG = HexColor(0xF3F8FF);

// ---------------------------------------------------------------------------
// Phase 25 Home Live Graph, 5-Segment Disk, Display Preview & Partition Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F HOME_GRAPH_LINE = HexColor(0x2563EB);
inline D2D1_COLOR_F HOME_GRAPH_FILL_TOP = HexColor(0x3B82F6, 0.18f);
inline D2D1_COLOR_F HOME_GRAPH_FILL_BOT = HexColor(0x3B82F6, 0.0f);
inline D2D1_COLOR_F HOME_GRAPH_GRID = HexColor(0xE3EEF9);

inline D2D1_COLOR_F DISK_SEG_SYSTEM = HexColor(0x2563EB);
inline D2D1_COLOR_F DISK_SEG_APPS = HexColor(0x06B6D4);
inline D2D1_COLOR_F DISK_SEG_USER = HexColor(0x8B5CF6);
inline D2D1_COLOR_F DISK_SEG_JUNK = HexColor(0xF59E0B);
inline D2D1_COLOR_F DISK_SEG_FREE = HexColor(0xE2ECF7);

inline D2D1_COLOR_F DISP_PREVIEW_BG = HexColor(0xEEF5FC);
inline D2D1_COLOR_F DISP_PREVIEW_CHECKER = HexColor(0xE2EEFA);
inline D2D1_COLOR_F DISP_PREVIEW_BEZEL = HexColor(0x1E334D);
inline D2D1_COLOR_F DISP_PREVIEW_FRAME_BG = HexColor(0xDBEAFE);
inline D2D1_COLOR_F DISP_PREVIEW_FRAME_BORDER = HexColor(0x2563EB);
inline D2D1_COLOR_F DISP_SLIDER_TRACK = HexColor(0xDCE8F6);
inline D2D1_COLOR_F DISP_SLIDER_FILL = HexColor(0x2563EB);

inline D2D1_COLOR_F PART_OS_BG = HexColor(0xE6F2FF);
inline D2D1_COLOR_F PART_OS_BORDER = HexColor(0x3B82F6);
inline D2D1_COLOR_F PART_OS_FILL = HexColor(0x2563EB);
inline D2D1_COLOR_F PART_DATA_BG = HexColor(0xE8F8F6);
inline D2D1_COLOR_F PART_DATA_BORDER = HexColor(0x0EA5E9);
inline D2D1_COLOR_F PART_DATA_FILL = HexColor(0x06B6D4);
inline D2D1_COLOR_F PART_EFI_BG = HexColor(0xF3F6FA);
inline D2D1_COLOR_F PART_EFI_BORDER = HexColor(0xCBD5E1);
inline D2D1_COLOR_F PART_EFI_FILL = HexColor(0x94A3B8);
inline D2D1_COLOR_F PART_UNALLOC_BG = HexColor(0xF8FAFC);
inline D2D1_COLOR_F PART_UNALLOC_BORDER = HexColor(0x94A3B8);
inline D2D1_COLOR_F PART_PENDING_BG = HexColor(0xE6F8EE);
inline D2D1_COLOR_F PART_PENDING_BORDER = HexColor(0x10B981);

// ---------------------------------------------------------------------------
// Phase 26 DNS Brand Icon Tokens (10 Providers) & Settings / Log / Modal Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F DNS_CF_BG = HexColor(0xFFF4EB);
inline D2D1_COLOR_F DNS_CF_ORANGE = HexColor(0xF38020);
inline D2D1_COLOR_F DNS_CF_LIGHT = HexColor(0xFAAE40);

inline D2D1_COLOR_F DNS_GG_BG = HexColor(0xF4F8FF);
inline D2D1_COLOR_F DNS_GG_BLUE = HexColor(0x4285F4);
inline D2D1_COLOR_F DNS_GG_RED = HexColor(0xEA4335);
inline D2D1_COLOR_F DNS_GG_YELLOW = HexColor(0xFBBC05);
inline D2D1_COLOR_F DNS_GG_GREEN = HexColor(0x34A853);

inline D2D1_COLOR_F DNS_Q9_BG = HexColor(0xFDF2F8);
inline D2D1_COLOR_F DNS_Q9_ROSE = HexColor(0xE11D48);
inline D2D1_COLOR_F DNS_Q9_DARK = HexColor(0x1E293B);

inline D2D1_COLOR_F DNS_OD_BG = HexColor(0xEEF8FF);
inline D2D1_COLOR_F DNS_OD_CYAN = HexColor(0x049FD9);
inline D2D1_COLOR_F DNS_OD_BLUE = HexColor(0x1D4ED8);

inline D2D1_COLOR_F DNS_AG_BG = HexColor(0xECFDF5);
inline D2D1_COLOR_F DNS_AG_LIGHT = HexColor(0x10B981);
inline D2D1_COLOR_F DNS_AG_DARK = HexColor(0x059669);

inline D2D1_COLOR_F DNS_CD_BG = HexColor(0xF1F5F9);
inline D2D1_COLOR_F DNS_CD_DARK = HexColor(0x0F172A);
inline D2D1_COLOR_F DNS_CD_CYAN = HexColor(0x0EA5E9);

inline D2D1_COLOR_F DNS_CB_BG = HexColor(0xFFF7ED);
inline D2D1_COLOR_F DNS_CB_ORANGE = HexColor(0xEA580C);
inline D2D1_COLOR_F DNS_CB_DARK = HexColor(0x1E293B);

inline D2D1_COLOR_F DNS_VT_BG = HexColor(0xFEF2F2);
inline D2D1_COLOR_F DNS_VT_RED = HexColor(0xEE0033);

inline D2D1_COLOR_F DNS_VNPT_BG = HexColor(0xEFF6FF);
inline D2D1_COLOR_F DNS_VNPT_BLUE = HexColor(0x0066B3);
inline D2D1_COLOR_F DNS_VNPT_SKY = HexColor(0x38BDF8);

inline D2D1_COLOR_F DNS_FPT_BG = HexColor(0xFFF7ED);
inline D2D1_COLOR_F DNS_FPT_BLUE = HexColor(0x2563EB);
inline D2D1_COLOR_F DNS_FPT_ORANGE = HexColor(0xF97316);
inline D2D1_COLOR_F DNS_FPT_GREEN = HexColor(0x16A34A);

inline D2D1_COLOR_F MODAL_SCRIM_LIGHT = HexColor(0x0F172A, 0.35f);
inline D2D1_COLOR_F PRIMARY_BTN_END_CYAN = HexColor(0x0EA5E9);
inline D2D1_COLOR_F LOG_BG = HexColor(0xF7FAFE);
inline D2D1_COLOR_F LOG_BORDER = HexColor(0xD8E8FA);
inline D2D1_COLOR_F LOG_TEXT = HexColor(0x243B55);
inline D2D1_COLOR_F LOG_ERR_TEXT = HexColor(0xB91C1C);
inline D2D1_COLOR_F LOG_OK_TEXT = HexColor(0x15803D);

// ---------------------------------------------------------------------------
// Phase 27 VOLT Aero-Tech, Overdrive Reactor, Custom DNS & Subsystems Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F DISCORD_BLURPLE = HexColor(0x5865F2);
inline D2D1_COLOR_F DISCORD_BLURPLE_HOVER = HexColor(0x4752C4);

inline D2D1_COLOR_F TECH_BRACKET_IDLE = HexColor(0xC4DDF7);
inline D2D1_COLOR_F TECH_BRACKET_ACTIVE = HexColor(0x38BDF8);
inline D2D1_COLOR_F BLUEPRINT_DOT = HexColor(0xD8E7F7);
inline D2D1_COLOR_F VERTICAL_BAR_ACTIVE = HexColor(0x2563EB);
inline D2D1_COLOR_F MODULE_NUM_TEXT = HexColor(0x6482A3);

inline D2D1_COLOR_F OD_RING_START = HexColor(0x2563EB);
inline D2D1_COLOR_F OD_RING_END = HexColor(0x06B6D4);
inline D2D1_COLOR_F OD_RING_ON_START = HexColor(0x0284C7);
inline D2D1_COLOR_F OD_RING_ON_END = HexColor(0x10B981);
inline D2D1_COLOR_F OD_BEZEL_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F OD_BEZEL_BOT = HexColor(0xD6E7FA);
inline D2D1_COLOR_F OD_CORE_IDLE_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F OD_CORE_IDLE_BOT = HexColor(0xEBF4FF);
inline D2D1_COLOR_F OD_CORE_IDLE_BORDER = HexColor(0x60A5FA);
inline D2D1_COLOR_F OD_CORE_ON_TOP = HexColor(0x0EA5E9);
inline D2D1_COLOR_F OD_CORE_ON_BOT = HexColor(0x1D4ED8);
inline D2D1_COLOR_F OD_CORE_ON_BORDER = HexColor(0x7DD3FC);
inline D2D1_COLOR_F OD_CORE_STOP_TOP = HexColor(0xFB7185);
inline D2D1_COLOR_F OD_CORE_STOP_BOT = HexColor(0xE11D48);
inline D2D1_COLOR_F OD_TURBINE_IDLE = HexColor(0x1D4ED8);

inline D2D1_COLOR_F DNS_CUSTOM_BG = HexColor(0xECFEFF);
inline D2D1_COLOR_F DNS_CUSTOM_TEAL = HexColor(0x0891B2);
inline D2D1_COLOR_F DNS_CUSTOM_LIGHT = HexColor(0x06B6D4);
inline D2D1_COLOR_F CLEAN_FREED_BLUE = HexColor(0x1D4ED8);
inline D2D1_COLOR_F CLEAN_GAIN_GREEN = HexColor(0x15803D);
inline D2D1_COLOR_F CLEAN_BAR_USED = HexColor(0xCBD5E1);
inline D2D1_COLOR_F CLEAN_BAR_FREE = HexColor(0x10B981);
inline D2D1_COLOR_F DANGER_SOFT_BORDER = HexColor(0xFECACA);
inline D2D1_COLOR_F DANGER_TEXT = HexColor(0xDC2626);
inline D2D1_COLOR_F DANGER_SOFT_BG = HexColor(0xFEF2F2);
inline D2D1_COLOR_F POWER_SEL_BG = HexColor(0xEEF6FF);

// ---------------------------------------------------------------------------
// Phase 28 Emulator Boot-Protection & Root Status Badge Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F EMU_BOOT_LOCK_BG = HexColor(0xE8F8F0);
inline D2D1_COLOR_F EMU_BOOT_LOCK_BORDER = HexColor(0xBBF7D0);
inline D2D1_COLOR_F EMU_BOOT_LOCK_TEXT = HexColor(0x15803D);
inline D2D1_COLOR_F EMU_ROOT_BADGE_BG = HexColor(0xFEF3C7);
inline D2D1_COLOR_F EMU_ROOT_BADGE_TEXT = HexColor(0xB45309);

// ---------------------------------------------------------------------------
// Phase 29 Overdrive Precision Machined Core Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F OD29_HALO_CENTER = HexColor(0xE2F0FE, 0.48f);
inline D2D1_COLOR_F OD29_HALO_EDGE = HexColor(0xE2F0FE, 0.0f);
inline D2D1_COLOR_F OD29_CAL_RING = HexColor(0xDCEAF8);
inline D2D1_COLOR_F OD29_ORBIT_TRACK = HexColor(0xE3EEF9);
inline D2D1_COLOR_F OD29_ORBIT_ARC_OFF = HexColor(0x3B82F6, 0.78f);
inline D2D1_COLOR_F OD29_ORBIT_ARC_ON = HexColor(0x0EA5E9, 0.95f);
inline D2D1_COLOR_F OD29_RAM_TRACK = HexColor(0xE6EFF9);
inline D2D1_COLOR_F OD29_RAM_ARC_OFF_START = HexColor(0x2563EB);
inline D2D1_COLOR_F OD29_RAM_ARC_OFF_END = HexColor(0x06B6D4);
inline D2D1_COLOR_F OD29_RAM_ARC_ON_START = HexColor(0x0284C7);
inline D2D1_COLOR_F OD29_RAM_ARC_ON_END = HexColor(0x10B981);
inline D2D1_COLOR_F OD29_RAM_LABEL = HexColor(0x526A85);
inline D2D1_COLOR_F OD29_RAM_LABEL_HIGH = HexColor(0xB45309);
inline D2D1_COLOR_F OD29_BEZEL_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F OD29_BEZEL_BOT = HexColor(0xDAE9FA);
inline D2D1_COLOR_F OD29_BEZEL_BORDER = HexColor(0xC4DCF6);
inline D2D1_COLOR_F OD29_CORE_READY_TOP = HexColor(0x2B7BF0);
inline D2D1_COLOR_F OD29_CORE_READY_BOT = HexColor(0x1A56DB);
inline D2D1_COLOR_F OD29_CORE_READY_HOVER_TOP = HexColor(0x3586F7);
inline D2D1_COLOR_F OD29_CORE_READY_HOVER_BOT = HexColor(0x2062E8);
inline D2D1_COLOR_F OD29_CORE_INNER_RIM_OFF = HexColor(0xFFFFFF, 0.26f);
inline D2D1_COLOR_F OD29_CORE_SUBTEXT = HexColor(0xFFFFFF, 0.82f);
inline D2D1_COLOR_F OD29_CORE_ON_TOP = HexColor(0x0EA5E9);
inline D2D1_COLOR_F OD29_CORE_ON_BOT = HexColor(0x0F766E);
inline D2D1_COLOR_F OD29_CORE_INNER_RIM_ON = HexColor(0xA7F3D0, 0.45f);
inline D2D1_COLOR_F OD29_CORE_STOP_TOP = HexColor(0xE11D48);
inline D2D1_COLOR_F OD29_CORE_STOP_BOT = HexColor(0xBE123C);
inline D2D1_COLOR_F OD29_TELEM_BG = HexColor(0xF7FAFE);
inline D2D1_COLOR_F OD29_TELEM_BORDER = HexColor(0xE1ECF8);
inline D2D1_COLOR_F OD29_WARN_PILL_BG = HexColor(0xFEF3C7);
inline D2D1_COLOR_F OD29_WARN_PILL_TEXT = HexColor(0xB45309);

// ---------------------------------------------------------------------------
// Phase 29 Minimalist Precision Toast Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F TOAST29_BG = HexColor(0xFFFFFF, 0.97f);
inline D2D1_COLOR_F TOAST29_BORDER = HexColor(0xD3E2F2);
inline D2D1_COLOR_F TOAST29_SHADOW_1 = HexColor(0x0F172A, 0.06f);
inline D2D1_COLOR_F TOAST29_SHADOW_2 = HexColor(0x0F172A, 0.03f);
inline D2D1_COLOR_F TOAST29_OK = HexColor(0x15803D);
inline D2D1_COLOR_F TOAST29_INFO = HexColor(0x2563EB);
inline D2D1_COLOR_F TOAST29_WARN = HexColor(0xB45309);
inline D2D1_COLOR_F TOAST29_ERROR = HexColor(0xDC2626);
inline D2D1_COLOR_F TOAST29_TITLE = HexColor(0x0F172A);
inline D2D1_COLOR_F TOAST29_SUBTITLE = HexColor(0x64748B);
inline D2D1_COLOR_F TOAST29_PROGRESS_TRACK = HexColor(0xCBD5E1, 0.75f);
inline D2D1_COLOR_F TOAST29_PROGRESS_ACCENT = HexColor(0x93C5FD, 0.65f);

// ---------------------------------------------------------------------------
// Phase 31 Obsidian-Chrome Reactor Core & 2x2 LED Telemetry Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F OD31_HALO_OFF_CENTER = HexColor(0xCBE4FD, 0.42f);
inline D2D1_COLOR_F OD31_HALO_OFF_EDGE = HexColor(0xCBE4FD, 0.0f);
inline D2D1_COLOR_F OD31_HALO_ON_CENTER = HexColor(0xA5F3FC, 0.55f);
inline D2D1_COLOR_F OD31_HALO_ON_EDGE = HexColor(0xA5F3FC, 0.0f);
inline D2D1_COLOR_F OD31_AXIS_RING = HexColor(0xDCE8F6);
inline D2D1_COLOR_F OD31_SIGHT_TICK = HexColor(0x8FB7E4);

inline D2D1_COLOR_F OD31_TICK_MAJOR_OFF = HexColor(0x6482A3);
inline D2D1_COLOR_F OD31_TICK_MAJOR_ON = HexColor(0x0284C7);
inline D2D1_COLOR_F OD31_TICK_MINOR = HexColor(0xC4D7EC);

inline D2D1_COLOR_F OD31_RAM_GROOVE = HexColor(0xE2ECF7);
inline D2D1_COLOR_F OD31_RAM_GROOVE_RIM = HexColor(0xD0E0F2);
inline D2D1_COLOR_F OD31_RAM_OFF_S0 = HexColor(0x1D4ED8);
inline D2D1_COLOR_F OD31_RAM_OFF_S1 = HexColor(0x0EA5E9);
inline D2D1_COLOR_F OD31_RAM_OFF_S2 = HexColor(0x22D3EE);
inline D2D1_COLOR_F OD31_RAM_ON_S0 = HexColor(0x0284C7);
inline D2D1_COLOR_F OD31_RAM_ON_S1 = HexColor(0x06B6D4);
inline D2D1_COLOR_F OD31_RAM_ON_S2 = HexColor(0x10B981);
inline D2D1_COLOR_F OD31_RAM_TIP_HALO_OFF = HexColor(0x22D3EE, 0.30f);
inline D2D1_COLOR_F OD31_RAM_TIP_HALO_ON = HexColor(0x10B981, 0.30f);
inline D2D1_COLOR_F OD31_RAM_TIP_RING = HexColor(0x0284C7);
inline D2D1_COLOR_F OD31_RAM_PILL_BG = HexColor(0x0F172A);
inline D2D1_COLOR_F OD31_RAM_PILL_TEXT = HexColor(0xE2F1FF);
inline D2D1_COLOR_F OD31_RAM_PILL_WARN_BD = HexColor(0xF59E0B);

inline D2D1_COLOR_F OD31_ORBIT_OUT_OFF = HexColor(0x2563EB, 0.85f);
inline D2D1_COLOR_F OD31_ORBIT_OUT_ON = HexColor(0x06B6D4, 0.92f);
inline D2D1_COLOR_F OD31_ORBIT_IN_ARC = HexColor(0x38BDF8, 0.75f);
inline D2D1_COLOR_F OD31_ORBIT_IN_DOT = HexColor(0x38BDF8, 0.95f);

inline D2D1_COLOR_F OD31_BEZEL_S0 = HexColor(0xFFFFFF);
inline D2D1_COLOR_F OD31_BEZEL_S1 = HexColor(0xC7DAEE);
inline D2D1_COLOR_F OD31_BEZEL_S2 = HexColor(0xEBF4FE);
inline D2D1_COLOR_F OD31_BEZEL_BORDER = HexColor(0xAFC9E6);

inline D2D1_COLOR_F OD31_PLASMA_OFF_S0 = HexColor(0x2563EB);
inline D2D1_COLOR_F OD31_PLASMA_OFF_S1 = HexColor(0x38BDF8);
inline D2D1_COLOR_F OD31_PLASMA_HOV_S0 = HexColor(0x3B82F6);
inline D2D1_COLOR_F OD31_PLASMA_HOV_S1 = HexColor(0x67E8F9);
inline D2D1_COLOR_F OD31_PLASMA_ON_S0 = HexColor(0x06B6D4);
inline D2D1_COLOR_F OD31_PLASMA_ON_S1 = HexColor(0x10B981);
inline D2D1_COLOR_F OD31_PLASMA_ON_HALO = HexColor(0x10B981, 0.22f);
inline D2D1_COLOR_F OD31_PLASMA_STOP = HexColor(0xF43F5E);

inline D2D1_COLOR_F OD31_CORE_OFF_C0 = HexColor(0x1B2B46);
inline D2D1_COLOR_F OD31_CORE_OFF_C1 = HexColor(0x0E1729);
inline D2D1_COLOR_F OD31_CORE_OFF_C2 = HexColor(0x070C17);
inline D2D1_COLOR_F OD31_CORE_HOV_C0 = HexColor(0x213557);
inline D2D1_COLOR_F OD31_CORE_HOV_C1 = HexColor(0x14223B);
inline D2D1_COLOR_F OD31_CORE_HOV_C2 = HexColor(0x0D1628);
inline D2D1_COLOR_F OD31_CORE_ON_C0 = HexColor(0x0D324D);
inline D2D1_COLOR_F OD31_CORE_ON_C1 = HexColor(0x0A2439);
inline D2D1_COLOR_F OD31_CORE_ON_C2 = HexColor(0x071929);
inline D2D1_COLOR_F OD31_CORE_STOP_C0 = HexColor(0x3B0D18);
inline D2D1_COLOR_F OD31_CORE_STOP_C1 = HexColor(0x2B0912);
inline D2D1_COLOR_F OD31_CORE_STOP_C2 = HexColor(0x1F070D);
inline D2D1_COLOR_F OD31_CORE_HUD_SOLID = HexColor(0x38BDF8, 0.12f);
inline D2D1_COLOR_F OD31_CORE_HUD_DASH = HexColor(0x7DD3FC, 0.10f);
inline D2D1_COLOR_F OD31_CORE_HEX_OFF = HexColor(0x38BDF8);
inline D2D1_COLOR_F OD31_CORE_HEX_ON = HexColor(0x34D399);
inline D2D1_COLOR_F OD31_CORE_POWER_STOP = HexColor(0xFDA4AF);
inline D2D1_COLOR_F OD31_CORE_SUB_OFF = HexColor(0x94A3B8);
inline D2D1_COLOR_F OD31_CORE_SUB_ON = HexColor(0x7DD3FC);
inline D2D1_COLOR_F OD31_CORE_MAIN_WHITE = HexColor(0xFFFFFF);

inline D2D1_COLOR_F OD31_TELEM_BG = HexColor(0xF6FAFF);
inline D2D1_COLOR_F OD31_TELEM_BORDER = HexColor(0xD8E7F8);
inline D2D1_COLOR_F OD31_LED_RAM = HexColor(0x2563EB);
inline D2D1_COLOR_F OD31_LED_PING = HexColor(0x0D9488);
inline D2D1_COLOR_F OD31_LED_CPU = HexColor(0x0284C7);
inline D2D1_COLOR_F OD31_LED_PROC = HexColor(0x475569);

// ---------------------------------------------------------------------------
// Phase 31 Ultra-Minimal Toast Tokens (42px / 18px Padding, No Bar/Progress)
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F TOAST31_BG = HexColor(0xFFFFFF, 0.98f);
inline D2D1_COLOR_F TOAST31_BORDER = HexColor(0xD2E1F0);
inline D2D1_COLOR_F TOAST31_SHADOW_1 = HexColor(0x0F172A, 0.06f);
inline D2D1_COLOR_F TOAST31_SHADOW_2 = HexColor(0x0F172A, 0.025f);
inline D2D1_COLOR_F TOAST31_OK = HexColor(0x16A34A);
inline D2D1_COLOR_F TOAST31_INFO = HexColor(0x2563EB);
inline D2D1_COLOR_F TOAST31_WARN = HexColor(0xD97706);
inline D2D1_COLOR_F TOAST31_ERROR = HexColor(0xDC2626);
inline D2D1_COLOR_F TOAST31_TITLE = HexColor(0x0F172A);
inline D2D1_COLOR_F TOAST31_SUBTITLE = HexColor(0x64748B);

// ---------------------------------------------------------------------------
// Phase 32 HYPERCORE 3-Tier Engine UI Tokens (Obsidian Banner + Light Tiers)
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F HC32_BANNER_START = HexColor(0x0F1B2E);
inline D2D1_COLOR_F HC32_BANNER_END = HexColor(0x162844);
inline D2D1_COLOR_F HC32_BANNER_BORDER = HexColor(0x2563EB, 0.45f);
inline D2D1_COLOR_F HC32_BANNER_BORDER_ON = HexColor(0x10B981, 0.55f);
inline D2D1_COLOR_F HC32_CORNER_CYAN = HexColor(0x38BDF8, 0.85f);
inline D2D1_COLOR_F HC32_BADGE_BG = HexColor(0x172A46);
inline D2D1_COLOR_F HC32_BADGE_GLOW_OFF = HexColor(0x38BDF8);
inline D2D1_COLOR_F HC32_BADGE_GLOW_ON = HexColor(0x34D399);
inline D2D1_COLOR_F HC32_BANNER_SUB = HexColor(0x94A3B8);
inline D2D1_COLOR_F HC32_PILL_OFF_BG = HexColor(0x1E293B);
inline D2D1_COLOR_F HC32_PILL_OFF_TEXT = HexColor(0x94A3B8);
inline D2D1_COLOR_F HC32_PILL_ON_BG = HexColor(0x064E3B);
inline D2D1_COLOR_F HC32_PILL_ON_BORDER = HexColor(0x10B981, 0.65f);
inline D2D1_COLOR_F HC32_PILL_ON_TEXT = HexColor(0x6EE7B7);
inline D2D1_COLOR_F HC32_BTN_ON_BG = HexColor(0x0B1E2D);
inline D2D1_COLOR_F HC32_BTN_ON_BORDER = HexColor(0x10B981);
inline D2D1_COLOR_F HC32_BTN_STOP_BG = HexColor(0x3F0D1A);
inline D2D1_COLOR_F HC32_BTN_STOP_BORDER = HexColor(0xE11D48);
inline D2D1_COLOR_F HC32_TIER1_ACCENT = HexColor(0x2563EB);
inline D2D1_COLOR_F HC32_TIER2_ACCENT = HexColor(0x0284C7);
inline D2D1_COLOR_F HC32_TIER3_START = HexColor(0x4F46E5);
inline D2D1_COLOR_F HC32_TIER3_END = HexColor(0x0EA5E9);
inline D2D1_COLOR_F HC32_TIER_SEL_BG = HexColor(0xF5FAFF);
inline D2D1_COLOR_F HC32_TIER_BAR_TRACK = HexColor(0xE2ECF7);
inline D2D1_COLOR_F HC32_MON_ACTIVE_BG = HexColor(0xE8F8F0);
inline D2D1_COLOR_F HC32_MON_ACTIVE_TEXT = HexColor(0x15803D);
inline D2D1_COLOR_F HC32_MON_IDLE_BG = HexColor(0xF1F5F9);
inline D2D1_COLOR_F HC32_MON_IDLE_TEXT = HexColor(0x64748B);
inline D2D1_COLOR_F HC32_SIDEBAR_ACTIVE_DOT = HexColor(0x10B981);

// ---------------------------------------------------------------------------
// Phase 32 SpeedTest VOLT Hyper-Tachometer & Star Rating Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F ST32_DIAL_BG_CENTER = HexColor(0x14243E);
inline D2D1_COLOR_F ST32_DIAL_BG_EDGE = HexColor(0x0B1424);
inline D2D1_COLOR_F ST32_BEZEL_S0 = HexColor(0xFFFFFF);
inline D2D1_COLOR_F ST32_BEZEL_S1 = HexColor(0xC8DCF2);
inline D2D1_COLOR_F ST32_DIAL_TICK_MINOR = HexColor(0x475E7A);
inline D2D1_COLOR_F ST32_DIAL_TICK_MAJOR = HexColor(0x94B8DC);
inline D2D1_COLOR_F ST32_DIAL_LABEL = HexColor(0x9FB7D0);
inline D2D1_COLOR_F ST32_DIAL_TRACK = HexColor(0x1E324F);
inline D2D1_COLOR_F ST32_ARC_S0 = HexColor(0x2563EB);
inline D2D1_COLOR_F ST32_ARC_S1 = HexColor(0x06B6D4);
inline D2D1_COLOR_F ST32_ARC_S2 = HexColor(0x10B981);
inline D2D1_COLOR_F ST32_NEEDLE_GLOW = HexColor(0x38BDF8);
inline D2D1_COLOR_F ST32_NEEDLE_CORE = HexColor(0xFFFFFF);
inline D2D1_COLOR_F ST32_PROG_TRACK = HexColor(0xE2EDF8);
inline D2D1_COLOR_F ST32_PROG_SHIMMER = HexColor(0xFFFFFF, 0.55f);
inline D2D1_COLOR_F ST32_METRIC_BG = HexColor(0xF7FAFE);
inline D2D1_COLOR_F ST32_METRIC_BORDER = HexColor(0xDFECF9);
inline D2D1_COLOR_F ST32_METRIC_DL = HexColor(0x1D4ED8);
inline D2D1_COLOR_F ST32_METRIC_UL = HexColor(0x0D9488);
inline D2D1_COLOR_F ST32_METRIC_PING = HexColor(0x0284C7);
inline D2D1_COLOR_F ST32_METRIC_DNS = HexColor(0x4F46E5);
inline D2D1_COLOR_F ST32_STAR_FILLED = HexColor(0xF59E0B);
inline D2D1_COLOR_F ST32_STAR_EMPTY = HexColor(0xCBD5E1);

// ---------------------------------------------------------------------------
// Phase 32 Settings Redesign (Obsidian Segmented Control & Crisp BẬT/TẮT Cards)
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F SET32_SEG_WRAP_BG = HexColor(0xEAF2FC);
inline D2D1_COLOR_F SET32_SEG_ACTIVE_BG = HexColor(0x0F1B2E);
inline D2D1_COLOR_F SET32_SEG_ACTIVE_TEXT = HexColor(0xFFFFFF);
inline D2D1_COLOR_F SET32_CARD_OFF_BG = HexColor(0xF8FBFF);
inline D2D1_COLOR_F SET32_CARD_ON_BG = HexColor(0xFFFFFF);
inline D2D1_COLOR_F SET32_CARD_ON_BORDER = HexColor(0xB8D7FA);
inline D2D1_COLOR_F SET32_BADGE_ON_BG = HexColor(0x2563EB);
inline D2D1_COLOR_F SET32_BADGE_ON_TEXT = HexColor(0xFFFFFF);
inline D2D1_COLOR_F SET32_BADGE_OFF_BG = HexColor(0xEBF1F8);
inline D2D1_COLOR_F SET32_BADGE_OFF_BORDER = HexColor(0xD1DFEE);
inline D2D1_COLOR_F SET32_BADGE_OFF_TEXT = HexColor(0x64748B);
inline D2D1_COLOR_F SET32_KEYCAP_BG = HexColor(0x0F1B2E);
inline D2D1_COLOR_F SET32_KEYCAP_TEXT = HexColor(0xFFFFFF);

// ---------------------------------------------------------------------------
// Phase 34 VOLT Engine Brand Identity & Taskbar Logo Fallback Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F BRAND34_TITLE_PRIMARY = HexColor(0x0F172A);
inline D2D1_COLOR_F BRAND34_TITLE_ACCENT = HexColor(0x2563EB);
inline D2D1_COLOR_F BRAND34_FALLBACK_TOP = HexColor(0x0F172A);
inline D2D1_COLOR_F BRAND34_FALLBACK_BOT = HexColor(0x1E293B);
inline D2D1_COLOR_F BRAND34_FALLBACK_BORDER = HexColor(0x334155);
inline D2D1_COLOR_F BRAND34_FALLBACK_TEXT = HexColor(0xFFFFFF);

// ---------------------------------------------------------------------------
// Phase 36 Splash, Auth, Legal Modal, Hardware Lock & VSS Tokens
// ---------------------------------------------------------------------------
// SplashView
inline D2D1_COLOR_F SPLASH36_BG_TOP = HexColor(0xF3F8FF);
inline D2D1_COLOR_F SPLASH36_BG_BOT = HexColor(0xE6F1FE);
inline D2D1_COLOR_F SPLASH36_DOT_GRID = HexColor(0xD2E3F6, 0.45f);
inline D2D1_COLOR_F SPLASH36_HALO = HexColor(0xCBE4FD, 0.46f);
inline D2D1_COLOR_F SPLASH36_CNC_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F SPLASH36_CNC_BOT = HexColor(0xC8DCF2);
inline D2D1_COLOR_F SPLASH36_CNC_BORDER = HexColor(0xBFD5EE);
inline D2D1_COLOR_F SPLASH36_CORE_BG = HexColor(0x0F1B2E);
inline D2D1_COLOR_F SPLASH36_ARC1 = HexColor(0x2563EB);
inline D2D1_COLOR_F SPLASH36_ARC2 = HexColor(0x06B6D4);
inline D2D1_COLOR_F SPLASH36_TRACK = HexColor(0xDCE8F6);
inline D2D1_COLOR_F SPLASH36_PROG_END = HexColor(0x10B981);
inline D2D1_COLOR_F SPLASH36_PILL_PENDING = HexColor(0x94A3B8);
inline D2D1_COLOR_F SPLASH36_PILL_WARN = HexColor(0xD97706);
inline D2D1_COLOR_F SPLASH41_PILL_INSTALLING = HexColor(0x6366F1);
inline D2D1_COLOR_F SPLASH41_PILL_INSTALLING_BORDER = HexColor(0xC7D2FE);

// AuthView
inline D2D1_COLOR_F AUTH36_LEFT_TOP = HexColor(0x0B1526);
inline D2D1_COLOR_F AUTH36_LEFT_BOT = HexColor(0x132542);
inline D2D1_COLOR_F AUTH36_LEFT_DOT = HexColor(0x38BDF8, 0.07f);
inline D2D1_COLOR_F AUTH36_LEFT_BRACKET = HexColor(0x38BDF8, 0.35f);
inline D2D1_COLOR_F AUTH36_LEFT_HALO = HexColor(0x0EA5E9, 0.16f);
inline D2D1_COLOR_F AUTH36_LEFT_CARD_BG = HexColor(0x162A48, 0.78f);
inline D2D1_COLOR_F AUTH36_LEFT_CARD_BORDER = HexColor(0x23416B);
inline D2D1_COLOR_F AUTH36_RIGHT_TOP = HexColor(0xF5F9FF);
inline D2D1_COLOR_F AUTH36_RIGHT_BOT = HexColor(0xECF4FE);
inline D2D1_COLOR_F AUTH36_FORM_SHADOW = HexColor(0x0F172A, 0.06f);
inline D2D1_COLOR_F AUTH36_SEG_BG = HexColor(0xEEF4FC);
inline D2D1_COLOR_F AUTH36_DISCORD_BG = HexColor(0x5865F2);
inline D2D1_COLOR_F AUTH36_DISCORD_HOVER = HexColor(0x4752C4);
inline D2D1_COLOR_F AUTH36_GOOGLE_BLUE = HexColor(0x4285F4);
inline D2D1_COLOR_F AUTH36_GOOGLE_GREEN = HexColor(0x34A853);
inline D2D1_COLOR_F AUTH36_GOOGLE_YELLOW = HexColor(0xFBBC05);
inline D2D1_COLOR_F AUTH36_GOOGLE_RED = HexColor(0xEA4335);
inline D2D1_COLOR_F AUTH36_INPUT_BG = HexColor(0xF8FBFF);
inline D2D1_COLOR_F AUTH36_INPUT_BORDER = HexColor(0xCBD5E1);
inline D2D1_COLOR_F AUTH36_INPUT_FOCUS = HexColor(0x2563EB);
inline D2D1_COLOR_F AUTH36_STRENGTH_WEAK = HexColor(0xDC2626);
inline D2D1_COLOR_F AUTH36_STRENGTH_MED = HexColor(0xF59E0B);
inline D2D1_COLOR_F AUTH36_STRENGTH_STRONG = HexColor(0x10B981);
inline D2D1_COLOR_F AUTH36_BTN_GRAD_START = HexColor(0x2563EB);
inline D2D1_COLOR_F AUTH36_BTN_GRAD_END = HexColor(0x0EA5E9);
inline D2D1_COLOR_F AUTH36_LINK_MUTED = HexColor(0x475569);

// Phase 44 AuthView Flagship Aero-Tech Polish Tokens
inline D2D1_COLOR_F AUTH44_LEFT_GLOW_TOP = HexColor(0x2563EB, 0.22f);
inline D2D1_COLOR_F AUTH44_LEFT_GLOW_BOT = HexColor(0x38BDF8, 0.14f);
inline D2D1_COLOR_F AUTH44_HERO_GRAD_START = HexColor(0x38BDF8);
inline D2D1_COLOR_F AUTH44_HERO_GRAD_END = HexColor(0x7DD3FC);
inline D2D1_COLOR_F AUTH44_CARD_SPECULAR = HexColor(0xFFFFFF, 0.16f);
inline D2D1_COLOR_F AUTH44_CARD_GLASS_BORDER = HexColor(0x38BDF8, 0.24f);
inline D2D1_COLOR_F AUTH44_RIGHT_GLOW_1 = HexColor(0x60A5FA, 0.13f);
inline D2D1_COLOR_F AUTH44_RIGHT_GLOW_2 = HexColor(0x38BDF8, 0.10f);
inline D2D1_COLOR_F AUTH44_RIGHT_DOT_GRID = HexColor(0x64748B, 0.11f);
inline D2D1_COLOR_F AUTH44_INPUT_FOCUS_RING = HexColor(0x4FA4F6, 0.24f);
inline D2D1_COLOR_F AUTH44_INPUT_FOCUS_BORDER = HexColor(0x368EE8);
inline D2D1_COLOR_F AUTH44_INPUT_ICON = HexColor(0x64748B);
inline D2D1_COLOR_F AUTH44_INPUT_ICON_FOCUS = HexColor(0x2563EB);
inline D2D1_COLOR_F AUTH44_CANCEL_BG = HexColor(0xF1F5F9);
inline D2D1_COLOR_F AUTH44_CANCEL_BORDER = HexColor(0xCBD5E1);
inline D2D1_COLOR_F AUTH44_CANCEL_TEXT = HexColor(0x475569);
inline D2D1_COLOR_F AUTH44_CANCEL_HOVER_BG = HexColor(0xFEE2E2);
inline D2D1_COLOR_F AUTH44_CANCEL_HOVER_BORDER = HexColor(0xFCA5A5);
inline D2D1_COLOR_F AUTH44_CANCEL_HOVER_TEXT = HexColor(0xB91C1C);

// Phase 45 VOLT + VSS Hybrid Restore Tokens
inline D2D1_COLOR_F VSS45_PILL_VOLT_VSS_BG = HexColor(0x10B981);
inline D2D1_COLOR_F VSS45_PILL_VOLT_APP_BG = HexColor(0x2563EB);
inline D2D1_COLOR_F VSS45_PILL_WIN_VSS_BG = HexColor(0xF59E0B);
inline D2D1_COLOR_F VSS45_PILL_TEXT = HexColor(0xFFFFFF);
inline D2D1_COLOR_F VSS45_BADGE_FAST_BG = HexColor(0x10B981);
inline D2D1_COLOR_F VSS45_BADGE_FULL_BG = HexColor(0xF59E0B);
inline D2D1_COLOR_F VSS45_BADGE_BASELINE_BG = HexColor(0xE0EEFF);
inline D2D1_COLOR_F VSS45_BADGE_BASELINE_TXT = HexColor(0x1D4ED8);
inline D2D1_COLOR_F VSS45_BTN_PRIMARY_TOP = HexColor(0x2563EB);
inline D2D1_COLOR_F VSS45_BTN_PRIMARY_BOT = HexColor(0x0EA5E9);
inline D2D1_COLOR_F VSS45_BTN_PRIMARY_HOV_TOP = HexColor(0x1D4ED8);
inline D2D1_COLOR_F VSS45_BTN_PRIMARY_HOV_BOT = HexColor(0x0284C7);
inline D2D1_COLOR_F VSS45_BTN_RESTORE_BG = HexColor(0xF1F5F9);
inline D2D1_COLOR_F VSS45_BTN_RESTORE_BORDER = HexColor(0xCBD5E1);
inline D2D1_COLOR_F VSS45_BTN_RESTORE_TXT = HexColor(0x1E293B);
inline D2D1_COLOR_F VSS45_BTN_RESTORE_HOV_BG = HexColor(0x2563EB);
inline D2D1_COLOR_F VSS45_MODAL_SCRIM = HexColor(0x0F172A, 0.38f);
inline D2D1_COLOR_F VSS45_RADIO_SEL_BG = HexColor(0xF0F7FF);
inline D2D1_COLOR_F VSS45_RADIO_SEL_BORDER = HexColor(0x2563EB);
inline D2D1_COLOR_F VSS45_RADIO_IDLE_BG = HexColor(0xFFFFFF);
inline D2D1_COLOR_F VSS45_RADIO_IDLE_BORDER = HexColor(0xD8E5F5);
inline D2D1_COLOR_F VSS45_RADIO_DISABLED_BG = HexColor(0xF8FAFC);
inline D2D1_COLOR_F VSS45_REBOOT_BAR_BG = HexColor(0xEFF6FF);
inline D2D1_COLOR_F VSS45_REBOOT_BAR_BORDER = HexColor(0x3B82F6);
inline D2D1_COLOR_F VSS45_REBOOT_BAR_TXT = HexColor(0x1E40AF);

// Legal Modal, Hardware Lock, VSS & HyperCore Banner
inline D2D1_COLOR_F LEGAL36_BACKDROP = HexColor(0x0F172A, 0.38f);
inline D2D1_COLOR_F LOCK36_PILL_BG = HexColor(0xEEF3F9);
inline D2D1_COLOR_F LOCK36_PILL_TEXT = HexColor(0x64748B);
inline D2D1_COLOR_F VSS36_OK_DOT = HexColor(0x10B981);
inline D2D1_COLOR_F VSS36_MISSING_TEXT = HexColor(0xD97706);
inline D2D1_COLOR_F HC36_BANNER_TOP = HexColor(0x0F1B2E);
inline D2D1_COLOR_F HC36_BANNER_BOT = HexColor(0x182C4B);
inline D2D1_COLOR_F HC36_PROC_GREEN = HexColor(0x34D399);

// Wave 48 Auto-Update Modal (VOLT Aero-Tech) Tokens
inline D2D1_COLOR_F UPD48_HEADER_TOP = HexColor(0x071020);
inline D2D1_COLOR_F UPD48_HEADER_BOT = HexColor(0x102442);
inline D2D1_COLOR_F UPD48_HEADER_GLOW = HexColor(0x2563EB, 0.22f);
inline D2D1_COLOR_F UPD48_HEADER_SUB = HexColor(0x94A3B8);
inline D2D1_COLOR_F UPD48_VER_OLD_BG = HexColor(0x1E293B);
inline D2D1_COLOR_F UPD48_VER_OLD_TXT = HexColor(0xCBD5E1);
inline D2D1_COLOR_F UPD48_VER_NEW_BG = HexColor(0x10B981);
inline D2D1_COLOR_F UPD48_VER_NEW_TXT = HexColor(0xFFFFFF);
inline D2D1_COLOR_F UPD48_CHANGELOG_BG = HexColor(0xF8FAFC);
inline D2D1_COLOR_F UPD48_CHANGELOG_BORDER = HexColor(0xE2E8F0);
inline D2D1_COLOR_F UPD48_PROG_START = HexColor(0x2563EB);
inline D2D1_COLOR_F UPD48_PROG_END = HexColor(0x06B6D4);
inline D2D1_COLOR_F UPD48_PROG_TRACK = HexColor(0xE2ECF7);

// ---------------------------------------------------------------------------
// Wave 49 3-Tier Risk Badges & ProToolsSubView (Công cụ & BIOS) Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F RISK49_SAFE_ACCENT = HexColor(0x059669);
inline D2D1_COLOR_F RISK49_SAFE_BG = HexColor(0xECFDF5);
inline D2D1_COLOR_F RISK49_SAFE_BORDER = HexColor(0xA7F3D0);
inline D2D1_COLOR_F RISK49_WARN_ACCENT = HexColor(0xD97706);
inline D2D1_COLOR_F RISK49_WARN_BG = HexColor(0xFFFBEB);
inline D2D1_COLOR_F RISK49_WARN_BORDER = HexColor(0xFDE68A);
inline D2D1_COLOR_F RISK49_HIGH_ACCENT = HexColor(0xDC2626);
inline D2D1_COLOR_F RISK49_HIGH_BG = HexColor(0xFEF2F2);
inline D2D1_COLOR_F RISK49_HIGH_BORDER = HexColor(0xFECACA);
inline D2D1_COLOR_F RISK49_HIGH_STRIP = HexColor(0xDC2626);

inline D2D1_COLOR_F PRO49_CORE_BAR_BG = HexColor(0xE2ECF7);
inline D2D1_COLOR_F PRO49_CORE_BAR_LOW = HexColor(0x10B981);
inline D2D1_COLOR_F PRO49_CORE_BAR_MID = HexColor(0x3B82F6);
inline D2D1_COLOR_F PRO49_CORE_BAR_HIGH = HexColor(0xF59E0B);
inline D2D1_COLOR_F PRO49_TAG_REC_BG = HexColor(0xE0EEFF);
inline D2D1_COLOR_F PRO49_TAG_REC_TEXT = HexColor(0x1D4ED8);
inline D2D1_COLOR_F PRO49_BIOS_ACCENT = HexColor(0x0F1B2E);
inline D2D1_COLOR_F PRO49_BIOS_BG = HexColor(0xF4F8FF);

// ---------------------------------------------------------------------------
// Wave 52 HyperCore – Bản đồ máy (Machine Map, Drawer, Process Field, Time Machine)
// Strictly light White–Ice-Blue technical schematic palette (ZERO neon, ZERO PushLayer)
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F HC52_CANVAS_BG = HexColor(0xF8FBFF);
inline D2D1_COLOR_F HC52_CANVAS_BORDER = HexColor(0xD4E6FA);
inline D2D1_COLOR_F HC52_CANVAS_GRID_DOT = HexColor(0xD7E6F7);
inline D2D1_COLOR_F HC52_DRAWER_BG = HexColor(0xFFFFFF);
inline D2D1_COLOR_F HC52_DRAWER_BORDER = HexColor(0xC9E0F7);
inline D2D1_COLOR_F HC52_DRAWER_ROW_HOVER = HexColor(0xF1F7FE);
inline D2D1_COLOR_F HC52_DRAWER_ROW_DRAFT = HexColor(0xE8F3FE);
inline D2D1_COLOR_F HC52_DRAWER_ROW_LOCKED = HexColor(0xF5F8FC);

inline D2D1_COLOR_F HC52_NODE_BG = HexColor(0xFFFFFF);
inline D2D1_COLOR_F HC52_NODE_BG_HOVER = HexColor(0xF2F8FF);
inline D2D1_COLOR_F HC52_NODE_BG_SELECTED = HexColor(0xE6F2FE);
inline D2D1_COLOR_F HC52_STROKE_IDLE = HexColor(0x9BB7D6);
inline D2D1_COLOR_F HC52_STROKE_APPLIED = HexColor(0x2B84E6);
inline D2D1_COLOR_F HC52_STROKE_DRAFT = HexColor(0x3B96F0);
inline D2D1_COLOR_F HC52_STROKE_INAPPLICABLE = HexColor(0xCBD9E8);
inline D2D1_COLOR_F HC52_RING_CORE_BG = HexColor(0xEBF4FE, 0.55f);
inline D2D1_COLOR_F HC52_RING_SEC_STROKE = HexColor(0xB8CBE0);
inline D2D1_COLOR_F HC52_BUS_TRACE = HexColor(0xC7DCF4);
inline D2D1_COLOR_F HC52_BUS_TRACE_ACTIVE = HexColor(0x4FA4F6);
inline D2D1_COLOR_F HC52_GLYPH_ACTIVE = HexColor(0x1D6FD1);
inline D2D1_COLOR_F HC52_GLYPH_IDLE = HexColor(0x4F6B8A);
inline D2D1_COLOR_F HC52_GLYPH_MUTED = HexColor(0xA3B7CC);
inline D2D1_COLOR_F HC52_FOCUS_RING = HexColor(0x2563EB);

inline D2D1_COLOR_F HC52_SLIDER_TRACK = HexColor(0xDCEAF9);
inline D2D1_COLOR_F HC52_SLIDER_FILL = HexColor(0x3B96F0);
inline D2D1_COLOR_F HC52_SLIDER_THUMB = HexColor(0x257AD0);
inline D2D1_COLOR_F HC52_SLIDER_GHOST = HexColor(0x94AECB);
inline D2D1_COLOR_F HC52_CHIP_BG = HexColor(0xF2F7FD);
inline D2D1_COLOR_F HC52_CHIP_ACTIVE_BG = HexColor(0xE3F0FE);
inline D2D1_COLOR_F HC52_CHIP_ACTIVE_BORDER = HexColor(0x4FA4F6);
inline D2D1_COLOR_F HC52_CHIP_ACTIVE_TEXT = HexColor(0x1E63B3);

inline D2D1_COLOR_F HC52_WARN_DOT = HexColor(0xD97706);
inline D2D1_COLOR_F HC52_WARN_BG = HexColor(0xFEF6E7);
inline D2D1_COLOR_F HC52_WARN_BORDER = HexColor(0xFCD99B);
inline D2D1_COLOR_F HC52_RISK_ACCENT = HexColor(0xDC2626);
inline D2D1_COLOR_F HC52_RISK_BG = HexColor(0xFEF2F2);
inline D2D1_COLOR_F HC52_RISK_BORDER = HexColor(0xFECACA);
inline D2D1_COLOR_F HC52_HOLD_TRACK = HexColor(0xE2ECF7);

inline D2D1_COLOR_F HC52_DOT_CORE = HexColor(0x1E4E8C);
inline D2D1_COLOR_F HC52_DOT_SERVICE = HexColor(0x5288C4);
inline D2D1_COLOR_F HC52_DOT_REMOVED = HexColor(0x94B8DE);
inline D2D1_COLOR_F HC52_WIPE_DIVIDER = HexColor(0x2B84E6);

inline D2D1_COLOR_F HC52_LAYER_BASE_BG = HexColor(0xEEF4FB);
inline D2D1_COLOR_F HC52_LAYER_BASE_BORDER = HexColor(0xC5D8ED);
inline D2D1_COLOR_F HC52_LAYER_HC_BG = HexColor(0xE3F0FE);
inline D2D1_COLOR_F HC52_LAYER_HC_BORDER = HexColor(0x69B2FA);
inline D2D1_COLOR_F HC52_LAYER_OD_BG = HexColor(0xDCEBFE);
inline D2D1_COLOR_F HC52_LAYER_OD_BORDER = HexColor(0x2B84E6);

// ---------------------------------------------------------------------------
// Wave 53 (VOLT v3.1) SafetyNet, "Mới" Badges, ConfirmRevert & Diagnostics Tokens
// Light White–Ice-Blue palette (ZERO neon, ZERO glassmorphism, ZERO PushLayer)
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F W53_NEW_BG = HexColor(0xE0F0FF);
inline D2D1_COLOR_F W53_NEW_BORDER = HexColor(0x93C5FD);
inline D2D1_COLOR_F W53_NEW_TEXT = HexColor(0x1D4ED8);
inline D2D1_COLOR_F W53_NEW_DOT = HexColor(0x2563EB);

inline D2D1_COLOR_F W53_BANNER_BG = HexColor(0xF0F7FF);
inline D2D1_COLOR_F W53_BANNER_BORDER = HexColor(0xB8D8FA);
inline D2D1_COLOR_F W53_BANNER_ACCENT = HexColor(0x1E63B3);

inline D2D1_COLOR_F W53_AFFECT_DISPLAY_BG = HexColor(0xEEF4FF);
inline D2D1_COLOR_F W53_AFFECT_DISPLAY_BORDER = HexColor(0xBFD7FE);
inline D2D1_COLOR_F W53_AFFECT_DISPLAY_TEXT = HexColor(0x1D4ED8);
inline D2D1_COLOR_F W53_AFFECT_NET_BG = HexColor(0xECFEFF);
inline D2D1_COLOR_F W53_AFFECT_NET_BORDER = HexColor(0xA5F3FC);
inline D2D1_COLOR_F W53_AFFECT_NET_TEXT = HexColor(0x0E7490);
inline D2D1_COLOR_F W53_AFFECT_EXPERT_BG = HexColor(0xFEF2F2);
inline D2D1_COLOR_F W53_AFFECT_EXPERT_BORDER = HexColor(0xFECACA);
inline D2D1_COLOR_F W53_AFFECT_EXPERT_TEXT = HexColor(0xB91C1C);

inline D2D1_COLOR_F W53_CORP_BG = HexColor(0xFEF6E7);
inline D2D1_COLOR_F W53_CORP_BORDER = HexColor(0xFCD99B);
inline D2D1_COLOR_F W53_CORP_TEXT = HexColor(0x92400E);

inline D2D1_COLOR_F W53_CONFIRM_SCRIM = HexColor(0x16263A, 0.34f);
inline D2D1_COLOR_F W53_CONFIRM_RING_TRACK = HexColor(0xDCEAF9);
inline D2D1_COLOR_F W53_CONFIRM_RING_FILL = HexColor(0x2B84E6);
inline D2D1_COLOR_F W53_RESCUE_BG = HexColor(0xF7FAFE);
inline D2D1_COLOR_F W53_RESCUE_BORDER = HexColor(0xB8D4F4);
inline D2D1_COLOR_F W53_RESCUE_ACCENT = HexColor(0xB45309);

inline D2D1_COLOR_F W53_HEALTH_OK = HexColor(0x15803D);
inline D2D1_COLOR_F W53_HEALTH_WARN = HexColor(0xB45309);
inline D2D1_COLOR_F W53_HEALTH_CRIT = HexColor(0xB91C1C);
inline D2D1_COLOR_F W53_HEALTH_UNKNOWN = HexColor(0x64748B);
inline D2D1_COLOR_F W53_SPEC_KEY_TEXT = HexColor(0x5A728E);
inline D2D1_COLOR_F W53_SPEC_DIVIDER = HexColor(0xE3EFFB);
inline D2D1_COLOR_F W53_SPEC_GROUP_BG = HexColor(0xF3F8FE);

// ---------------------------------------------------------------------------
// Wave 54 (v3.2): Overdrive 20-Module & HyperCore 3-Tier Redesign Tokens
// Strict Ice White - Soft Sky Blue Light Palette (ZERO neon, ZERO PushLayer, >= 4.5:1 contrast)
// ---------------------------------------------------------------------------
// Emerald-teal "Mới" badge
inline D2D1_COLOR_F W54_NEW_BG = HexColor(0xE6FAF5);
inline D2D1_COLOR_F W54_NEW_BORDER = HexColor(0x6EE7B7);
inline D2D1_COLOR_F W54_NEW_TEXT = HexColor(0x047857);
inline D2D1_COLOR_F W54_NEW_DOT = HexColor(0x10B981);

// Overdrive Delta Arrows & Thermal Guard Strip
inline D2D1_COLOR_F W54_DELTA_GOOD = HexColor(0x15803D);
inline D2D1_COLOR_F W54_DELTA_NEUTRAL = HexColor(0x64748B);
inline D2D1_COLOR_F W54_DELTA_WARN = HexColor(0xD97706);
inline D2D1_COLOR_F W54_THERMAL_OK_BG = HexColor(0xE8F8F0);
inline D2D1_COLOR_F W54_THERMAL_OK_BORDER = HexColor(0xA7F3D0);
inline D2D1_COLOR_F W54_THERMAL_OK_TEXT = HexColor(0x15803D);
inline D2D1_COLOR_F W54_THERMAL_WARN_BG = HexColor(0xFEF6E7);
inline D2D1_COLOR_F W54_THERMAL_WARN_BORDER = HexColor(0xFCD99B);
inline D2D1_COLOR_F W54_THERMAL_WARN_TEXT = HexColor(0xB45309);

// Segmented Controls, 3-Step Intensity, Session Bar, Report Card & Bottom Fade (NO PushLayer)
inline D2D1_COLOR_F W54_SEG_TRACK_BG = HexColor(0xEEF4FB);
inline D2D1_COLOR_F W54_SEG_TRACK_BORDER = HexColor(0xD4E6FA);
inline D2D1_COLOR_F W54_SEG_ACTIVE_BG = HexColor(0xFFFFFF);
inline D2D1_COLOR_F W54_SEG_ACTIVE_BORDER = HexColor(0x8EC3FA);
inline D2D1_COLOR_F W54_SEG_ACTIVE_TEXT = HexColor(0x1D64D8);
inline D2D1_COLOR_F W54_SESSION_BAR_BG = HexColor(0xF0F7FF);
inline D2D1_COLOR_F W54_SESSION_BAR_BORDER = HexColor(0x93C5FD);
inline D2D1_COLOR_F W54_SESSION_BAR_TEXT = HexColor(0x13263E);
inline D2D1_COLOR_F W54_REPORT_CARD_BG = HexColor(0xF6FBFF);
inline D2D1_COLOR_F W54_REPORT_CARD_BORDER = HexColor(0xB8D8FA);
inline D2D1_COLOR_F W54_GROUP_DIVIDER = HexColor(0xDCEAF9);
inline D2D1_COLOR_F W54_GROUP_LABEL = HexColor(0x526B87);
inline D2D1_COLOR_F W54_FADE_TOP = HexColor(0xE8F3FF, 0.0f);
inline D2D1_COLOR_F W54_FADE_BOT = HexColor(0xE4F1FF, 0.96f);

// Risk Badges (color ONLY on badge; switches remain uniform brand blue)
inline D2D1_COLOR_F W54_RISK_SAFE_BG = HexColor(0xE8F8F0);
inline D2D1_COLOR_F W54_RISK_SAFE_BORDER = HexColor(0xA7F3D0);
inline D2D1_COLOR_F W54_RISK_SAFE_TEXT = HexColor(0x15803D);
inline D2D1_COLOR_F W54_RISK_WARN_BG = HexColor(0xFEF6E7);
inline D2D1_COLOR_F W54_RISK_WARN_BORDER = HexColor(0xFCD99B);
inline D2D1_COLOR_F W54_RISK_WARN_TEXT = HexColor(0xB45309);
inline D2D1_COLOR_F W54_RISK_HIGH_BG = HexColor(0xFEF2F2);
inline D2D1_COLOR_F W54_RISK_HIGH_BORDER = HexColor(0xFECACA);
inline D2D1_COLOR_F W54_RISK_HIGH_TEXT = HexColor(0xB91C1C);

// HyperCore Overflow Menu, Dropdown, Disabled Reason & Collapsible Drift Banner
inline D2D1_COLOR_F W54_MENU_BG = HexColor(0xFFFFFF);
inline D2D1_COLOR_F W54_MENU_BORDER = HexColor(0xC5DDF8);
inline D2D1_COLOR_F W54_MENU_HOVER = HexColor(0xEBF4FE);
inline D2D1_COLOR_F W54_DISABLED_REASON = HexColor(0x64748B);
inline D2D1_COLOR_F W54_DRIFT_BG = HexColor(0xFFFBEB);
inline D2D1_COLOR_F W54_DRIFT_BORDER = HexColor(0xFCD34D);
inline D2D1_COLOR_F W54_DRIFT_TEXT = HexColor(0x92400E);
inline D2D1_COLOR_F W54_DRIFT_BTN_BG = HexColor(0xFEF3C7);
inline D2D1_COLOR_F W54_DRIFT_BTN_HOVER = HexColor(0xFDE68A);

// ---------------------------------------------------------------------------
// Wave 55 (Sora Utility v3.3): ShutdownSubView & Overdrive v3.3 Tokens
// ---------------------------------------------------------------------------
inline D2D1_COLOR_F SD33_CTA_START = HexColor(0x2563EB);
inline D2D1_COLOR_F SD33_CTA_END = HexColor(0x06B6D4);
inline D2D1_COLOR_F SD33_CTA_HOV_START = HexColor(0x1D4ED8);
inline D2D1_COLOR_F SD33_CTA_HOV_END = HexColor(0x0891B2);
inline D2D1_COLOR_F SD33_ACTIVE_BAR = HexColor(0x2563EB);
inline D2D1_COLOR_F SD33_DANGER_SOFT_BG = HexColor(0xFEE2E2);
inline D2D1_COLOR_F SD33_DANGER_SOFT_BORDER = HexColor(0xFCA5A5);
inline D2D1_COLOR_F SD33_DANGER_SOFT_TEXT = HexColor(0xB91C1C);
inline D2D1_COLOR_F SD33_WARN_BG = HexColor(0xFEF3C7);
inline D2D1_COLOR_F SD33_WARN_BORDER = HexColor(0xFCD34D);
inline D2D1_COLOR_F SD33_WARN_TEXT = HexColor(0xB45309);
inline D2D1_COLOR_F SD33_HERO_BG_TOP = HexColor(0xFFFFFF);
inline D2D1_COLOR_F SD33_HERO_BG_BOT = HexColor(0xF0F7FF);
inline D2D1_COLOR_F SD33_PROG_TRACK = HexColor(0xDCEAF9);
inline D2D1_COLOR_F SD33_PROG_FILL = HexColor(0x2563EB);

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
// Full App Dynamic Theme Engine (8 Presets incl. Midnight Black + 4-Color Custom)
// Default: Sora Ice (Ice White & Soft Sky Blue). Zero PushLayer. >= 4.5:1 contrast.
// ---------------------------------------------------------------------------
enum class ThemePresetId : int {
    SoraIce        = 0,
    MidnightBlack  = 1,
    ObsidianCarbon = 2,
    DeepNavy       = 3,
    EmeraldDark    = 4,
    SakuraSoft     = 5,
    LavenderMist   = 6,
    Custom         = 7,
    // Backwards-compatible aliases
    IceSky   = SoraIce,
    Lavender = LavenderMist,
    Sakura   = SakuraSoft,
};

struct ActiveThemePalette {
    ThemePresetId id = ThemePresetId::SoraIce;
    const wchar_t* name = L"Sora Ice";
    bool isDark = false;
    uint32_t bgHex = 0xF2F8FFu;
    uint32_t cardHex = 0xFFFFFFu;
    uint32_t accentHex = 0x2B84E6u;
    uint32_t textHex = 0x16263Au;

    D2D1_COLOR_F bgStop0 = HexColor(0xF2F8FF);
    D2D1_COLOR_F bgStop1 = HexColor(0xECF5FE);
    D2D1_COLOR_F bgStop2 = HexColor(0xE6F2FE);
    D2D1_COLOR_F outerBorder = HexColor(0xC4DDF7);

    D2D1_COLOR_F cardBgTop = HexColor(0xFFFFFF);
    D2D1_COLOR_F cardBgBottom = HexColor(0xF5FAFF);
    D2D1_COLOR_F cardTint = HexColor(0xF0F6FE);
    D2D1_COLOR_F surfaceHover = HexColor(0xEBF3FD);
    D2D1_COLOR_F surfaceSubtle = HexColor(0xEEF3F9);
    D2D1_COLOR_F borderDefault = HexColor(0xD4E6FA);
    D2D1_COLOR_F borderActive = HexColor(0xB8D4F4);
    D2D1_COLOR_F dividerSoft = HexColor(0xE3EFFB);

    D2D1_COLOR_F textPrimary = HexColor(0x16263A);
    D2D1_COLOR_F textSecondary = HexColor(0x5A728E);
    D2D1_COLOR_F textMuted = HexColor(0x8BA3BD);

    D2D1_COLOR_F accent = HexColor(0x4DA3F5);
    D2D1_COLOR_F accentHover = HexColor(0x358FE6);
    D2D1_COLOR_F accentSoftBg = HexColor(0xE3F0FE);
    D2D1_COLOR_F accentText = HexColor(0x1D66B8);
    D2D1_COLOR_F onAccentText = HexColor(0xFFFFFF);

    D2D1_COLOR_F btnPrimaryBg = HexColor(0x368EE8);
    D2D1_COLOR_F btnPrimaryText = HexColor(0xFFFFFF);
    D2D1_COLOR_F btnSecBg = HexColor(0xEEF6FF);
    D2D1_COLOR_F btnSecBorder = HexColor(0xC9E1FA);
    D2D1_COLOR_F btnSecText = HexColor(0x1E63B3);

    D2D1_COLOR_F dockBgTop = HexColor(0xFFFFFF);
    D2D1_COLOR_F dockBgBottom = HexColor(0xEDF6FF);
    D2D1_COLOR_F dockBorder = HexColor(0xC5DDF8);
    D2D1_COLOR_F dockIconInactive = HexColor(0x567496);
    D2D1_COLOR_F dockCircleTop = HexColor(0x5CB3FF);
    D2D1_COLOR_F dockCircleBot = HexColor(0x2B84E6);

    D2D1_COLOR_F sidebarBg = HexColor(0xF3F9FF);
    D2D1_COLOR_F modalBg = HexColor(0xFFFFFF);
    D2D1_COLOR_F inputBg = HexColor(0xF8FBFF);
    D2D1_COLOR_F inputText = HexColor(0x16263A);

    D2D1_COLOR_F okBg = HexColor(0xE8F8F0);
    D2D1_COLOR_F okFg = HexColor(0x15803D);
    D2D1_COLOR_F warnBg = HexColor(0xFEF6E7);
    D2D1_COLOR_F warnFg = HexColor(0xB45309);
    D2D1_COLOR_F errBg = HexColor(0xFDECEC);
    D2D1_COLOR_F errFg = HexColor(0xB91C1C);

    D2D1_COLOR_F cardBorder = HexColor(0xD4E6FA);
    D2D1_COLOR_F sparkleColor = HexColor(0x60B8FF, 0.70f);
};

inline float RelativeLuminance(const D2D1_COLOR_F& c) noexcept {
    auto lin = [](float v) noexcept {
        v = (std::clamp)(v, 0.0f, 1.0f);
        return (v <= 0.03928f) ? (v / 12.92f) : (v * v * 0.72f + v * 0.28f);
    };
    return 0.2126f * lin(c.r) + 0.7152f * lin(c.g) + 0.0722f * lin(c.b);
}

inline float ContrastRatio(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b) noexcept {
    const float l1 = (std::max)(RelativeLuminance(a), RelativeLuminance(b));
    const float l2 = (std::min)(RelativeLuminance(a), RelativeLuminance(b));
    return (l1 + 0.05f) / (l2 + 0.05f);
}

inline D2D1_COLOR_F EnsureReadableTextOnAccent(const D2D1_COLOR_F& bg) noexcept {
    return (RelativeLuminance(bg) > 0.42f) ? HexColor(0x0B1220) : HexColor(0xFFFFFF);
}

inline D2D1_COLOR_F EnsureReadableTextOnSurface(const D2D1_COLOR_F& text, const D2D1_COLOR_F& bg) noexcept {
    if (ContrastRatio(text, bg) >= 4.5f) return text;
    return (RelativeLuminance(bg) < 0.35f) ? HexColor(0xF1F5F9) : HexColor(0x16263A);
}

inline D2D1_COLOR_F DarkenForAccentText(const D2D1_COLOR_F& c) noexcept {
    const float lum = RelativeLuminance(c);
    if (lum <= 0.24f) return c;
    const float k = (std::clamp)(0.22f / (lum + 0.05f), 0.35f, 0.75f);
    return D2D1_COLOR_F{c.r * k, c.g * k, c.b * k, 1.0f};
}

inline D2D1_COLOR_F BrightenForDarkAccentText(const D2D1_COLOR_F& c) noexcept {
    const float lum = RelativeLuminance(c);
    if (lum >= 0.34f) return c;
    return LerpColor(c, HexColor(0xFFFFFF), (std::clamp)(0.52f - lum, 0.25f, 0.65f));
}

inline uint32_t ColorToRgb24(const D2D1_COLOR_F& c) noexcept {
    const uint32_t r = static_cast<uint32_t>((std::clamp)(c.r, 0.0f, 1.0f) * 255.0f + 0.5f);
    const uint32_t g = static_cast<uint32_t>((std::clamp)(c.g, 0.0f, 1.0f) * 255.0f + 0.5f);
    const uint32_t b = static_cast<uint32_t>((std::clamp)(c.b, 0.0f, 1.0f) * 255.0f + 0.5f);
    return (r << 16) | (g << 8) | b;
}

inline ActiveThemePalette BuildFullThemePalette(
    int presetId,
    uint32_t customBgRgb,
    uint32_t customCardRgb,
    uint32_t customAccentRgb,
    uint32_t customTextRgb) noexcept
{
    ActiveThemePalette p{};
    const D2D1_COLOR_F white = HexColor(0xFFFFFF);
    const D2D1_COLOR_F black = HexColor(0x000000);

    auto makeDark = [&](ThemePresetId id, const wchar_t* name,
                        uint32_t bg0, uint32_t bg1, uint32_t bg2,
                        uint32_t cardTop, uint32_t cardBot, uint32_t borderHex,
                        uint32_t txtPri, uint32_t txtSec, uint32_t txtMut,
                        uint32_t accentRgb, uint32_t dockTop, uint32_t dockBot) noexcept {
        p.id = id; p.name = name; p.isDark = true;
        p.bgHex = bg0 & 0xFFFFFFu; p.cardHex = cardTop & 0xFFFFFFu;
        p.accentHex = accentRgb & 0xFFFFFFu; p.textHex = txtPri & 0xFFFFFFu;

        p.bgStop0 = HexColor(bg0); p.bgStop1 = HexColor(bg1); p.bgStop2 = HexColor(bg2);
        p.outerBorder = HexColor(borderHex);
        p.cardBgTop = HexColor(cardTop); p.cardBgBottom = HexColor(cardBot);
        p.cardTint = LerpColor(p.cardBgTop, HexColor(p.accentHex), 0.10f);
        p.surfaceHover = LerpColor(p.cardBgTop, white, 0.06f);
        p.surfaceSubtle = LerpColor(p.bgStop0, p.cardBgTop, 0.65f);
        p.borderDefault = HexColor(borderHex);
        p.borderActive = LerpColor(HexColor(borderHex), HexColor(p.accentHex), 0.55f);
        p.dividerSoft = LerpColor(p.cardBgTop, white, 0.09f);
        p.cardBorder = p.borderDefault;

        p.textPrimary = EnsureReadableTextOnSurface(HexColor(txtPri), p.cardBgTop);
        p.textSecondary = HexColor(txtSec);
        p.textMuted = HexColor(txtMut);

        p.accent = HexColor(p.accentHex);
        p.accentHover = LerpColor(p.accent, white, 0.16f);
        p.accentSoftBg = LerpColor(p.cardBgTop, p.accent, 0.18f);
        p.accentText = BrightenForDarkAccentText(p.accent);
        p.onAccentText = EnsureReadableTextOnAccent(p.accent);

        p.btnPrimaryBg = p.accent;
        p.btnPrimaryText = p.onAccentText;
        p.btnSecBg = LerpColor(p.cardBgTop, white, 0.06f);
        p.btnSecBorder = p.borderDefault;
        p.btnSecText = p.textPrimary;

        p.dockBgTop = HexColor(dockTop);
        p.dockBgBottom = HexColor(dockBot);
        p.dockBorder = LerpColor(HexColor(borderHex), white, 0.06f);
        p.dockIconInactive = p.textSecondary;
        p.dockCircleTop = LerpColor(p.accent, white, 0.22f);
        p.dockCircleBot = LerpColor(p.accent, black, 0.16f);

        p.sidebarBg = LerpColor(p.bgStop0, p.cardBgTop, 0.45f);
        p.modalBg = p.cardBgTop;
        p.inputBg = LerpColor(p.bgStop0, black, 0.12f);
        p.inputText = p.textPrimary;

        p.okBg = HexColor(0x102920);   p.okFg = HexColor(0x4ADE80);
        p.warnBg = HexColor(0x2B2110); p.warnFg = HexColor(0xFBBF24);
        p.errBg = HexColor(0x2E1418);  p.errFg = HexColor(0xF87171);
        p.sparkleColor = WithAlpha(LerpColor(p.accent, white, 0.40f), 0.72f);
    };

    auto makeLight = [&](ThemePresetId id, const wchar_t* name,
                         uint32_t bg0, uint32_t bg1, uint32_t bg2,
                         uint32_t cardTop, uint32_t cardBot, uint32_t borderHex,
                         uint32_t txtPri, uint32_t txtSec, uint32_t txtMut,
                         uint32_t accentRgb, uint32_t topRgb, uint32_t botRgb) noexcept {
        p.id = id; p.name = name; p.isDark = false;
        p.bgHex = bg0 & 0xFFFFFFu; p.cardHex = cardTop & 0xFFFFFFu;
        p.accentHex = accentRgb & 0xFFFFFFu; p.textHex = txtPri & 0xFFFFFFu;

        p.bgStop0 = HexColor(bg0); p.bgStop1 = HexColor(bg1); p.bgStop2 = HexColor(bg2);
        p.outerBorder = HexColor(borderHex);
        p.cardBgTop = HexColor(cardTop); p.cardBgBottom = HexColor(cardBot);
        p.accent = HexColor(p.accentHex);
        p.accentHover = LerpColor(p.accent, HexColor(0x0F172A), 0.14f);
        p.accentSoftBg = LerpColor(p.cardBgTop, p.accent, 0.13f);
        p.accentText = DarkenForAccentText(p.accent);
        p.onAccentText = EnsureReadableTextOnAccent(p.accent);

        p.cardTint = LerpColor(p.cardBgTop, p.accent, 0.06f);
        p.surfaceHover = LerpColor(p.cardBgTop, p.accent, 0.09f);
        p.surfaceSubtle = LerpColor(p.bgStop1, p.cardBgTop, 0.40f);
        p.borderDefault = HexColor(borderHex);
        p.borderActive = LerpColor(HexColor(borderHex), p.accent, 0.42f);
        p.dividerSoft = LerpColor(p.cardBgTop, HexColor(borderHex), 0.65f);
        p.cardBorder = p.borderDefault;

        p.textPrimary = EnsureReadableTextOnSurface(HexColor(txtPri), p.cardBgTop);
        p.textSecondary = HexColor(txtSec);
        p.textMuted = HexColor(txtMut);

        p.btnPrimaryBg = p.accent;
        p.btnPrimaryText = p.onAccentText;
        p.btnSecBg = LerpColor(p.cardBgTop, p.accent, 0.07f);
        p.btnSecBorder = p.borderDefault;
        p.btnSecText = p.accentText;

        p.dockBgTop = p.cardBgTop;
        p.dockBgBottom = p.bgStop1;
        p.dockBorder = p.borderDefault;
        p.dockIconInactive = p.textSecondary;
        p.dockCircleTop = HexColor(topRgb);
        p.dockCircleBot = HexColor(botRgb);

        p.sidebarBg = LerpColor(p.cardBgTop, p.bgStop1, 0.55f);
        p.modalBg = p.cardBgTop;
        p.inputBg = p.cardBgTop;
        p.inputText = p.textPrimary;
        p.sparkleColor = WithAlpha(LerpColor(p.accent, white, 0.35f), 0.72f);
    };

    switch (presetId) {
    case static_cast<int>(ThemePresetId::MidnightBlack):
        makeDark(ThemePresetId::MidnightBlack, L"Midnight Black",
                 0x090B10, 0x0B0E14, 0x0D1118,
                 0x11151D, 0x0E1219, 0x232A38,
                 0xF1F5F9, 0x94A3B8, 0x64748B,
                 0x3B82F6, 0x10141C, 0x0C1017);
        break;
    case static_cast<int>(ThemePresetId::ObsidianCarbon):
        makeDark(ThemePresetId::ObsidianCarbon, L"Obsidian Carbon",
                 0x101216, 0x12151B, 0x151920,
                 0x181B22, 0x14171D, 0x2A303C,
                 0xF3F4F6, 0x9CA3AF, 0x6B7280,
                 0x60A5FA, 0x161920, 0x111419);
        break;
    case static_cast<int>(ThemePresetId::DeepNavy):
        makeDark(ThemePresetId::DeepNavy, L"Deep Navy",
                 0x070E1D, 0x0A1326, 0x0D1830,
                 0x111D36, 0x0D172C, 0x223659,
                 0xEBF3FF, 0x93B0D4, 0x5E7BA0,
                 0x38BDF8, 0x0F1A30, 0x0A1324);
        break;
    case static_cast<int>(ThemePresetId::EmeraldDark):
        makeDark(ThemePresetId::EmeraldDark, L"Emerald Dark",
                 0x07120F, 0x091713, 0x0C1C18,
                 0x0F1F1B, 0x0C1A16, 0x1F3B33,
                 0xECFDF5, 0x86B8A6, 0x537E70,
                 0x10B981, 0x0D1C18, 0x091411);
        break;
    case static_cast<int>(ThemePresetId::SakuraSoft):
        makeLight(ThemePresetId::SakuraSoft, L"Sakura Soft",
                  0xFFF5F8, 0xFEEBF1, 0xFDE0EA,
                  0xFFFFFF, 0xFFF7FA, 0xF5C7DA,
                  0x3A1A2B, 0x7A4B63, 0xA87C93,
                  0xEC4899, 0xF472B6, 0xDB2777);
        break;
    case static_cast<int>(ThemePresetId::LavenderMist):
        makeLight(ThemePresetId::LavenderMist, L"Lavender Mist",
                  0xF6F3FF, 0xEFEAFE, 0xE7E0FD,
                  0xFFFFFF, 0xF8F5FF, 0xD5C8F7,
                  0x241B44, 0x62558C, 0x9387BA,
                  0x7C3AED, 0xA78BFA, 0x6D28D9);
        break;
    case static_cast<int>(ThemePresetId::Custom): {
        const D2D1_COLOR_F bg = HexColor(customBgRgb & 0xFFFFFFu);
        const D2D1_COLOR_F card = HexColor(customCardRgb & 0xFFFFFFu);
        const D2D1_COLOR_F acc = HexColor(customAccentRgb & 0xFFFFFFu);
        const D2D1_COLOR_F txt = EnsureReadableTextOnSurface(HexColor(customTextRgb & 0xFFFFFFu), card);
        const bool isDark = (RelativeLuminance(bg) < 0.30f || RelativeLuminance(card) < 0.30f);
        const uint32_t bg1Hex = ColorToRgb24(LerpColor(bg, isDark ? white : black, isDark ? 0.04f : 0.025f));
        const uint32_t bg2Hex = ColorToRgb24(LerpColor(bg, acc, 0.06f));
        const uint32_t cardBotHex = ColorToRgb24(LerpColor(card, isDark ? black : bg, isDark ? 0.14f : 0.30f));
        const uint32_t bdHex = ColorToRgb24(LerpColor(card, isDark ? white : acc, isDark ? 0.16f : 0.24f));
        const uint32_t txtSecHex = ColorToRgb24(LerpColor(txt, card, 0.36f));
        const uint32_t txtMutHex = ColorToRgb24(LerpColor(txt, card, 0.56f));
        const uint32_t dockTopHex = ColorToRgb24(LerpColor(card, bg, 0.20f));
        const uint32_t dockBotHex = ColorToRgb24(LerpColor(card, bg, 0.55f));
        if (isDark) {
            makeDark(ThemePresetId::Custom, L"Tùy chỉnh",
                     customBgRgb, bg1Hex, bg2Hex,
                     customCardRgb, cardBotHex, bdHex,
                     ColorToRgb24(txt), txtSecHex, txtMutHex,
                     customAccentRgb, dockTopHex, dockBotHex);
        } else {
            const uint32_t topHex = ColorToRgb24(LerpColor(acc, white, 0.26f));
            const uint32_t botHex = ColorToRgb24(LerpColor(acc, black, 0.10f));
            makeLight(ThemePresetId::Custom, L"Tùy chỉnh",
                      customBgRgb, bg1Hex, bg2Hex,
                      customCardRgb, cardBotHex, bdHex,
                      ColorToRgb24(txt), txtSecHex, txtMutHex,
                      customAccentRgb, topHex, botHex);
        }
        break;
    }
    case static_cast<int>(ThemePresetId::SoraIce):
    default:
        p = ActiveThemePalette{};
        p.id = ThemePresetId::SoraIce;
        p.name = L"Sora Ice";
        break;
    }
    return p;
}

inline ActiveThemePalette BuildThemePalette(int presetId, uint32_t customAccentRgb) noexcept {
    return BuildFullThemePalette(presetId, 0xF2F8FFu, 0xFFFFFFu, customAccentRgb, 0x16263Au);
}

inline D2D1_COLOR_F MapColorToTheme(const D2D1_COLOR_F& orig, const ActiveThemePalette& p) noexcept {
    if (p.id == ThemePresetId::SoraIce) return orig;

    const float mx = (std::max)({orig.r, orig.g, orig.b});
    const float mn = (std::min)({orig.r, orig.g, orig.b});
    const float sat = (mx > 0.001f) ? ((mx - mn) / mx) : 0.0f;
    const float lum = RelativeLuminance(orig);

    float hue = 0.0f;
    if (mx - mn > 0.001f) {
        const float d = mx - mn;
        if (mx == orig.r)      hue = 60.0f * (std::fmod)((orig.g - orig.b) / d + 6.0f, 6.0f);
        else if (mx == orig.g) hue = 60.0f * ((orig.b - orig.r) / d + 2.0f);
        else                   hue = 60.0f * ((orig.r - orig.g) / d + 4.0f);
    }

    const bool isGreen = (hue >= 95.0f && hue <= 170.0f && sat >= 0.25f);
    const bool isAmber = (hue >= 25.0f && hue <= 62.0f && sat >= 0.28f);
    const bool isRed   = ((hue >= 335.0f || hue <= 18.0f) && sat >= 0.28f);

    if (p.isDark) {
        if (isGreen) return WithAlpha((lum > 0.60f) ? p.okBg : p.okFg, orig.a);
        if (isAmber) return WithAlpha((lum > 0.60f) ? p.warnBg : p.warnFg, orig.a);
        if (isRed)   return WithAlpha((lum > 0.60f) ? p.errBg : p.errFg, orig.a);

        if (lum >= 0.90f && sat <= 0.14f) return WithAlpha(p.cardBgTop, orig.a);
        if (lum >= 0.78f && sat <= 0.22f) {
            return WithAlpha((sat >= 0.08f) ? p.cardTint : p.surfaceSubtle, orig.a);
        }
        if (lum >= 0.56f && sat <= 0.30f) return WithAlpha(p.borderDefault, orig.a);
        if (lum >= 0.28f && sat <= 0.35f) return WithAlpha(p.textMuted, orig.a);
        if (lum >= 0.09f && sat <= 0.50f) return WithAlpha(p.textSecondary, orig.a);
        if (lum < 0.09f && sat <= 0.60f)  return WithAlpha(p.textPrimary, orig.a);
        if (hue >= 185.0f && hue <= 245.0f && sat >= 0.35f) {
            return WithAlpha((lum > 0.30f) ? p.accent : p.accentText, orig.a);
        }
        if (lum < 0.18f) return WithAlpha(LerpColor(orig, p.textPrimary, 0.72f), orig.a);
        return orig;
    } else {
        if (isGreen || isAmber || isRed) return orig;
        if (lum >= 0.92f && sat <= 0.10f) return WithAlpha(p.cardBgTop, orig.a);
        if (lum >= 0.80f && sat <= 0.20f) return WithAlpha(LerpColor(p.cardBgTop, p.bgStop1, 0.75f), orig.a);
        if (lum >= 0.56f && sat <= 0.30f) return WithAlpha(p.borderDefault, orig.a);
        if (lum < 0.09f && sat <= 0.55f)  return WithAlpha(p.textPrimary, orig.a);
        if (lum >= 0.09f && lum < 0.26f && sat <= 0.45f) return WithAlpha(p.textSecondary, orig.a);
        if (hue >= 185.0f && hue <= 245.0f && sat >= 0.35f) {
            return WithAlpha((lum > 0.26f) ? p.accent : p.accentText, orig.a);
        }
        return orig;
    }
}

struct ColorTokenBinding {
    D2D1_COLOR_F* ptr;
    D2D1_COLOR_F orig;
};

inline void ApplyFullThemeTokens(const ActiveThemePalette& p) noexcept {
    static const ColorTokenBinding kBindings[] = {
        {&BG_WIN_STOP0, BG_WIN_STOP0},
        {&BG_WIN_STOP1, BG_WIN_STOP1},
        {&BG_WIN_STOP2, BG_WIN_STOP2},
        {&BG_WINDOW, BG_WINDOW},
        {&WINDOW_OUTER_BORDER, WINDOW_OUTER_BORDER},
        {&BG_CARD_TOP, BG_CARD_TOP},
        {&BG_CARD_BOTTOM, BG_CARD_BOTTOM},
        {&BG_CARD, BG_CARD},
        {&BG_SURFACE, BG_SURFACE},
        {&BG_CARD_TINT, BG_CARD_TINT},
        {&BG_SURFACE_HOVER, BG_SURFACE_HOVER},
        {&BG_SURFACE_SUBTLE, BG_SURFACE_SUBTLE},
        {&BORDER_DEFAULT, BORDER_DEFAULT},
        {&BORDER_SUBTLE, BORDER_SUBTLE},
        {&BORDER_ACTIVE, BORDER_ACTIVE},
        {&BORDER_STRONG, BORDER_STRONG},
        {&ICON_BOX_BG, ICON_BOX_BG},
        {&ICON_BOX_BORDER, ICON_BOX_BORDER},
        {&ICON_STROKE, ICON_STROKE},
        {&DIVIDER_SOFT, DIVIDER_SOFT},
        {&DOCK_BG_TOP, DOCK_BG_TOP},
        {&DOCK_BG_BOTTOM, DOCK_BG_BOTTOM},
        {&DOCK_BORDER, DOCK_BORDER},
        {&DOCK_OUTER_HALO, DOCK_OUTER_HALO},
        {&DOCK_ICON_INACTIVE, DOCK_ICON_INACTIVE},
        {&DOCK_ICON_HOVER, DOCK_ICON_HOVER},
        {&DOCK_HOVER_CIRCLE, DOCK_HOVER_CIRCLE},
        {&DOCK_CIRCLE_TOP, DOCK_CIRCLE_TOP},
        {&DOCK_CIRCLE_BOTTOM, DOCK_CIRCLE_BOTTOM},
        {&DOCK_CIRCLE_INNER_RING, DOCK_CIRCLE_INNER_RING},
        {&DOCK_CIRCLE_RING, DOCK_CIRCLE_RING},
        {&DOCK_ICON_ACTIVE, DOCK_ICON_ACTIVE},
        {&ACCENT_PRIMARY, ACCENT_PRIMARY},
        {&ACCENT_HOVER, ACCENT_HOVER},
        {&ACCENT_PRESSED, ACCENT_PRESSED},
        {&ACCENT_SOFT_BG, ACCENT_SOFT_BG},
        {&ACCENT_TEXT, ACCENT_TEXT},
        {&TEXT_ON_ACCENT, TEXT_ON_ACCENT},
        {&CHART_CPU_LINE, CHART_CPU_LINE},
        {&CHART_RAM_LINE, CHART_RAM_LINE},
        {&CHART_GRID_LINE, CHART_GRID_LINE},
        {&RING_TRACK_BG, RING_TRACK_BG},
        {&RING_ACTIVE_END, RING_ACTIVE_END},
        {&TEXT_PRIMARY, TEXT_PRIMARY},
        {&TEXT_SECONDARY, TEXT_SECONDARY},
        {&TEXT_MUTED, TEXT_MUTED},
        {&BTN_PRIMARY_TOP, BTN_PRIMARY_TOP},
        {&BTN_PRIMARY_BOTTOM, BTN_PRIMARY_BOTTOM},
        {&BTN_PRIMARY_HOVER_TOP, BTN_PRIMARY_HOVER_TOP},
        {&BTN_PRIMARY_HOVER_BOTTOM, BTN_PRIMARY_HOVER_BOTTOM},
        {&BTN_PRIMARY_PRESSED_TOP, BTN_PRIMARY_PRESSED_TOP},
        {&BTN_PRIMARY_PRESSED_BOTTOM, BTN_PRIMARY_PRESSED_BOTTOM},
        {&BTN_PRIMARY_BG, BTN_PRIMARY_BG},
        {&BTN_PRIMARY_HOVER, BTN_PRIMARY_HOVER},
        {&BTN_PRIMARY_TEXT, BTN_PRIMARY_TEXT},
        {&BTN_SEC_BG, BTN_SEC_BG},
        {&BTN_SEC_HOVER_BG, BTN_SEC_HOVER_BG},
        {&BTN_SEC_BORDER, BTN_SEC_BORDER},
        {&BTN_SEC_TEXT, BTN_SEC_TEXT},
        {&BTN_SECONDARY_BG, BTN_SECONDARY_BG},
        {&BTN_SECONDARY_HOVER, BTN_SECONDARY_HOVER},
        {&STATUS_OK_BG, STATUS_OK_BG},
        {&STATUS_OK, STATUS_OK},
        {&STATUS_WARN_BG, STATUS_WARN_BG},
        {&STATUS_WARN, STATUS_WARN},
        {&STATUS_ERROR_BG, STATUS_ERROR_BG},
        {&STATUS_ERROR, STATUS_ERROR},
        {&TOAST_BG_TOP, TOAST_BG_TOP},
        {&TOAST_BG_BOTTOM, TOAST_BG_BOTTOM},
        {&TOAST_BORDER, TOAST_BORDER},
        {&TOAST_SPINNER_TRACK, TOAST_SPINNER_TRACK},
        {&TOAST_SPINNER_ARC, TOAST_SPINNER_ARC},
        {&TOAST_OFF_BG, TOAST_OFF_BG},
        {&TOAST_OFF_ICON, TOAST_OFF_ICON},
        {&SIDEBAR_BG_TOP, SIDEBAR_BG_TOP},
        {&SIDEBAR_BG_BOTTOM, SIDEBAR_BG_BOTTOM},
        {&SIDEBAR_BORDER, SIDEBAR_BORDER},
        {&SIDEBAR_MINI_BG, SIDEBAR_MINI_BG},
        {&SIDEBAR_LABEL, SIDEBAR_LABEL},
        {&SUBTAB_DIVIDER, SUBTAB_DIVIDER},
        {&CARD_HOVER_BORDER, CARD_HOVER_BORDER},
        {&TOGGLE_OFF_TRACK, TOGGLE_OFF_TRACK},
        {&RISK_SAFE_ICON, RISK_SAFE_ICON},
        {&RISK_WARN_ICON, RISK_WARN_ICON},
        {&EMU_DISCONNECTED_BG, EMU_DISCONNECTED_BG},
        {&EMU_DISCONNECTED_DOT, EMU_DISCONNECTED_DOT},
        {&SIDEBAR_ACTIVE_TOP, SIDEBAR_ACTIVE_TOP},
        {&SIDEBAR_ACTIVE_BOT, SIDEBAR_ACTIVE_BOT},
        {&SIDEBAR_ACCENT_BAR, SIDEBAR_ACCENT_BAR},
        {&SIDEBAR_ACTIVE_ICON, SIDEBAR_ACTIVE_ICON},
        {&SIDEBAR_ACTIVE_TEXT, SIDEBAR_ACTIVE_TEXT},
        {&SIDEBAR_COUNT_TEXT, SIDEBAR_COUNT_TEXT},
        {&SIDEBAR_MUTED_COUNT, SIDEBAR_MUTED_COUNT},
        {&SIDEBAR_PROGRESS_TRACK, SIDEBAR_PROGRESS_TRACK},
        {&HEADER_TITLE_DEEP, HEADER_TITLE_DEEP},
        {&HEADER_PILL_BG, HEADER_PILL_BG},
        {&HEADER_PILL_BORDER, HEADER_PILL_BORDER},
        {&HEADER_PILL_TEXT, HEADER_PILL_TEXT},
        {&HEADER_SUBTITLE, HEADER_SUBTITLE},
        {&CARD_OFF_TOP, CARD_OFF_TOP},
        {&CARD_OFF_BOT, CARD_OFF_BOT},
        {&CARD_OFF_BORDER, CARD_OFF_BORDER},
        {&CARD_OFF_HOVER_BORDER, CARD_OFF_HOVER_BORDER},
        {&CARD_OFF_ICON_BG, CARD_OFF_ICON_BG},
        {&CARD_OFF_ICON_STROKE, CARD_OFF_ICON_STROKE},
        {&CARD_ON_TOP, CARD_ON_TOP},
        {&CARD_ON_BOT, CARD_ON_BOT},
        {&CARD_ON_BORDER, CARD_ON_BORDER},
        {&CARD_ON_ICON_BG, CARD_ON_ICON_BG},
        {&CARD_ON_ICON_STROKE, CARD_ON_ICON_STROKE},
        {&CARD_ON_LABEL, CARD_ON_LABEL},
        {&CARD_REBOOT_LABEL, CARD_REBOOT_LABEL},
        {&TOGGLE_OFF_BG, TOGGLE_OFF_BG},
        {&TOGGLE_OFF_BORDER, TOGGLE_OFF_BORDER},
        {&TOGGLE_ON_TOP, TOGGLE_ON_TOP},
        {&TOGGLE_ON_BOT, TOGGLE_ON_BOT},
        {&DANGER_BTN_BG, DANGER_BTN_BG},
        {&DANGER_BTN_BORDER, DANGER_BTN_BORDER},
        {&DANGER_BTN_TEXT, DANGER_BTN_TEXT},
        {&DANGER_HOVER_BORDER, DANGER_HOVER_BORDER},
        {&VIEWPORT_FADE_COLOR, VIEWPORT_FADE_COLOR},
        {&ROW_DIVIDER, ROW_DIVIDER},
        {&ROW_HOVER, ROW_HOVER},
        {&ROW_CHILD_BG, ROW_CHILD_BG},
        {&SEG_WRAP_BG, SEG_WRAP_BG},
        {&SEG_ACTIVE_BORDER, SEG_ACTIVE_BORDER},
        {&BADGE_GOOGLE_BG, BADGE_GOOGLE_BG},
        {&BADGE_SYS_BG, BADGE_SYS_BG},
        {&BADGE_SYS_TEXT, BADGE_SYS_TEXT},
        {&BADGE_DISABLED_BG, BADGE_DISABLED_BG},
        {&BADGE_DISABLED_TEXT, BADGE_DISABLED_TEXT},
        {&BTN_OK_BORDER, BTN_OK_BORDER},
        {&BTN_DANGER_SOFT_BG, BTN_DANGER_SOFT_BG},
        {&BTN_DANGER_SOFT_BORDER, BTN_DANGER_SOFT_BORDER},
        {&TITLEBAR_BRAND_TEXT, TITLEBAR_BRAND_TEXT},
        {&TITLEBAR_VER_BG, TITLEBAR_VER_BG},
        {&TITLEBAR_VER_BORDER, TITLEBAR_VER_BORDER},
        {&TITLEBAR_VER_TEXT, TITLEBAR_VER_TEXT},
        {&WINBTN_MIN_BG, WINBTN_MIN_BG},
        {&WINBTN_MIN_BORDER, WINBTN_MIN_BORDER},
        {&WINBTN_MIN_ICON, WINBTN_MIN_ICON},
        {&WINBTN_MIN_HOVER_BG, WINBTN_MIN_HOVER_BG},
        {&WINBTN_MIN_HOVER_BORDER, WINBTN_MIN_HOVER_BORDER},
        {&WINBTN_MIN_HOVER_ICON, WINBTN_MIN_HOVER_ICON},
        {&WINBTN_CLOSE_BG, WINBTN_CLOSE_BG},
        {&WINBTN_CLOSE_BORDER, WINBTN_CLOSE_BORDER},
        {&WINBTN_CLOSE_ICON, WINBTN_CLOSE_ICON},
        {&WINBTN_CLOSE_HOVER_TOP, WINBTN_CLOSE_HOVER_TOP},
        {&WINBTN_CLOSE_HOVER_BOT, WINBTN_CLOSE_HOVER_BOT},
        {&SIDEBAR_ACTIVE_DOT, SIDEBAR_ACTIVE_DOT},
        {&TITLE_GENZ, TITLE_GENZ},
        {&PILL_HW_BORDER, PILL_HW_BORDER},
        {&PILL_HW_TEXT, PILL_HW_TEXT},
        {&CARD_BENTO_OFF_HOVER, CARD_BENTO_OFF_HOVER},
        {&CARD_BENTO_OFF_HOVER_BORDER, CARD_BENTO_OFF_HOVER_BORDER},
        {&CARD_BENTO_ON_TOP, CARD_BENTO_ON_TOP},
        {&CARD_BENTO_ON_BOT, CARD_BENTO_ON_BOT},
        {&CARD_BENTO_ON_BORDER, CARD_BENTO_ON_BORDER},
        {&CARD_BENTO_TITLE, CARD_BENTO_TITLE},
        {&CARD_BENTO_DESC, CARD_BENTO_DESC},
        {&PILL_SAFE_BG, PILL_SAFE_BG},
        {&ON_DOT_TEXT, ON_DOT_TEXT},
        {&TOGGLE_ON_DEEP_BOT, TOGGLE_ON_DEEP_BOT},
        {&TURBO_ACTIVE_BG_BOT, TURBO_ACTIVE_BG_BOT},
        {&TURBO_STOP_BG, TURBO_STOP_BG},
        {&TURBO_STOP_BORDER, TURBO_STOP_BORDER},
        {&TURBO_STOP_HOVER_BG, TURBO_STOP_HOVER_BG},
        {&TURBO_STOP_TEXT, TURBO_STOP_TEXT},
        {&TURBO_RAM_HIGH, TURBO_RAM_HIGH},
        {&TURBO_RAM_WARN_TEXT, TURBO_RAM_WARN_TEXT},
        {&TURBO_STATUS_NOTE, TURBO_STATUS_NOTE},
        {&TURBO_READY_PILL_BG, TURBO_READY_PILL_BG},
        {&TURBO_READY_PILL_TEXT, TURBO_READY_PILL_TEXT},
        {&TURBO_ON_PILL_BG, TURBO_ON_PILL_BG},
        {&TURBO_PURGE_TOP, TURBO_PURGE_TOP},
        {&TURBO_PURGE_BOT, TURBO_PURGE_BOT},
        {&TURBO_PURGE_HOVER_TOP, TURBO_PURGE_HOVER_TOP},
        {&TURBO_PURGE_HOVER_BOT, TURBO_PURGE_HOVER_BOT},
        {&TURBO_DOT_READY, TURBO_DOT_READY},
        {&TURBO_DOT_ACTIVE, TURBO_DOT_ACTIVE},
        {&TURBO_DOT_HALO, TURBO_DOT_HALO},
        {&TURBO_CARD_BOT, TURBO_CARD_BOT},
        {&TURBO_DIVIDER, TURBO_DIVIDER},
        {&TURBO_CARD_ACTIVE_BORDER, TURBO_CARD_ACTIVE_BORDER},
        {&TURBO_OUTER_ARC, TURBO_OUTER_ARC},
        {&TURBO_OUTER_ARC_SOFT, TURBO_OUTER_ARC_SOFT},
        {&TURBO_ARC_BLUE_START, TURBO_ARC_BLUE_START},
        {&TURBO_ARC_CYAN_END, TURBO_ARC_CYAN_END},
        {&TURBO_ARC_ON_START, TURBO_ARC_ON_START},
        {&TURBO_ARC_ON_END, TURBO_ARC_ON_END},
        {&TURBO_ARC_WARN_START, TURBO_ARC_WARN_START},
        {&TURBO_ARC_WARN_END, TURBO_ARC_WARN_END},
        {&TURBO_ARC_TRACK, TURBO_ARC_TRACK},
        {&TURBO_ARC_TIP_DOT, TURBO_ARC_TIP_DOT},
        {&TURBO_TICK_INACTIVE, TURBO_TICK_INACTIVE},
        {&TURBO_TICK_ACTIVE, TURBO_TICK_ACTIVE},
        {&TURBO_TICK_ACTIVE_ON, TURBO_TICK_ACTIVE_ON},
        {&TURBO_TICK_WARN, TURBO_TICK_WARN},
        {&TURBO_HALO_INNER, TURBO_HALO_INNER},
        {&TURBO_HALO_MID, TURBO_HALO_MID},
        {&TURBO_HALO_OUTER, TURBO_HALO_OUTER},
        {&TURBO_ORB_WHITE_RING, TURBO_ORB_WHITE_RING},
        {&TURBO_ORB_BLUE_CENTER, TURBO_ORB_BLUE_CENTER},
        {&TURBO_ORB_BLUE_EDGE, TURBO_ORB_BLUE_EDGE},
        {&TURBO_ORB_BLUE_HOVER_CENTER, TURBO_ORB_BLUE_HOVER_CENTER},
        {&TURBO_ORB_BLUE_HOVER_EDGE, TURBO_ORB_BLUE_HOVER_EDGE},
        {&TURBO_ORB_CORAL_CENTER, TURBO_ORB_CORAL_CENTER},
        {&TURBO_ORB_CORAL_EDGE, TURBO_ORB_CORAL_EDGE},
        {&TURBO_FEAT_BORDER, TURBO_FEAT_BORDER},
        {&TURBO_FEAT_HOVER_BG, TURBO_FEAT_HOVER_BG},
        {&TURBO_FEAT_ICON_BG, TURBO_FEAT_ICON_BG},
        {&TURBO_PILL_NEUTRAL_BG, TURBO_PILL_NEUTRAL_BG},
        {&TURBO_PILL_NEUTRAL_TEXT, TURBO_PILL_NEUTRAL_TEXT},
        {&TURBO_BANNER_BORDER, TURBO_BANNER_BORDER},
        {&TURBO_PRO_CARD_TOP, TURBO_PRO_CARD_TOP},
        {&TURBO_PRO_CARD_BOT, TURBO_PRO_CARD_BOT},
        {&TURBO_CARD_TOP_HIGHLIGHT, TURBO_CARD_TOP_HIGHLIGHT},
        {&TURBO_SEG_DOT_CYAN, TURBO_SEG_DOT_CYAN},
        {&TURBO_SEG_DOT_BLUE, TURBO_SEG_DOT_BLUE},
        {&TURBO_ORB_GLASS_RING, TURBO_ORB_GLASS_RING},
        {&TURBO_ORB_SPECULAR_RING, TURBO_ORB_SPECULAR_RING},
        {&TURBO_ORB_PRO_CENTER, TURBO_ORB_PRO_CENTER},
        {&TURBO_ORB_PRO_EDGE, TURBO_ORB_PRO_EDGE},
        {&TURBO_ORB_PRO_HOVER_CENTER, TURBO_ORB_PRO_HOVER_CENTER},
        {&TURBO_ORB_PRO_HOVER_EDGE, TURBO_ORB_PRO_HOVER_EDGE},
        {&TURBO_ORB_TOP_SHEEN, TURBO_ORB_TOP_SHEEN},
        {&TURBO_RAM_LABEL, TURBO_RAM_LABEL},
        {&TURBO_RAM_PILL_OK_BG, TURBO_RAM_PILL_OK_BG},
        {&TURBO_RAM_PILL_OK_TEXT, TURBO_RAM_PILL_OK_TEXT},
        {&TURBO_RAM_PILL_WARN_BG, TURBO_RAM_PILL_WARN_BG},
        {&TURBO_RAM_PILL_WARN_TEXT, TURBO_RAM_PILL_WARN_TEXT},
        {&TURBO_RAM_PILL_ON_BG, TURBO_RAM_PILL_ON_BG},
        {&TURBO_RAM_PILL_ON_TEXT, TURBO_RAM_PILL_ON_TEXT},
        {&TURBO_RETICLE_DASH, TURBO_RETICLE_DASH},
        {&TURBO_RETICLE_TICK, TURBO_RETICLE_TICK},
        {&TURBO_ORBIT_MAIN, TURBO_ORBIT_MAIN},
        {&TURBO_ORBIT_SUB, TURBO_ORBIT_SUB},
        {&TURBO_ARC_WARN_ROSE_END, TURBO_ARC_WARN_ROSE_END},
        {&TURBO_BEZEL_TOP, TURBO_BEZEL_TOP},
        {&TURBO_BEZEL_BOT, TURBO_BEZEL_BOT},
        {&TURBO_BEZEL_BORDER, TURBO_BEZEL_BORDER},
        {&TURBO_ORB_P19_CENTER, TURBO_ORB_P19_CENTER},
        {&TURBO_ORB_P19_EDGE, TURBO_ORB_P19_EDGE},
        {&TURBO_ORB_SPECULAR_ARC, TURBO_ORB_SPECULAR_ARC},
        {&TURBO_ORB_SUBLABEL, TURBO_ORB_SUBLABEL},
        {&TURBO_TELEM_BG, TURBO_TELEM_BG},
        {&TURBO_TELEM_LABEL, TURBO_TELEM_LABEL},
        {&TURBO_TELEM_DOT_RAM, TURBO_TELEM_DOT_RAM},
        {&TURBO_TELEM_DOT_PING, TURBO_TELEM_DOT_PING},
        {&TURBO_TELEM_DOT_SAFE, TURBO_TELEM_DOT_SAFE},
        {&TURBO_RAIL_ON, TURBO_RAIL_ON},
        {&TURBO_RAIL_OFF, TURBO_RAIL_OFF},
        {&TURBO_ICONBOX_ON_TOP, TURBO_ICONBOX_ON_TOP},
        {&TURBO_ICONBOX_ON_BOT, TURBO_ICONBOX_ON_BOT},
        {&TURBO_ICONBOX_ON_BORDER, TURBO_ICONBOX_ON_BORDER},
        {&TURBO_ICONBOX_OFF_BG, TURBO_ICONBOX_OFF_BG},
        {&TURBO_ICONBOX_OFF_BORDER, TURBO_ICONBOX_OFF_BORDER},
        {&TURBO_BTN_TOP_SHEEN, TURBO_BTN_TOP_SHEEN},
        {&TURBO_HEADER_PILL_BORDER, TURBO_HEADER_PILL_BORDER},
        {&TURBO_HUD_HALO_CENTER, TURBO_HUD_HALO_CENTER},
        {&TURBO_HUD_HALO_EDGE, TURBO_HUD_HALO_EDGE},
        {&TURBO_SEG48_OFF_START, TURBO_SEG48_OFF_START},
        {&TURBO_SEG48_OFF_END, TURBO_SEG48_OFF_END},
        {&TURBO_SEG48_ON_START, TURBO_SEG48_ON_START},
        {&TURBO_SEG48_ON_END, TURBO_SEG48_ON_END},
        {&TURBO_SEG48_INACTIVE, TURBO_SEG48_INACTIVE},
        {&TURBO_ORBIT_SWEEP_OFF, TURBO_ORBIT_SWEEP_OFF},
        {&TURBO_ORBIT_SWEEP_ON, TURBO_ORBIT_SWEEP_ON},
        {&TURBO_PILL_HIGH85_BG, TURBO_PILL_HIGH85_BG},
        {&TURBO_PILL_HIGH85_TEXT, TURBO_PILL_HIGH85_TEXT},
        {&TURBO_BEZEL20_TOP, TURBO_BEZEL20_TOP},
        {&TURBO_BEZEL20_BOT, TURBO_BEZEL20_BOT},
        {&TURBO_BEZEL20_BORDER, TURBO_BEZEL20_BORDER},
        {&TURBO_CERAMIC_TOP, TURBO_CERAMIC_TOP},
        {&TURBO_CERAMIC_BOT, TURBO_CERAMIC_BOT},
        {&TURBO_CERAMIC_HOVER_TOP, TURBO_CERAMIC_HOVER_TOP},
        {&TURBO_CERAMIC_HOVER_BOT, TURBO_CERAMIC_HOVER_BOT},
        {&TURBO_CERAMIC_BORDER, TURBO_CERAMIC_BORDER},
        {&TURBO_CERAMIC_BORDER_HOVER, TURBO_CERAMIC_BORDER_HOVER},
        {&TURBO_CERAMIC_BOLT, TURBO_CERAMIC_BOLT},
        {&TURBO_CERAMIC_SUBTEXT, TURBO_CERAMIC_SUBTEXT},
        {&TURBO_CERAMIC_MAINTEXT, TURBO_CERAMIC_MAINTEXT},
        {&TURBO_ACTIVE_CORE_CENTER, TURBO_ACTIVE_CORE_CENTER},
        {&TURBO_ACTIVE_CORE_EDGE, TURBO_ACTIVE_CORE_EDGE},
        {&TURBO_STRIP_BG, TURBO_STRIP_BG},
        {&TURBO_STRIP_DIVIDER, TURBO_STRIP_DIVIDER},
        {&TURBO_STRIP_VAL_RAM, TURBO_STRIP_VAL_RAM},
        {&TURBO_STRIP_VAL_PING, TURBO_STRIP_VAL_PING},
        {&TURBO_STRIP_VAL_CORE, TURBO_STRIP_VAL_CORE},
        {&TURBO_LED_OFF_DOT, TURBO_LED_OFF_DOT},
        {&TURBO_LED_OFF_TEXT, TURBO_LED_OFF_TEXT},
        {&TURBO_LED_ON_DOT, TURBO_LED_ON_DOT},
        {&TURBO_LED_ON_TEXT, TURBO_LED_ON_TEXT},
        {&TURBO_CARD20_BORDER, TURBO_CARD20_BORDER},
        {&TURBO_CARD20_HOVER_BORDER, TURBO_CARD20_HOVER_BORDER},
        {&TURBO_RAIL20_ON, TURBO_RAIL20_ON},
        {&TURBO_PURGE_ICE_TOP, TURBO_PURGE_ICE_TOP},
        {&TURBO_PURGE_ICE_BOT, TURBO_PURGE_ICE_BOT},
        {&TURBO_PURGE_ICE_BORDER, TURBO_PURGE_ICE_BORDER},
        {&TURBO_PURGE_ICE_SHEEN, TURBO_PURGE_ICE_SHEEN},
        {&TURBO_PURGE_ICE_TEXT, TURBO_PURGE_ICE_TEXT},
        {&TURBO_PURGE_ICE_ICON, TURBO_PURGE_ICE_ICON},
        {&TURBO_PURGE_ICE_HOVER_TOP, TURBO_PURGE_ICE_HOVER_TOP},
        {&TURBO_PURGE_ICE_HOVER_BOT, TURBO_PURGE_ICE_HOVER_BOT},
        {&TURBO_PURGE_ICE_HOVER_BORDER, TURBO_PURGE_ICE_HOVER_BORDER},
        {&TURBO_PURGE_ICE_HOVER_TEXT, TURBO_PURGE_ICE_HOVER_TEXT},
        {&TURBO_PURGE_ICE_PRESSED_BG, TURBO_PURGE_ICE_PRESSED_BG},
        {&TURBO_PURGE_ICE_PRESSED_BORDER, TURBO_PURGE_ICE_PRESSED_BORDER},
        {&TURBO_REFRESH_TEXT, TURBO_REFRESH_TEXT},
        {&RISK_SAFE_BG, RISK_SAFE_BG},
        {&RISK_SAFE_TEXT, RISK_SAFE_TEXT},
        {&RISK_WARN_BG, RISK_WARN_BG},
        {&RISK_WARN_TEXT, RISK_WARN_TEXT},
        {&RISK_DANGER_BG, RISK_DANGER_BG},
        {&RISK_DANGER_TEXT, RISK_DANGER_TEXT},
        {&RISK_DANGER_BORDER, RISK_DANGER_BORDER},
        {&DNS_PING_FAST_BG, DNS_PING_FAST_BG},
        {&DNS_PING_FAST_TEXT, DNS_PING_FAST_TEXT},
        {&DNS_PING_MED_BG, DNS_PING_MED_BG},
        {&DNS_PING_MED_TEXT, DNS_PING_MED_TEXT},
        {&DNS_PING_SLOW_BG, DNS_PING_SLOW_BG},
        {&DNS_PING_SLOW_TEXT, DNS_PING_SLOW_TEXT},
        {&VSS_BADGE_BG, VSS_BADGE_BG},
        {&VSS_BADGE_BORDER, VSS_BADGE_BORDER},
        {&VSS_BADGE_TEXT, VSS_BADGE_TEXT},
        {&CHECKBOX_CHECKED_BG, CHECKBOX_CHECKED_BG},
        {&CHECKBOX_BORDER, CHECKBOX_BORDER},
        {&TABLE_HEADER_BG, TABLE_HEADER_BG},
        {&HOME_GRAPH_LINE, HOME_GRAPH_LINE},
        {&HOME_GRAPH_FILL_TOP, HOME_GRAPH_FILL_TOP},
        {&HOME_GRAPH_FILL_BOT, HOME_GRAPH_FILL_BOT},
        {&HOME_GRAPH_GRID, HOME_GRAPH_GRID},
        {&DISK_SEG_SYSTEM, DISK_SEG_SYSTEM},
        {&DISK_SEG_APPS, DISK_SEG_APPS},
        {&DISK_SEG_USER, DISK_SEG_USER},
        {&DISK_SEG_JUNK, DISK_SEG_JUNK},
        {&DISK_SEG_FREE, DISK_SEG_FREE},
        {&DISP_PREVIEW_BG, DISP_PREVIEW_BG},
        {&DISP_PREVIEW_CHECKER, DISP_PREVIEW_CHECKER},
        {&DISP_PREVIEW_BEZEL, DISP_PREVIEW_BEZEL},
        {&DISP_PREVIEW_FRAME_BG, DISP_PREVIEW_FRAME_BG},
        {&DISP_PREVIEW_FRAME_BORDER, DISP_PREVIEW_FRAME_BORDER},
        {&DISP_SLIDER_TRACK, DISP_SLIDER_TRACK},
        {&DISP_SLIDER_FILL, DISP_SLIDER_FILL},
        {&PART_OS_BG, PART_OS_BG},
        {&PART_OS_BORDER, PART_OS_BORDER},
        {&PART_OS_FILL, PART_OS_FILL},
        {&PART_DATA_BG, PART_DATA_BG},
        {&PART_DATA_BORDER, PART_DATA_BORDER},
        {&PART_DATA_FILL, PART_DATA_FILL},
        {&PART_EFI_BG, PART_EFI_BG},
        {&PART_EFI_BORDER, PART_EFI_BORDER},
        {&PART_EFI_FILL, PART_EFI_FILL},
        {&PART_UNALLOC_BG, PART_UNALLOC_BG},
        {&PART_UNALLOC_BORDER, PART_UNALLOC_BORDER},
        {&PART_PENDING_BG, PART_PENDING_BG},
        {&PART_PENDING_BORDER, PART_PENDING_BORDER},
        {&PRIMARY_BTN_END_CYAN, PRIMARY_BTN_END_CYAN},
        {&LOG_BG, LOG_BG},
        {&LOG_BORDER, LOG_BORDER},
        {&LOG_TEXT, LOG_TEXT},
        {&LOG_ERR_TEXT, LOG_ERR_TEXT},
        {&LOG_OK_TEXT, LOG_OK_TEXT},
        {&TECH_BRACKET_IDLE, TECH_BRACKET_IDLE},
        {&TECH_BRACKET_ACTIVE, TECH_BRACKET_ACTIVE},
        {&BLUEPRINT_DOT, BLUEPRINT_DOT},
        {&VERTICAL_BAR_ACTIVE, VERTICAL_BAR_ACTIVE},
        {&MODULE_NUM_TEXT, MODULE_NUM_TEXT},
        {&OD_RING_START, OD_RING_START},
        {&OD_RING_END, OD_RING_END},
        {&OD_RING_ON_START, OD_RING_ON_START},
        {&OD_RING_ON_END, OD_RING_ON_END},
        {&OD_BEZEL_TOP, OD_BEZEL_TOP},
        {&OD_BEZEL_BOT, OD_BEZEL_BOT},
        {&OD_CORE_IDLE_TOP, OD_CORE_IDLE_TOP},
        {&OD_CORE_IDLE_BOT, OD_CORE_IDLE_BOT},
        {&OD_CORE_IDLE_BORDER, OD_CORE_IDLE_BORDER},
        {&OD_CORE_ON_TOP, OD_CORE_ON_TOP},
        {&OD_CORE_ON_BOT, OD_CORE_ON_BOT},
        {&OD_CORE_ON_BORDER, OD_CORE_ON_BORDER},
        {&OD_CORE_STOP_TOP, OD_CORE_STOP_TOP},
        {&OD_CORE_STOP_BOT, OD_CORE_STOP_BOT},
        {&OD_TURBINE_IDLE, OD_TURBINE_IDLE},
        {&DNS_CUSTOM_BG, DNS_CUSTOM_BG},
        {&DNS_CUSTOM_TEAL, DNS_CUSTOM_TEAL},
        {&DNS_CUSTOM_LIGHT, DNS_CUSTOM_LIGHT},
        {&CLEAN_FREED_BLUE, CLEAN_FREED_BLUE},
        {&CLEAN_GAIN_GREEN, CLEAN_GAIN_GREEN},
        {&CLEAN_BAR_USED, CLEAN_BAR_USED},
        {&CLEAN_BAR_FREE, CLEAN_BAR_FREE},
        {&DANGER_SOFT_BORDER, DANGER_SOFT_BORDER},
        {&DANGER_TEXT, DANGER_TEXT},
        {&DANGER_SOFT_BG, DANGER_SOFT_BG},
        {&POWER_SEL_BG, POWER_SEL_BG},
        {&EMU_BOOT_LOCK_BG, EMU_BOOT_LOCK_BG},
        {&EMU_BOOT_LOCK_BORDER, EMU_BOOT_LOCK_BORDER},
        {&EMU_BOOT_LOCK_TEXT, EMU_BOOT_LOCK_TEXT},
        {&EMU_ROOT_BADGE_BG, EMU_ROOT_BADGE_BG},
        {&EMU_ROOT_BADGE_TEXT, EMU_ROOT_BADGE_TEXT},
        {&OD29_HALO_CENTER, OD29_HALO_CENTER},
        {&OD29_HALO_EDGE, OD29_HALO_EDGE},
        {&OD29_CAL_RING, OD29_CAL_RING},
        {&OD29_ORBIT_TRACK, OD29_ORBIT_TRACK},
        {&OD29_ORBIT_ARC_OFF, OD29_ORBIT_ARC_OFF},
        {&OD29_ORBIT_ARC_ON, OD29_ORBIT_ARC_ON},
        {&OD29_RAM_TRACK, OD29_RAM_TRACK},
        {&OD29_RAM_ARC_OFF_START, OD29_RAM_ARC_OFF_START},
        {&OD29_RAM_ARC_OFF_END, OD29_RAM_ARC_OFF_END},
        {&OD29_RAM_ARC_ON_START, OD29_RAM_ARC_ON_START},
        {&OD29_RAM_ARC_ON_END, OD29_RAM_ARC_ON_END},
        {&OD29_RAM_LABEL, OD29_RAM_LABEL},
        {&OD29_RAM_LABEL_HIGH, OD29_RAM_LABEL_HIGH},
        {&OD29_BEZEL_TOP, OD29_BEZEL_TOP},
        {&OD29_BEZEL_BOT, OD29_BEZEL_BOT},
        {&OD29_BEZEL_BORDER, OD29_BEZEL_BORDER},
        {&OD29_CORE_READY_TOP, OD29_CORE_READY_TOP},
        {&OD29_CORE_READY_BOT, OD29_CORE_READY_BOT},
        {&OD29_CORE_READY_HOVER_TOP, OD29_CORE_READY_HOVER_TOP},
        {&OD29_CORE_READY_HOVER_BOT, OD29_CORE_READY_HOVER_BOT},
        {&OD29_CORE_INNER_RIM_OFF, OD29_CORE_INNER_RIM_OFF},
        {&OD29_CORE_SUBTEXT, OD29_CORE_SUBTEXT},
        {&OD29_CORE_ON_TOP, OD29_CORE_ON_TOP},
        {&OD29_CORE_ON_BOT, OD29_CORE_ON_BOT},
        {&OD29_CORE_INNER_RIM_ON, OD29_CORE_INNER_RIM_ON},
        {&OD29_CORE_STOP_TOP, OD29_CORE_STOP_TOP},
        {&OD29_CORE_STOP_BOT, OD29_CORE_STOP_BOT},
        {&OD29_TELEM_BG, OD29_TELEM_BG},
        {&OD29_TELEM_BORDER, OD29_TELEM_BORDER},
        {&OD29_WARN_PILL_BG, OD29_WARN_PILL_BG},
        {&OD29_WARN_PILL_TEXT, OD29_WARN_PILL_TEXT},
        {&TOAST29_BG, TOAST29_BG},
        {&TOAST29_BORDER, TOAST29_BORDER},
        {&TOAST29_OK, TOAST29_OK},
        {&TOAST29_INFO, TOAST29_INFO},
        {&TOAST29_WARN, TOAST29_WARN},
        {&TOAST29_ERROR, TOAST29_ERROR},
        {&TOAST29_TITLE, TOAST29_TITLE},
        {&TOAST29_SUBTITLE, TOAST29_SUBTITLE},
        {&TOAST29_PROGRESS_TRACK, TOAST29_PROGRESS_TRACK},
        {&TOAST29_PROGRESS_ACCENT, TOAST29_PROGRESS_ACCENT},
        {&OD31_HALO_OFF_CENTER, OD31_HALO_OFF_CENTER},
        {&OD31_HALO_OFF_EDGE, OD31_HALO_OFF_EDGE},
        {&OD31_HALO_ON_CENTER, OD31_HALO_ON_CENTER},
        {&OD31_HALO_ON_EDGE, OD31_HALO_ON_EDGE},
        {&OD31_AXIS_RING, OD31_AXIS_RING},
        {&OD31_SIGHT_TICK, OD31_SIGHT_TICK},
        {&OD31_TICK_MAJOR_OFF, OD31_TICK_MAJOR_OFF},
        {&OD31_TICK_MAJOR_ON, OD31_TICK_MAJOR_ON},
        {&OD31_TICK_MINOR, OD31_TICK_MINOR},
        {&OD31_RAM_GROOVE, OD31_RAM_GROOVE},
        {&OD31_RAM_GROOVE_RIM, OD31_RAM_GROOVE_RIM},
        {&OD31_RAM_OFF_S0, OD31_RAM_OFF_S0},
        {&OD31_RAM_OFF_S1, OD31_RAM_OFF_S1},
        {&OD31_RAM_OFF_S2, OD31_RAM_OFF_S2},
        {&OD31_RAM_ON_S0, OD31_RAM_ON_S0},
        {&OD31_RAM_ON_S1, OD31_RAM_ON_S1},
        {&OD31_RAM_ON_S2, OD31_RAM_ON_S2},
        {&OD31_RAM_TIP_HALO_OFF, OD31_RAM_TIP_HALO_OFF},
        {&OD31_RAM_TIP_HALO_ON, OD31_RAM_TIP_HALO_ON},
        {&OD31_RAM_TIP_RING, OD31_RAM_TIP_RING},
        {&OD31_RAM_PILL_BG, OD31_RAM_PILL_BG},
        {&OD31_RAM_PILL_TEXT, OD31_RAM_PILL_TEXT},
        {&OD31_RAM_PILL_WARN_BD, OD31_RAM_PILL_WARN_BD},
        {&OD31_ORBIT_OUT_OFF, OD31_ORBIT_OUT_OFF},
        {&OD31_ORBIT_OUT_ON, OD31_ORBIT_OUT_ON},
        {&OD31_ORBIT_IN_ARC, OD31_ORBIT_IN_ARC},
        {&OD31_ORBIT_IN_DOT, OD31_ORBIT_IN_DOT},
        {&OD31_BEZEL_S0, OD31_BEZEL_S0},
        {&OD31_BEZEL_S1, OD31_BEZEL_S1},
        {&OD31_BEZEL_S2, OD31_BEZEL_S2},
        {&OD31_BEZEL_BORDER, OD31_BEZEL_BORDER},
        {&OD31_PLASMA_OFF_S0, OD31_PLASMA_OFF_S0},
        {&OD31_PLASMA_OFF_S1, OD31_PLASMA_OFF_S1},
        {&OD31_PLASMA_HOV_S0, OD31_PLASMA_HOV_S0},
        {&OD31_PLASMA_HOV_S1, OD31_PLASMA_HOV_S1},
        {&OD31_PLASMA_ON_S0, OD31_PLASMA_ON_S0},
        {&OD31_PLASMA_ON_S1, OD31_PLASMA_ON_S1},
        {&OD31_PLASMA_ON_HALO, OD31_PLASMA_ON_HALO},
        {&OD31_PLASMA_STOP, OD31_PLASMA_STOP},
        {&OD31_CORE_OFF_C0, OD31_CORE_OFF_C0},
        {&OD31_CORE_OFF_C1, OD31_CORE_OFF_C1},
        {&OD31_CORE_OFF_C2, OD31_CORE_OFF_C2},
        {&OD31_CORE_HOV_C0, OD31_CORE_HOV_C0},
        {&OD31_CORE_HOV_C1, OD31_CORE_HOV_C1},
        {&OD31_CORE_HOV_C2, OD31_CORE_HOV_C2},
        {&OD31_CORE_ON_C0, OD31_CORE_ON_C0},
        {&OD31_CORE_ON_C1, OD31_CORE_ON_C1},
        {&OD31_CORE_ON_C2, OD31_CORE_ON_C2},
        {&OD31_CORE_STOP_C0, OD31_CORE_STOP_C0},
        {&OD31_CORE_STOP_C1, OD31_CORE_STOP_C1},
        {&OD31_CORE_STOP_C2, OD31_CORE_STOP_C2},
        {&OD31_CORE_HUD_SOLID, OD31_CORE_HUD_SOLID},
        {&OD31_CORE_HUD_DASH, OD31_CORE_HUD_DASH},
        {&OD31_CORE_HEX_OFF, OD31_CORE_HEX_OFF},
        {&OD31_CORE_HEX_ON, OD31_CORE_HEX_ON},
        {&OD31_CORE_POWER_STOP, OD31_CORE_POWER_STOP},
        {&OD31_CORE_SUB_OFF, OD31_CORE_SUB_OFF},
        {&OD31_CORE_SUB_ON, OD31_CORE_SUB_ON},
        {&OD31_CORE_MAIN_WHITE, OD31_CORE_MAIN_WHITE},
        {&OD31_TELEM_BG, OD31_TELEM_BG},
        {&OD31_TELEM_BORDER, OD31_TELEM_BORDER},
        {&OD31_LED_RAM, OD31_LED_RAM},
        {&OD31_LED_PING, OD31_LED_PING},
        {&OD31_LED_CPU, OD31_LED_CPU},
        {&OD31_LED_PROC, OD31_LED_PROC},
        {&TOAST31_BG, TOAST31_BG},
        {&TOAST31_BORDER, TOAST31_BORDER},
        {&TOAST31_SHADOW_1, TOAST31_SHADOW_1},
        {&TOAST31_SHADOW_2, TOAST31_SHADOW_2},
        {&TOAST31_OK, TOAST31_OK},
        {&TOAST31_INFO, TOAST31_INFO},
        {&TOAST31_WARN, TOAST31_WARN},
        {&TOAST31_ERROR, TOAST31_ERROR},
        {&TOAST31_TITLE, TOAST31_TITLE},
        {&TOAST31_SUBTITLE, TOAST31_SUBTITLE},
        {&HC32_BANNER_START, HC32_BANNER_START},
        {&HC32_BANNER_END, HC32_BANNER_END},
        {&HC32_BANNER_BORDER, HC32_BANNER_BORDER},
        {&HC32_BANNER_BORDER_ON, HC32_BANNER_BORDER_ON},
        {&HC32_CORNER_CYAN, HC32_CORNER_CYAN},
        {&HC32_BADGE_BG, HC32_BADGE_BG},
        {&HC32_BADGE_GLOW_OFF, HC32_BADGE_GLOW_OFF},
        {&HC32_BADGE_GLOW_ON, HC32_BADGE_GLOW_ON},
        {&HC32_BANNER_SUB, HC32_BANNER_SUB},
        {&HC32_PILL_OFF_BG, HC32_PILL_OFF_BG},
        {&HC32_PILL_OFF_TEXT, HC32_PILL_OFF_TEXT},
        {&HC32_PILL_ON_BG, HC32_PILL_ON_BG},
        {&HC32_PILL_ON_BORDER, HC32_PILL_ON_BORDER},
        {&HC32_PILL_ON_TEXT, HC32_PILL_ON_TEXT},
        {&HC32_BTN_ON_BG, HC32_BTN_ON_BG},
        {&HC32_BTN_ON_BORDER, HC32_BTN_ON_BORDER},
        {&HC32_BTN_STOP_BG, HC32_BTN_STOP_BG},
        {&HC32_BTN_STOP_BORDER, HC32_BTN_STOP_BORDER},
        {&HC32_TIER1_ACCENT, HC32_TIER1_ACCENT},
        {&HC32_TIER2_ACCENT, HC32_TIER2_ACCENT},
        {&HC32_TIER3_START, HC32_TIER3_START},
        {&HC32_TIER3_END, HC32_TIER3_END},
        {&HC32_TIER_SEL_BG, HC32_TIER_SEL_BG},
        {&HC32_TIER_BAR_TRACK, HC32_TIER_BAR_TRACK},
        {&HC32_MON_ACTIVE_BG, HC32_MON_ACTIVE_BG},
        {&HC32_MON_ACTIVE_TEXT, HC32_MON_ACTIVE_TEXT},
        {&HC32_MON_IDLE_BG, HC32_MON_IDLE_BG},
        {&HC32_MON_IDLE_TEXT, HC32_MON_IDLE_TEXT},
        {&HC32_SIDEBAR_ACTIVE_DOT, HC32_SIDEBAR_ACTIVE_DOT},
        {&ST32_DIAL_BG_CENTER, ST32_DIAL_BG_CENTER},
        {&ST32_DIAL_BG_EDGE, ST32_DIAL_BG_EDGE},
        {&ST32_BEZEL_S0, ST32_BEZEL_S0},
        {&ST32_BEZEL_S1, ST32_BEZEL_S1},
        {&ST32_DIAL_TICK_MINOR, ST32_DIAL_TICK_MINOR},
        {&ST32_DIAL_TICK_MAJOR, ST32_DIAL_TICK_MAJOR},
        {&ST32_DIAL_LABEL, ST32_DIAL_LABEL},
        {&ST32_DIAL_TRACK, ST32_DIAL_TRACK},
        {&ST32_ARC_S0, ST32_ARC_S0},
        {&ST32_ARC_S1, ST32_ARC_S1},
        {&ST32_ARC_S2, ST32_ARC_S2},
        {&ST32_NEEDLE_GLOW, ST32_NEEDLE_GLOW},
        {&ST32_NEEDLE_CORE, ST32_NEEDLE_CORE},
        {&ST32_PROG_TRACK, ST32_PROG_TRACK},
        {&ST32_PROG_SHIMMER, ST32_PROG_SHIMMER},
        {&ST32_METRIC_BG, ST32_METRIC_BG},
        {&ST32_METRIC_BORDER, ST32_METRIC_BORDER},
        {&ST32_METRIC_DL, ST32_METRIC_DL},
        {&ST32_METRIC_UL, ST32_METRIC_UL},
        {&ST32_METRIC_PING, ST32_METRIC_PING},
        {&ST32_METRIC_DNS, ST32_METRIC_DNS},
        {&ST32_STAR_EMPTY, ST32_STAR_EMPTY},
        {&SET32_SEG_WRAP_BG, SET32_SEG_WRAP_BG},
        {&SET32_SEG_ACTIVE_BG, SET32_SEG_ACTIVE_BG},
        {&SET32_SEG_ACTIVE_TEXT, SET32_SEG_ACTIVE_TEXT},
        {&SET32_CARD_OFF_BG, SET32_CARD_OFF_BG},
        {&SET32_CARD_ON_BG, SET32_CARD_ON_BG},
        {&SET32_CARD_ON_BORDER, SET32_CARD_ON_BORDER},
        {&SET32_BADGE_ON_BG, SET32_BADGE_ON_BG},
        {&SET32_BADGE_ON_TEXT, SET32_BADGE_ON_TEXT},
        {&SET32_BADGE_OFF_BG, SET32_BADGE_OFF_BG},
        {&SET32_BADGE_OFF_BORDER, SET32_BADGE_OFF_BORDER},
        {&SET32_BADGE_OFF_TEXT, SET32_BADGE_OFF_TEXT},
        {&SET32_KEYCAP_BG, SET32_KEYCAP_BG},
        {&SET32_KEYCAP_TEXT, SET32_KEYCAP_TEXT},
        {&BRAND34_TITLE_PRIMARY, BRAND34_TITLE_PRIMARY},
        {&BRAND34_TITLE_ACCENT, BRAND34_TITLE_ACCENT},
        {&BRAND34_FALLBACK_TOP, BRAND34_FALLBACK_TOP},
        {&BRAND34_FALLBACK_BOT, BRAND34_FALLBACK_BOT},
        {&BRAND34_FALLBACK_BORDER, BRAND34_FALLBACK_BORDER},
        {&BRAND34_FALLBACK_TEXT, BRAND34_FALLBACK_TEXT},
        {&SPLASH36_BG_TOP, SPLASH36_BG_TOP},
        {&SPLASH36_BG_BOT, SPLASH36_BG_BOT},
        {&SPLASH36_DOT_GRID, SPLASH36_DOT_GRID},
        {&SPLASH36_HALO, SPLASH36_HALO},
        {&SPLASH36_CNC_TOP, SPLASH36_CNC_TOP},
        {&SPLASH36_CNC_BOT, SPLASH36_CNC_BOT},
        {&SPLASH36_CNC_BORDER, SPLASH36_CNC_BORDER},
        {&SPLASH36_CORE_BG, SPLASH36_CORE_BG},
        {&SPLASH36_ARC1, SPLASH36_ARC1},
        {&SPLASH36_ARC2, SPLASH36_ARC2},
        {&SPLASH36_TRACK, SPLASH36_TRACK},
        {&SPLASH36_PROG_END, SPLASH36_PROG_END},
        {&SPLASH36_PILL_PENDING, SPLASH36_PILL_PENDING},
        {&SPLASH36_PILL_WARN, SPLASH36_PILL_WARN},
        {&SPLASH41_PILL_INSTALLING, SPLASH41_PILL_INSTALLING},
        {&SPLASH41_PILL_INSTALLING_BORDER, SPLASH41_PILL_INSTALLING_BORDER},
        {&AUTH36_LEFT_TOP, AUTH36_LEFT_TOP},
        {&AUTH36_LEFT_BOT, AUTH36_LEFT_BOT},
        {&AUTH36_LEFT_DOT, AUTH36_LEFT_DOT},
        {&AUTH36_LEFT_BRACKET, AUTH36_LEFT_BRACKET},
        {&AUTH36_LEFT_HALO, AUTH36_LEFT_HALO},
        {&AUTH36_LEFT_CARD_BG, AUTH36_LEFT_CARD_BG},
        {&AUTH36_LEFT_CARD_BORDER, AUTH36_LEFT_CARD_BORDER},
        {&AUTH36_RIGHT_TOP, AUTH36_RIGHT_TOP},
        {&AUTH36_RIGHT_BOT, AUTH36_RIGHT_BOT},
        {&AUTH36_SEG_BG, AUTH36_SEG_BG},
        {&AUTH36_INPUT_BG, AUTH36_INPUT_BG},
        {&AUTH36_INPUT_BORDER, AUTH36_INPUT_BORDER},
        {&AUTH36_INPUT_FOCUS, AUTH36_INPUT_FOCUS},
        {&AUTH36_STRENGTH_WEAK, AUTH36_STRENGTH_WEAK},
        {&AUTH36_STRENGTH_MED, AUTH36_STRENGTH_MED},
        {&AUTH36_STRENGTH_STRONG, AUTH36_STRENGTH_STRONG},
        {&AUTH36_BTN_GRAD_START, AUTH36_BTN_GRAD_START},
        {&AUTH36_BTN_GRAD_END, AUTH36_BTN_GRAD_END},
        {&AUTH36_LINK_MUTED, AUTH36_LINK_MUTED},
        {&AUTH44_LEFT_GLOW_TOP, AUTH44_LEFT_GLOW_TOP},
        {&AUTH44_LEFT_GLOW_BOT, AUTH44_LEFT_GLOW_BOT},
        {&AUTH44_HERO_GRAD_START, AUTH44_HERO_GRAD_START},
        {&AUTH44_HERO_GRAD_END, AUTH44_HERO_GRAD_END},
        {&AUTH44_CARD_SPECULAR, AUTH44_CARD_SPECULAR},
        {&AUTH44_CARD_GLASS_BORDER, AUTH44_CARD_GLASS_BORDER},
        {&AUTH44_RIGHT_GLOW_1, AUTH44_RIGHT_GLOW_1},
        {&AUTH44_RIGHT_GLOW_2, AUTH44_RIGHT_GLOW_2},
        {&AUTH44_RIGHT_DOT_GRID, AUTH44_RIGHT_DOT_GRID},
        {&AUTH44_INPUT_FOCUS_RING, AUTH44_INPUT_FOCUS_RING},
        {&AUTH44_INPUT_FOCUS_BORDER, AUTH44_INPUT_FOCUS_BORDER},
        {&AUTH44_INPUT_ICON, AUTH44_INPUT_ICON},
        {&AUTH44_INPUT_ICON_FOCUS, AUTH44_INPUT_ICON_FOCUS},
        {&AUTH44_CANCEL_BG, AUTH44_CANCEL_BG},
        {&AUTH44_CANCEL_BORDER, AUTH44_CANCEL_BORDER},
        {&AUTH44_CANCEL_TEXT, AUTH44_CANCEL_TEXT},
        {&AUTH44_CANCEL_HOVER_BG, AUTH44_CANCEL_HOVER_BG},
        {&AUTH44_CANCEL_HOVER_BORDER, AUTH44_CANCEL_HOVER_BORDER},
        {&AUTH44_CANCEL_HOVER_TEXT, AUTH44_CANCEL_HOVER_TEXT},
        {&VSS45_PILL_VOLT_VSS_BG, VSS45_PILL_VOLT_VSS_BG},
        {&VSS45_PILL_VOLT_APP_BG, VSS45_PILL_VOLT_APP_BG},
        {&VSS45_PILL_WIN_VSS_BG, VSS45_PILL_WIN_VSS_BG},
        {&VSS45_PILL_TEXT, VSS45_PILL_TEXT},
        {&VSS45_BADGE_FAST_BG, VSS45_BADGE_FAST_BG},
        {&VSS45_BADGE_FULL_BG, VSS45_BADGE_FULL_BG},
        {&VSS45_BADGE_BASELINE_BG, VSS45_BADGE_BASELINE_BG},
        {&VSS45_BADGE_BASELINE_TXT, VSS45_BADGE_BASELINE_TXT},
        {&VSS45_BTN_PRIMARY_TOP, VSS45_BTN_PRIMARY_TOP},
        {&VSS45_BTN_PRIMARY_BOT, VSS45_BTN_PRIMARY_BOT},
        {&VSS45_BTN_PRIMARY_HOV_TOP, VSS45_BTN_PRIMARY_HOV_TOP},
        {&VSS45_BTN_PRIMARY_HOV_BOT, VSS45_BTN_PRIMARY_HOV_BOT},
        {&VSS45_BTN_RESTORE_BG, VSS45_BTN_RESTORE_BG},
        {&VSS45_BTN_RESTORE_BORDER, VSS45_BTN_RESTORE_BORDER},
        {&VSS45_BTN_RESTORE_TXT, VSS45_BTN_RESTORE_TXT},
        {&VSS45_BTN_RESTORE_HOV_BG, VSS45_BTN_RESTORE_HOV_BG},
        {&VSS45_RADIO_SEL_BG, VSS45_RADIO_SEL_BG},
        {&VSS45_RADIO_SEL_BORDER, VSS45_RADIO_SEL_BORDER},
        {&VSS45_RADIO_IDLE_BG, VSS45_RADIO_IDLE_BG},
        {&VSS45_RADIO_IDLE_BORDER, VSS45_RADIO_IDLE_BORDER},
        {&VSS45_RADIO_DISABLED_BG, VSS45_RADIO_DISABLED_BG},
        {&VSS45_REBOOT_BAR_BG, VSS45_REBOOT_BAR_BG},
        {&VSS45_REBOOT_BAR_BORDER, VSS45_REBOOT_BAR_BORDER},
        {&VSS45_REBOOT_BAR_TXT, VSS45_REBOOT_BAR_TXT},
        {&LOCK36_PILL_BG, LOCK36_PILL_BG},
        {&LOCK36_PILL_TEXT, LOCK36_PILL_TEXT},
        {&VSS36_OK_DOT, VSS36_OK_DOT},
        {&VSS36_MISSING_TEXT, VSS36_MISSING_TEXT},
        {&HC36_BANNER_TOP, HC36_BANNER_TOP},
        {&HC36_BANNER_BOT, HC36_BANNER_BOT},
        {&HC36_PROC_GREEN, HC36_PROC_GREEN},
        {&UPD48_HEADER_TOP, UPD48_HEADER_TOP},
        {&UPD48_HEADER_BOT, UPD48_HEADER_BOT},
        {&UPD48_HEADER_GLOW, UPD48_HEADER_GLOW},
        {&UPD48_HEADER_SUB, UPD48_HEADER_SUB},
        {&UPD48_VER_OLD_BG, UPD48_VER_OLD_BG},
        {&UPD48_VER_OLD_TXT, UPD48_VER_OLD_TXT},
        {&UPD48_VER_NEW_BG, UPD48_VER_NEW_BG},
        {&UPD48_VER_NEW_TXT, UPD48_VER_NEW_TXT},
        {&UPD48_CHANGELOG_BG, UPD48_CHANGELOG_BG},
        {&UPD48_CHANGELOG_BORDER, UPD48_CHANGELOG_BORDER},
        {&UPD48_PROG_START, UPD48_PROG_START},
        {&UPD48_PROG_END, UPD48_PROG_END},
        {&UPD48_PROG_TRACK, UPD48_PROG_TRACK},
        {&RISK49_SAFE_ACCENT, RISK49_SAFE_ACCENT},
        {&RISK49_SAFE_BG, RISK49_SAFE_BG},
        {&RISK49_SAFE_BORDER, RISK49_SAFE_BORDER},
        {&RISK49_WARN_ACCENT, RISK49_WARN_ACCENT},
        {&RISK49_WARN_BG, RISK49_WARN_BG},
        {&RISK49_WARN_BORDER, RISK49_WARN_BORDER},
        {&RISK49_HIGH_ACCENT, RISK49_HIGH_ACCENT},
        {&RISK49_HIGH_BG, RISK49_HIGH_BG},
        {&RISK49_HIGH_BORDER, RISK49_HIGH_BORDER},
        {&RISK49_HIGH_STRIP, RISK49_HIGH_STRIP},
        {&PRO49_CORE_BAR_BG, PRO49_CORE_BAR_BG},
        {&PRO49_CORE_BAR_LOW, PRO49_CORE_BAR_LOW},
        {&PRO49_CORE_BAR_MID, PRO49_CORE_BAR_MID},
        {&PRO49_CORE_BAR_HIGH, PRO49_CORE_BAR_HIGH},
        {&PRO49_TAG_REC_BG, PRO49_TAG_REC_BG},
        {&PRO49_TAG_REC_TEXT, PRO49_TAG_REC_TEXT},
        {&PRO49_BIOS_ACCENT, PRO49_BIOS_ACCENT},
        {&PRO49_BIOS_BG, PRO49_BIOS_BG},
        {&HC52_CANVAS_BG, HC52_CANVAS_BG},
        {&HC52_CANVAS_BORDER, HC52_CANVAS_BORDER},
        {&HC52_CANVAS_GRID_DOT, HC52_CANVAS_GRID_DOT},
        {&HC52_DRAWER_BG, HC52_DRAWER_BG},
        {&HC52_DRAWER_BORDER, HC52_DRAWER_BORDER},
        {&HC52_DRAWER_ROW_HOVER, HC52_DRAWER_ROW_HOVER},
        {&HC52_DRAWER_ROW_DRAFT, HC52_DRAWER_ROW_DRAFT},
        {&HC52_DRAWER_ROW_LOCKED, HC52_DRAWER_ROW_LOCKED},
        {&HC52_NODE_BG, HC52_NODE_BG},
        {&HC52_NODE_BG_HOVER, HC52_NODE_BG_HOVER},
        {&HC52_NODE_BG_SELECTED, HC52_NODE_BG_SELECTED},
        {&HC52_STROKE_IDLE, HC52_STROKE_IDLE},
        {&HC52_STROKE_APPLIED, HC52_STROKE_APPLIED},
        {&HC52_STROKE_DRAFT, HC52_STROKE_DRAFT},
        {&HC52_STROKE_INAPPLICABLE, HC52_STROKE_INAPPLICABLE},
        {&HC52_RING_CORE_BG, HC52_RING_CORE_BG},
        {&HC52_RING_SEC_STROKE, HC52_RING_SEC_STROKE},
        {&HC52_BUS_TRACE, HC52_BUS_TRACE},
        {&HC52_BUS_TRACE_ACTIVE, HC52_BUS_TRACE_ACTIVE},
        {&HC52_GLYPH_ACTIVE, HC52_GLYPH_ACTIVE},
        {&HC52_GLYPH_IDLE, HC52_GLYPH_IDLE},
        {&HC52_GLYPH_MUTED, HC52_GLYPH_MUTED},
        {&HC52_FOCUS_RING, HC52_FOCUS_RING},
        {&HC52_SLIDER_TRACK, HC52_SLIDER_TRACK},
        {&HC52_SLIDER_FILL, HC52_SLIDER_FILL},
        {&HC52_SLIDER_THUMB, HC52_SLIDER_THUMB},
        {&HC52_SLIDER_GHOST, HC52_SLIDER_GHOST},
        {&HC52_CHIP_BG, HC52_CHIP_BG},
        {&HC52_CHIP_ACTIVE_BG, HC52_CHIP_ACTIVE_BG},
        {&HC52_CHIP_ACTIVE_BORDER, HC52_CHIP_ACTIVE_BORDER},
        {&HC52_CHIP_ACTIVE_TEXT, HC52_CHIP_ACTIVE_TEXT},
        {&HC52_WARN_DOT, HC52_WARN_DOT},
        {&HC52_WARN_BG, HC52_WARN_BG},
        {&HC52_WARN_BORDER, HC52_WARN_BORDER},
        {&HC52_RISK_ACCENT, HC52_RISK_ACCENT},
        {&HC52_RISK_BG, HC52_RISK_BG},
        {&HC52_RISK_BORDER, HC52_RISK_BORDER},
        {&HC52_HOLD_TRACK, HC52_HOLD_TRACK},
        {&HC52_DOT_CORE, HC52_DOT_CORE},
        {&HC52_DOT_SERVICE, HC52_DOT_SERVICE},
        {&HC52_DOT_REMOVED, HC52_DOT_REMOVED},
        {&HC52_WIPE_DIVIDER, HC52_WIPE_DIVIDER},
        {&HC52_LAYER_BASE_BG, HC52_LAYER_BASE_BG},
        {&HC52_LAYER_BASE_BORDER, HC52_LAYER_BASE_BORDER},
        {&HC52_LAYER_HC_BG, HC52_LAYER_HC_BG},
        {&HC52_LAYER_HC_BORDER, HC52_LAYER_HC_BORDER},
        {&HC52_LAYER_OD_BG, HC52_LAYER_OD_BG},
        {&HC52_LAYER_OD_BORDER, HC52_LAYER_OD_BORDER},
        {&W53_NEW_BG, W53_NEW_BG},
        {&W53_NEW_BORDER, W53_NEW_BORDER},
        {&W53_NEW_TEXT, W53_NEW_TEXT},
        {&W53_NEW_DOT, W53_NEW_DOT},
        {&W53_BANNER_BG, W53_BANNER_BG},
        {&W53_BANNER_BORDER, W53_BANNER_BORDER},
        {&W53_BANNER_ACCENT, W53_BANNER_ACCENT},
        {&W53_AFFECT_DISPLAY_BG, W53_AFFECT_DISPLAY_BG},
        {&W53_AFFECT_DISPLAY_BORDER, W53_AFFECT_DISPLAY_BORDER},
        {&W53_AFFECT_DISPLAY_TEXT, W53_AFFECT_DISPLAY_TEXT},
        {&W53_AFFECT_NET_BG, W53_AFFECT_NET_BG},
        {&W53_AFFECT_NET_BORDER, W53_AFFECT_NET_BORDER},
        {&W53_AFFECT_NET_TEXT, W53_AFFECT_NET_TEXT},
        {&W53_AFFECT_EXPERT_BG, W53_AFFECT_EXPERT_BG},
        {&W53_AFFECT_EXPERT_BORDER, W53_AFFECT_EXPERT_BORDER},
        {&W53_AFFECT_EXPERT_TEXT, W53_AFFECT_EXPERT_TEXT},
        {&W53_CORP_BG, W53_CORP_BG},
        {&W53_CORP_BORDER, W53_CORP_BORDER},
        {&W53_CORP_TEXT, W53_CORP_TEXT},
        {&W53_CONFIRM_RING_TRACK, W53_CONFIRM_RING_TRACK},
        {&W53_CONFIRM_RING_FILL, W53_CONFIRM_RING_FILL},
        {&W53_RESCUE_BG, W53_RESCUE_BG},
        {&W53_RESCUE_BORDER, W53_RESCUE_BORDER},
        {&W53_RESCUE_ACCENT, W53_RESCUE_ACCENT},
        {&W53_HEALTH_OK, W53_HEALTH_OK},
        {&W53_HEALTH_WARN, W53_HEALTH_WARN},
        {&W53_HEALTH_CRIT, W53_HEALTH_CRIT},
        {&W53_HEALTH_UNKNOWN, W53_HEALTH_UNKNOWN},
        {&W53_SPEC_KEY_TEXT, W53_SPEC_KEY_TEXT},
        {&W53_SPEC_DIVIDER, W53_SPEC_DIVIDER},
        {&W53_SPEC_GROUP_BG, W53_SPEC_GROUP_BG},
        {&W54_NEW_BG, W54_NEW_BG},
        {&W54_NEW_BORDER, W54_NEW_BORDER},
        {&W54_NEW_TEXT, W54_NEW_TEXT},
        {&W54_NEW_DOT, W54_NEW_DOT},
        {&W54_DELTA_GOOD, W54_DELTA_GOOD},
        {&W54_DELTA_NEUTRAL, W54_DELTA_NEUTRAL},
        {&W54_DELTA_WARN, W54_DELTA_WARN},
        {&W54_THERMAL_OK_BG, W54_THERMAL_OK_BG},
        {&W54_THERMAL_OK_BORDER, W54_THERMAL_OK_BORDER},
        {&W54_THERMAL_OK_TEXT, W54_THERMAL_OK_TEXT},
        {&W54_THERMAL_WARN_BG, W54_THERMAL_WARN_BG},
        {&W54_THERMAL_WARN_BORDER, W54_THERMAL_WARN_BORDER},
        {&W54_THERMAL_WARN_TEXT, W54_THERMAL_WARN_TEXT},
        {&W54_SEG_TRACK_BG, W54_SEG_TRACK_BG},
        {&W54_SEG_TRACK_BORDER, W54_SEG_TRACK_BORDER},
        {&W54_SEG_ACTIVE_BG, W54_SEG_ACTIVE_BG},
        {&W54_SEG_ACTIVE_BORDER, W54_SEG_ACTIVE_BORDER},
        {&W54_SEG_ACTIVE_TEXT, W54_SEG_ACTIVE_TEXT},
        {&W54_SESSION_BAR_BG, W54_SESSION_BAR_BG},
        {&W54_SESSION_BAR_BORDER, W54_SESSION_BAR_BORDER},
        {&W54_SESSION_BAR_TEXT, W54_SESSION_BAR_TEXT},
        {&W54_REPORT_CARD_BG, W54_REPORT_CARD_BG},
        {&W54_REPORT_CARD_BORDER, W54_REPORT_CARD_BORDER},
        {&W54_GROUP_DIVIDER, W54_GROUP_DIVIDER},
        {&W54_GROUP_LABEL, W54_GROUP_LABEL},
        {&W54_FADE_TOP, W54_FADE_TOP},
        {&W54_FADE_BOT, W54_FADE_BOT},
        {&W54_RISK_SAFE_BG, W54_RISK_SAFE_BG},
        {&W54_RISK_SAFE_BORDER, W54_RISK_SAFE_BORDER},
        {&W54_RISK_SAFE_TEXT, W54_RISK_SAFE_TEXT},
        {&W54_RISK_WARN_BG, W54_RISK_WARN_BG},
        {&W54_RISK_WARN_BORDER, W54_RISK_WARN_BORDER},
        {&W54_RISK_WARN_TEXT, W54_RISK_WARN_TEXT},
        {&W54_RISK_HIGH_BG, W54_RISK_HIGH_BG},
        {&W54_RISK_HIGH_BORDER, W54_RISK_HIGH_BORDER},
        {&W54_RISK_HIGH_TEXT, W54_RISK_HIGH_TEXT},
        {&W54_MENU_BG, W54_MENU_BG},
        {&W54_MENU_BORDER, W54_MENU_BORDER},
        {&W54_MENU_HOVER, W54_MENU_HOVER},
        {&W54_DISABLED_REASON, W54_DISABLED_REASON},
        {&W54_DRIFT_BG, W54_DRIFT_BG},
        {&W54_DRIFT_BORDER, W54_DRIFT_BORDER},
        {&W54_DRIFT_TEXT, W54_DRIFT_TEXT},
        {&W54_DRIFT_BTN_BG, W54_DRIFT_BTN_BG},
        {&W54_DRIFT_BTN_HOVER, W54_DRIFT_BTN_HOVER},
        {&SD33_CTA_START, SD33_CTA_START},
        {&SD33_CTA_END, SD33_CTA_END},
        {&SD33_CTA_HOV_START, SD33_CTA_HOV_START},
        {&SD33_CTA_HOV_END, SD33_CTA_HOV_END},
        {&SD33_ACTIVE_BAR, SD33_ACTIVE_BAR},
        {&SD33_DANGER_SOFT_BG, SD33_DANGER_SOFT_BG},
        {&SD33_DANGER_SOFT_BORDER, SD33_DANGER_SOFT_BORDER},
        {&SD33_DANGER_SOFT_TEXT, SD33_DANGER_SOFT_TEXT},
        {&SD33_WARN_BG, SD33_WARN_BG},
        {&SD33_WARN_BORDER, SD33_WARN_BORDER},
        {&SD33_WARN_TEXT, SD33_WARN_TEXT},
        {&SD33_HERO_BG_TOP, SD33_HERO_BG_TOP},
        {&SD33_HERO_BG_BOT, SD33_HERO_BG_BOT},
        {&SD33_PROG_TRACK, SD33_PROG_TRACK},
        {&SD33_PROG_FILL, SD33_PROG_FILL},
    };
    for (const auto& b : kBindings) {
        *b.ptr = MapColorToTheme(b.orig, p);
    }

    BG_WIN_STOP0 = p.bgStop0;
    BG_WIN_STOP1 = p.bgStop1;
    BG_WIN_STOP2 = p.bgStop2;
    BG_WINDOW = p.bgStop1;
    WINDOW_OUTER_BORDER = p.outerBorder;
    VIEWPORT_FADE_COLOR = p.bgStop2;

    BG_CARD_TOP = p.cardBgTop;
    BG_CARD_BOTTOM = p.cardBgBottom;
    BG_CARD = p.cardBgTop;
    BG_SURFACE = p.cardBgTop;
    BG_CARD_TINT = p.cardTint;
    BG_SURFACE_HOVER = p.surfaceHover;
    BG_SURFACE_SUBTLE = p.surfaceSubtle;

    BORDER_DEFAULT = p.borderDefault;
    BORDER_SUBTLE = p.borderDefault;
    BORDER_ACTIVE = p.borderActive;
    BORDER_STRONG = p.borderActive;
    DIVIDER_SOFT = p.dividerSoft;

    TEXT_PRIMARY = p.textPrimary;
    TEXT_SECONDARY = p.textSecondary;
    TEXT_MUTED = p.textMuted;
    HEADER_TITLE_DEEP = p.textPrimary;
    HEADER_SUBTITLE = p.textSecondary;
    TITLE_GENZ = p.textPrimary;
    TITLEBAR_BRAND_TEXT = p.textPrimary;
    CARD_BENTO_TITLE = p.textPrimary;
    CARD_BENTO_DESC = p.textSecondary;

    ACCENT_PRIMARY = p.accent;
    ACCENT_HOVER = p.accentHover;
    ACCENT_SOFT_BG = p.accentSoftBg;
    ACCENT_TEXT = p.accentText;
    TEXT_ON_ACCENT = p.onAccentText;

    BTN_PRIMARY_TOP = LerpColor(p.btnPrimaryBg, HexColor(0xFFFFFF), p.isDark ? 0.10f : 0.14f);
    BTN_PRIMARY_BOTTOM = p.btnPrimaryBg;
    BTN_PRIMARY_BG = p.btnPrimaryBg;
    BTN_PRIMARY_HOVER = p.accentHover;
    BTN_PRIMARY_TEXT = p.btnPrimaryText;
    BTN_SEC_BG = p.btnSecBg;
    BTN_SEC_HOVER_BG = p.surfaceHover;
    BTN_SEC_BORDER = p.btnSecBorder;
    BTN_SEC_TEXT = p.btnSecText;
    BTN_SECONDARY_BG = p.btnSecBg;
    BTN_SECONDARY_HOVER = p.surfaceHover;

    DOCK_BG_TOP = p.dockBgTop;
    DOCK_BG_BOTTOM = p.dockBgBottom;
    DOCK_BORDER = p.dockBorder;
    DOCK_OUTER_HALO = WithAlpha(p.dockBorder, p.isDark ? 0.28f : 0.45f);
    DOCK_ICON_INACTIVE = p.dockIconInactive;
    DOCK_ICON_HOVER = p.accentText;
    DOCK_HOVER_CIRCLE = p.accentSoftBg;
    DOCK_CIRCLE_TOP = p.dockCircleTop;
    DOCK_CIRCLE_BOTTOM = p.dockCircleBot;
    DOCK_ICON_ACTIVE = p.onAccentText;

    SIDEBAR_BG_TOP = p.cardBgTop;
    SIDEBAR_BG_BOTTOM = p.sidebarBg;
    SIDEBAR_BORDER = p.borderDefault;
    SIDEBAR_MINI_BG = p.surfaceSubtle;
    SIDEBAR_ACTIVE_TOP = p.accentSoftBg;
    SIDEBAR_ACTIVE_BOT = LerpColor(p.accentSoftBg, p.accent, 0.10f);
    SIDEBAR_ACCENT_BAR = p.accent;
    SIDEBAR_ACTIVE_ICON = p.accentText;
    SIDEBAR_ACTIVE_TEXT = p.accentText;

    STATUS_OK_BG = p.okBg;
    STATUS_OK = p.okFg;
    STATUS_WARN_BG = p.warnBg;
    STATUS_WARN = p.warnFg;
    STATUS_ERROR_BG = p.errBg;
    STATUS_ERROR = p.errFg;

    TOGGLE_OFF_TRACK = p.isDark ? HexColor(0x283142) : p.surfaceSubtle;
    TOGGLE_OFF_BG = TOGGLE_OFF_TRACK;
    TOGGLE_OFF_BORDER = p.borderDefault;
    TOGGLE_ON_TOP = p.dockCircleTop;
    TOGGLE_ON_BOT = p.dockCircleBot;

    if (p.isDark) {
        CARD_OFF_TOP = p.cardBgTop;
        CARD_OFF_BOT = p.cardBgBottom;
        CARD_OFF_BORDER = p.borderDefault;
        CARD_ON_TOP = p.cardTint;
        CARD_ON_BOT = LerpColor(p.cardTint, p.accent, 0.08f);
        CARD_ON_BORDER = p.borderActive;
        CARD_BENTO_ON_TOP = p.cardTint;
        CARD_BENTO_ON_BOT = LerpColor(p.cardTint, p.accent, 0.08f);
        CARD_BENTO_ON_BORDER = p.borderActive;
        LOG_BG = p.inputBg;
        LOG_BORDER = p.borderDefault;
        LOG_TEXT = p.textPrimary;
        TOAST_BG_TOP = p.cardBgTop;
        TOAST_BG_BOTTOM = p.cardBgBottom;
        TOAST_BORDER = p.borderActive;
        TOAST29_BG = WithAlpha(p.cardBgTop, 0.97f);
        TOAST29_BORDER = p.borderActive;
        TOAST29_TITLE = p.textPrimary;
        TOAST29_SUBTITLE = p.textSecondary;
        WINBTN_MIN_BG = p.surfaceSubtle;
        WINBTN_MIN_BORDER = p.borderDefault;
        WINBTN_MIN_ICON = p.textSecondary;
        WINBTN_CLOSE_BG = HexColor(0x2D161A);
        WINBTN_CLOSE_BORDER = HexColor(0x5B232B);
        WINBTN_CLOSE_ICON = HexColor(0xFB7185);
        SET32_SEG_WRAP_BG = p.surfaceSubtle;
        SET32_SEG_ACTIVE_BG = p.accent;
        SET32_SEG_ACTIVE_TEXT = p.onAccentText;
        SET32_CARD_OFF_BG = p.cardBgTop;
        SET32_CARD_ON_BG = p.cardTint;
        SET32_CARD_ON_BORDER = p.borderActive;
        SET32_BADGE_ON_BG = p.accent;
        SET32_BADGE_ON_TEXT = p.onAccentText;
        SET32_BADGE_OFF_BG = p.surfaceSubtle;
        SET32_BADGE_OFF_BORDER = p.borderDefault;
        SET32_BADGE_OFF_TEXT = p.textSecondary;
        HC52_CANVAS_BG = p.bgStop1;
        HC52_CANVAS_BORDER = p.borderDefault;
        HC52_DRAWER_BG = p.cardBgTop;
        HC52_DRAWER_BORDER = p.borderDefault;
        HC52_NODE_BG = p.cardBgTop;
        W54_FADE_TOP = WithAlpha(p.bgStop2, 0.0f);
        W54_FADE_BOT = WithAlpha(p.bgStop2, 0.96f);
        TURBO_PRO_CARD_TOP = p.cardBgTop;
        TURBO_PRO_CARD_BOT = p.cardBgBottom;
        TURBO_CARD_BOT = p.cardBgBottom;
        TURBO_PURGE_ICE_TOP = p.btnSecBg;
        TURBO_PURGE_ICE_BOT = p.surfaceHover;
        TURBO_PURGE_ICE_BORDER = p.borderActive;
        TURBO_PURGE_ICE_TEXT = p.accentText;
        TURBO_PURGE_ICE_ICON = p.accentText;
        TURBO_PURGE_ICE_SHEEN = WithAlpha(HexColor(0xFFFFFF), 0.06f);
        TURBO_CARD_TOP_HIGHLIGHT = WithAlpha(HexColor(0xFFFFFF), 0.07f);
        TURBO_BTN_TOP_SHEEN = WithAlpha(HexColor(0xFFFFFF), 0.12f);
        W54_MENU_BG = p.cardBgTop;
        W54_MENU_BORDER = p.borderActive;
        W54_MENU_HOVER = p.surfaceHover;
        AUTH36_RIGHT_TOP = p.bgStop0;
        AUTH36_RIGHT_BOT = p.bgStop2;
        AUTH36_INPUT_BG = p.inputBg;
        AUTH36_INPUT_BORDER = p.borderDefault;
        UPD48_CHANGELOG_BG = p.inputBg;
        UPD48_CHANGELOG_BORDER = p.borderDefault;
    }
}

inline ActiveThemePalette& MutableActiveThemeStorage() noexcept {
    static ActiveThemePalette s_active = BuildFullThemePalette(0, 0xF2F8FFu, 0xFFFFFFu, 0x2B84E6u, 0x16263Au);
    return s_active;
}

inline bool& MutableSparkleStorage() noexcept {
    static bool s_sparkle = false;
    return s_sparkle;
}

inline int& MutableAmbientEffectStorage() noexcept {
    static int s_effect = 0;
    return s_effect;
}

inline int& MutableAmbientIntensityStorage() noexcept {
    static int s_intensity = 0;
    return s_intensity;
}

inline const ActiveThemePalette& GetActiveTheme() noexcept {
    return MutableActiveThemeStorage();
}

inline bool IsSparkleEnabled() noexcept {
    return MutableSparkleStorage() || (MutableAmbientEffectStorage() > 0);
}

inline int GetAmbientEffect() noexcept {
    return MutableAmbientEffectStorage();
}

inline int GetAmbientIntensity() noexcept {
    return MutableAmbientIntensityStorage();
}

inline void SetFullCustomTheme(
    int presetId,
    uint32_t customBgRgb,
    uint32_t customCardRgb,
    uint32_t customAccentRgb,
    uint32_t customTextRgb,
    bool sparkleEnabled) noexcept
{
    ActiveThemePalette p = BuildFullThemePalette(presetId, customBgRgb, customCardRgb, customAccentRgb, customTextRgb);
    MutableActiveThemeStorage() = p;
    ApplyFullThemeTokens(p);
    MutableSparkleStorage() = sparkleEnabled;
    if (sparkleEnabled && MutableAmbientEffectStorage() == 0) {
        MutableAmbientEffectStorage() = 1;
    } else if (!sparkleEnabled && MutableAmbientEffectStorage() == 1) {
        MutableAmbientEffectStorage() = 0;
    }
}

inline void SetActiveTheme(int presetId, uint32_t customAccentRgb, bool sparkleEnabled) noexcept {
    SetFullCustomTheme(presetId, 0xF2F8FFu, 0xFFFFFFu, customAccentRgb, 0x16263Au, sparkleEnabled);
}

inline void SetAmbientEffect(int effect, int intensity) noexcept {
    const int clampedEffect = (std::clamp)(effect, 0, 4);
    const int clampedInt = (std::clamp)(intensity, 0, 1);
    MutableAmbientEffectStorage() = clampedEffect;
    MutableAmbientIntensityStorage() = clampedInt;
    MutableSparkleStorage() = (clampedEffect > 0);
}

} // namespace volt::Theme