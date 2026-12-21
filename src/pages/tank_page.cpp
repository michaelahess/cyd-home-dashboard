#include "tank_page.h"
#include "../screen.h"

namespace {
constexpr int ROW_Y0 = sy(28);
constexpr int ROWS_BOTTOM = SCREEN_H - NAV_EDGE;
constexpr uint32_t REDRAW_INTERVAL_MS = 1000;
}  // namespace

void TankPage::begin(TFT_eSPI &tftRef, const TankManager &tanksRef, int startIndexIn, int countIn) {
    tft = &tftRef;
    tanks = &tanksRef;
    startIndex = startIndexIn;
    count = countIn;
}

void TankPage::onShow() {
    clearScreen(*tft);
    tft->setTextColor(TFT_WHITE, TFT_BLACK);
    tft->setTextDatum(TC_DATUM);
    tft->drawString("Tank Temps", SCREEN_CX, 4, 4);
    tft->setTextDatum(TL_DATUM);
    lastDrawMs = 0;
    hasLastDrawn = false;
}

void TankPage::drawRow(int rowIndex, const TankData &t) {
    int rowH = (ROWS_BOTTOM - ROW_Y0) / count;
    int y = ROW_Y0 + rowIndex * rowH;

    tft->fillRect(0, y, SCREEN_W, rowH, TFT_BLACK);
    tft->drawFastHLine(sx(10), y + rowH - 1, SCREEN_W - 2 * sx(10), TFT_DARKGREY);

    int cy = y + rowH / 2;
    tft->setTextDatum(ML_DATUM);
    tft->setTextColor(TFT_WHITE, TFT_BLACK);
    tft->drawString(t.label, sx(14), cy, 4);

    tft->setTextDatum(MR_DATUM);
    if (t.valid) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%.1fF", t.tempF);
        tft->setTextColor(TFT_CYAN, TFT_BLACK);
        tft->drawString(buf, SCREEN_W - 14, cy, 4);
    } else {
        tft->setTextColor(TFT_DARKGREY, TFT_BLACK);
        tft->drawString("--", SCREEN_W - 14, cy, 4);
    }
    tft->setTextDatum(TL_DATUM);
}

void TankPage::drawAll() {
    for (int i = 0; i < count; i++) {
        drawRow(i, tanks->data(startIndex + i));
    }
}

void TankPage::loop() {
    uint32_t now = millis();
    if (hasLastDrawn && (now - lastDrawMs) < REDRAW_INTERVAL_MS) {
        return;
    }
    lastDrawMs = now;

    bool changed = !hasLastDrawn;
    TankData current[TankManager::NUM_TANKS];
    for (int i = 0; i < count; i++) {
        current[i] = tanks->data(startIndex + i);
        if (hasLastDrawn) {
            const TankData &prev = lastDrawn[i];
            if (prev.valid != current[i].valid || prev.tempF != current[i].tempF) {
                changed = true;
            }
        }
    }
    if (!changed) {
        return;
    }
    hasLastDrawn = true;
    for (int i = 0; i < count; i++) {
        lastDrawn[i] = current[i];
    }
    drawAll();
}
