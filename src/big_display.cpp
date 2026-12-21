#include <math.h>

#include "big_display.h"
#include "screen.h"

#if defined(CYD_BIG)

#include <Arduino_GFX_Library.h>

namespace {
// QSPI wiring from the maker's demo (ESP32_4827A043_QSPI config); backlight
// is GPIO 1 and is handled in main.cpp.
constexpr int PIN_CS = 45;
constexpr int PIN_SCK = 47;
constexpr int PIN_D0 = 21;
constexpr int PIN_D1 = 48;
constexpr int PIN_D2 = 40;
constexpr int PIN_D3 = 39;

// The UI only changes about once a second, so ~12 fps is plenty and keeps
// the QSPI bus and CPU mostly free.
constexpr uint32_t PRESENT_INTERVAL_MS = 80;

Arduino_DataBus *bus = nullptr;
Arduino_G *panel = nullptr;
Arduino_Canvas *cv = nullptr;
uint32_t lastPresentMs = 0;
}  // namespace

namespace BigDisplay {

void begin(bool flipped) {
    bus = new Arduino_ESP32QSPI(PIN_CS, PIN_SCK, PIN_D0, PIN_D1, PIN_D2, PIN_D3);
    panel = new Arduino_NV3041A(bus, GFX_NOT_DEFINED /* RST */, 0 /* rotation */, true /* IPS flag: sends INVON. A cold-booted panel needs it (the ESPHome config for this board also has invert_colors: true) */);
    cv = new Arduino_Canvas(PANEL_W, PANEL_H, panel);
    // Settings here were verified on a COLD-booted panel (power cycled): it needs
    // colour inversion ON and, as in the ESPHome config for this board, 180 degrees.
    // Early tuning on warm reboots gave different (wrong) answers because the panel
    // was keeping state from earlier runs. A short settle delay for the supply.
    delay(300);
    cv->begin();
    // Only 0 and 180 degrees are reported to work on this panel.
    cv->setRotation(flipped ? 2 : 0);  // default orientation verified on a cold boot
    cv->fillScreen(0x0000);
    cv->flush();
}

void debugPanel(char cmd) {
    if (panel == nullptr || cv == nullptr) {
        return;
    }
    Arduino_NV3041A *nv = static_cast<Arduino_NV3041A *>(panel);
    if (cmd == 'i') nv->invertDisplay(true);
    else if (cmd == 'j') nv->invertDisplay(false);
    else if (cmd >= '0' && cmd <= '3') nv->setRotation(cmd - '0');
    else if (cmd == 'r') panel->begin(GFX_SKIP_DATABUS_BEGIN);
    cv->flush(true);
}

void reinitPanel() {
    if (panel == nullptr || cv == nullptr) {
        return;
    }
    panel->begin(GFX_SKIP_DATABUS_BEGIN);  // re-run the panel init + MADCTL without re-creating the bus
    cv->flush(true);
}

Arduino_GFX *canvas() {
    return cv;
}

namespace {
bool navVisible = false;

// Two big buttons stacked in the right-hand strip: upper half = previous
// page, lower half = next page. Drawn on top of whatever is in the canvas
// (including the full-screen camera frame) right before every flush.
void drawNav() {
    if (!navVisible || cv == nullptr) {
        return;
    }
    constexpr int X = PANEL_W - NAV_STRIP_W + 4;
    constexpr int W = NAV_STRIP_W - 8;
    constexpr int H = PANEL_H / 2 - 20;
    constexpr int UP_Y = 12;
    constexpr int DOWN_Y = PANEL_H - 12 - H;
    constexpr uint16_t FILL = 0x2104, EDGE = 0x7BEF, ARROW = 0xFFFF;
    for (int b = 0; b < 2; b++) {
        int y = b == 0 ? UP_Y : DOWN_Y;
        cv->fillRoundRect(X, y, W, H, 6, FILL);
        cv->drawRoundRect(X, y, W, H, 6, EDGE);
        int cx = X + W / 2, cy = y + H / 2;
        if (b == 0) {
            cv->fillTriangle(cx, cy - 14, cx - 14, cy + 10, cx + 14, cy + 10, ARROW);
        } else {
            cv->fillTriangle(cx, cy + 14, cx - 14, cy - 10, cx + 14, cy - 10, ARROW);
        }
    }
}
}  // namespace

const uint16_t *framebuffer() {
    return cv != nullptr ? cv->getFramebuffer() : nullptr;
}

void setNavVisible(bool visible) {
    navVisible = visible;
}

void flush() {
    if (cv != nullptr) {
        drawNav();
        cv->flush();
    }
}

void clear() {
    if (cv == nullptr) {
        return;
    }
    cv->fillScreen(0x0000);
    cv->flush();
}

void present(const void *ui) {
    uint32_t now = millis();
    if (cv == nullptr || now - lastPresentMs < PRESENT_INTERVAL_MS) {
        return;
    }
    lastPresentMs = now;
    // TFT_eSprite stores 16-bit pixels byte-swapped (big-endian), which is
    // what the Be variant expects.
    cv->draw16bitBeRGBBitmap(UI_X, UI_Y, const_cast<uint16_t *>(static_cast<const uint16_t *>(ui)), UI_W, UI_H);
    drawNav();
    cv->flush();
}

}  // namespace BigDisplay

#endif
