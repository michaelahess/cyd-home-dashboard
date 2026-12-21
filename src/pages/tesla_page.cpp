#include "tesla_page.h"
#include "weather_icon.h"  // weatherTempColor() for the temperature bars
#include "../screen.h"

namespace {
constexpr uint32_t REDRAW_INTERVAL_MS = 1000;
constexpr int BLOCK_H = sy(102);

#if defined(CYD_BIG)
constexpr uint16_t rgb565(int r, int g, int b) {
    return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

uint16_t batteryColor(int pct) {
    if (pct >= 50) return rgb565(0x1c, 0xc8, 0x3c);  // green
    if (pct >= 20) return rgb565(0xfa, 0xb2, 0x19);  // amber
    return rgb565(0xe0, 0x3b, 0x3b);                 // red
}

// A gradient thermometer strip (-10..110 F, blue to red) with a marker at the
// reading and the value printed above it.
void drawTempBar(TFT_eSPI &t, int x, int y, int w, const char *label, float tempF) {
    t.setTextDatum(TL_DATUM);
    t.setTextColor(rgb565(150, 156, 168), TFT_BLACK);
    t.drawString(label, x, y, 2);
    char b[12];
    snprintf(b, sizeof(b), "%.0fF", tempF);
    t.setTextDatum(TR_DATUM);
    t.setTextColor(weatherTempColor(tempF), TFT_BLACK);
    t.drawString(b, x + w, y - 2, 4);
    const int by = y + 22, bh = 8;
    for (int i = 0; i < w; i++) {
        float f = -10.0f + 120.0f * i / (w - 1);
        t.drawFastVLine(x + i, by, bh, weatherTempColor(f));
    }
    float frac = constrain((tempF + 10.0f) / 120.0f, 0.0f, 1.0f);
    int mx = x + static_cast<int>(frac * (w - 1));
    t.fillCircle(mx, by + bh / 2, 7, TFT_BLACK);
    t.fillCircle(mx, by + bh / 2, 5, TFT_WHITE);
}

void drawVehicleBig(TFT_eSPI &t, int x0, int w, const TeslaVehicleData &v) {
    const int cx = x0 + w / 2;
    t.fillRect(x0, 0, w, SCREEN_H - 20, TFT_BLACK);
    if (!v.valid) {
        t.setTextColor(TFT_WHITE, TFT_BLACK);
        t.setTextDatum(MC_DATUM);
        t.drawString("Unavailable", cx, SCREEN_H / 2, 4);
        t.setTextDatum(TL_DATUM);
        return;
    }
    // name + connection state
    t.setTextDatum(TL_DATUM);
    t.setTextColor(TFT_WHITE, TFT_BLACK);
    t.drawString(v.name, x0 + 8, 4, 4);
    t.setTextDatum(TR_DATUM);
    t.setTextColor(rgb565(130, 136, 148), TFT_BLACK);
    t.drawString(v.state.length() ? v.state : "-", x0 + w - 8, 10, 2);

    // battery ring: open at the bottom (angles clockwise from 6 o'clock)
    const int ry = 96, R = 57, IR = 45;
    uint16_t col = batteryColor(v.batteryPercent);
    t.drawSmoothArc(cx, ry, R, IR, 30, 330, rgb565(36, 40, 48), TFT_BLACK, true);
    int endA = 30 + 300 * constrain(v.batteryPercent, 0, 100) / 100;
    if (endA > 32) {
        t.drawSmoothArc(cx, ry, R, IR, 30, endA, col, TFT_BLACK, true);
    }
    char b[8];
    snprintf(b, sizeof(b), "%d", v.batteryPercent);
    t.setTextDatum(MC_DATUM);
    t.setTextColor(TFT_WHITE, TFT_BLACK);
    int nw = t.drawString(b, cx - 8, ry - 2, 6);
    t.setTextDatum(ML_DATUM);
    t.setTextColor(col, TFT_BLACK);
    t.drawString("%", cx - 8 + nw / 2 + 2, ry + 8, 4);

    // lock pill in the gap at the bottom of the ring
    bool locked = v.lockState == "locked";
    uint16_t lc = locked ? rgb565(0x1c, 0xc8, 0x3c) : TFT_ORANGE;
    const char *lt = v.lockState.length() ? (locked ? "LOCKED" : "UNLOCKED") : "-";
    t.drawRoundRect(cx - 42, 157, 84, 20, 10, lc);
    t.setTextDatum(MC_DATUM);
    t.setTextColor(lc, TFT_BLACK);
    t.drawString(lt, cx, 167, 2);

    // temperature thermometers
    drawTempBar(t, x0 + 14, 184, w - 28, "INSIDE", v.insideTempF);
    drawTempBar(t, x0 + 14, 218, w - 28, "OUTSIDE", v.outsideTempF);
    t.setTextDatum(TL_DATUM);
}
#endif
}  // namespace

void TeslaPage::begin(TFT_eSPI &tftRef, const TeslaManager &teslaRef) {
    tft = &tftRef;
    tesla = &teslaRef;
}

void TeslaPage::onShow() {
    clearScreen(*tft);
    tft->setTextColor(TFT_WHITE, TFT_BLACK);
    tft->setTextDatum(TC_DATUM);
#if !defined(CYD_BIG)
    tft->drawString("Tesla", SCREEN_CX, 4, 4);
#endif
    tft->setTextDatum(TL_DATUM);
    lastDrawMs = 0;
    hasLastDrawn = false;
}

bool TeslaPage::sameValues(const TeslaVehicleData &a, const TeslaVehicleData &b) {
    return a.valid == b.valid && a.batteryPercent == b.batteryPercent && a.insideTempF == b.insideTempF &&
           a.outsideTempF == b.outsideTempF && a.lockState == b.lockState && a.state == b.state &&
           a.present == b.present;
}

void TeslaPage::drawVehicle(int y, const TeslaVehicleData &v) {
    tft->fillRect(0, y, SCREEN_W, BLOCK_H, TFT_BLACK);
    tft->drawFastHLine(sx(10), y, SCREEN_W - 2 * sx(10), TFT_DARKGREY);

    if (!v.valid) {
        tft->setTextColor(TFT_WHITE, TFT_BLACK);
        tft->setTextDatum(MC_DATUM);
        tft->drawString("Unavailable", SCREEN_CX, y + BLOCK_H / 2, 4);
        tft->setTextDatum(TL_DATUM);
        return;
    }

    uint16_t green = tft->color565(0x0c, 0xa3, 0x0c);

    tft->setTextDatum(TL_DATUM);
    tft->setTextColor(TFT_WHITE, TFT_BLACK);
    tft->drawString(v.name, sx(14), y + sy(6), 4);

    tft->setTextDatum(TR_DATUM);
    tft->setTextColor(TFT_DARKGREY, TFT_BLACK);
    tft->drawString(v.state.length() ? v.state : "-", SCREEN_W - 14, y + sy(12), 2);

    char buf[24];
    tft->setTextDatum(TL_DATUM);
    tft->setTextColor(green, TFT_BLACK);
    snprintf(buf, sizeof(buf), "%d%%", v.batteryPercent);
    tft->drawString(buf, sx(14), y + sy(34), 4);

    tft->setTextDatum(TR_DATUM);
    bool locked = v.lockState == "locked";
    tft->setTextColor(locked ? green : TFT_ORANGE, TFT_BLACK);
    tft->drawString(v.lockState.length() ? v.lockState : "-", SCREEN_W - 14, y + sy(40), 2);

    tft->setTextDatum(TL_DATUM);
    tft->setTextColor(TFT_CYAN, TFT_BLACK);
    snprintf(buf, sizeof(buf), "In: %.0fF", v.insideTempF);
    tft->drawString(buf, sx(14), y + sy(66), 4);
    snprintf(buf, sizeof(buf), "Out: %.0fF", v.outsideTempF);
    tft->drawString(buf, sx(165), y + sy(66), 4);
}

void TeslaPage::drawAll() {
#if defined(CYD_BIG)
    const int cw = SCREEN_W / 2;
    drawVehicleBig(*tft, 0, cw, tesla->data(0));
    tft->drawFastVLine(cw, 10, SCREEN_H - 40, rgb565(40, 44, 52));
    drawVehicleBig(*tft, cw + 1, cw - 1, tesla->data(1));
    return;
#endif
    drawVehicle(sy(28), tesla->data(0));
    drawVehicle(sy(28) + BLOCK_H + sy(6), tesla->data(1));
}

void TeslaPage::loop() {
    uint32_t now = millis();
    if (hasLastDrawn && (now - lastDrawMs) < REDRAW_INTERVAL_MS) {
        return;
    }
    lastDrawMs = now;

    TeslaVehicleData current[TeslaManager::NUM_VEHICLES];
    bool changed = !hasLastDrawn;
    for (int i = 0; i < TeslaManager::NUM_VEHICLES; i++) {
        current[i] = tesla->data(i);
        if (hasLastDrawn && !sameValues(current[i], lastDrawn[i])) {
            changed = true;
        }
    }
    if (!changed) {
        return;
    }
    hasLastDrawn = true;
    for (int i = 0; i < TeslaManager::NUM_VEHICLES; i++) {
        lastDrawn[i] = current[i];
    }
    drawAll();
}
