#pragma once

// Logical UI surface size. The CYDs are 320x240; the Guition big board
// (CYD_BIG) is a native 480x272 panel. Pages position everything from these
// rather than hard-coded numbers. sx()/sy() map a coordinate designed for the
// 320x240 layout onto the real surface (identity on the CYDs, so those builds
// draw exactly as before). Text uses fixed-size fonts and is never scaled.
#if defined(CYD_BIG)
// The 480-px-wide panel keeps a strip on the right for the Up/Down page
// buttons (drawn by BigDisplay); pages lay themselves out in the rest.
constexpr int PANEL_FULL_W = 480;
constexpr int NAV_STRIP_W = 48;
constexpr int SCREEN_FULL_W = PANEL_FULL_W;  // whole surface, nav strip included
constexpr int SCREEN_W = PANEL_FULL_W - NAV_STRIP_W;
constexpr int SCREEN_H = 272;
#else
constexpr int SCREEN_FULL_W = 320;
constexpr int SCREEN_W = 320;
constexpr int SCREEN_H = 240;
#endif
// NOTE: don't use tft->fillScreen() in pages -- on a TFT_eSprite it clears only
// the library's configured width, not the whole sprite. Use clearScreen().
template <class T>
inline void clearScreen(T &t) {
    t.fillRect(0, 0, SCREEN_FULL_W, SCREEN_H, 0x0000);
}
constexpr int SCREEN_CX = SCREEN_W / 2;

constexpr int sx(int v) { return v * SCREEN_W / 320; }
constexpr int sy(int v) { return v * SCREEN_H / 240; }

// Top/bottom strips main.cpp reserves for page navigation (absolute pixels).
constexpr int NAV_EDGE = 24;
