#include "clock_weather_page.h"
#include "../screen.h"

#include "weather_icon.h"

namespace {
// Layout without the power row; everything is shifted down by yOff when it's shown.
constexpr int POWER_ROW_H = sy(26);
constexpr int WEATHER_Y0 = sy(151);
constexpr int WEATHER_H = sy(60);

// A genuinely dim red rather than TFT_RED's full saturation, to match the
// dimmed backlight/LED at night (see main.cpp's night-mode handling).
uint16_t dimRed(TFT_eSPI &tft) {
    return tft.color565(0x70, 0x00, 0x00);
}

// Battery color follows charge level -- the same green/yellow/red convention
// as a phone's battery icon, so the color itself carries meaning.
uint16_t batteryColor(TFT_eSPI &tft, int percent) {
    if (percent >= 50) {
        return tft.color565(0x0c, 0xa3, 0x0c);  // good / green
    }
    if (percent >= 20) {
        return tft.color565(0xfa, 0xb2, 0x19);  // warning / amber
    }
    return tft.color565(0xd0, 0x3b, 0x3b);  // critical / red
}

// Battery outline + terminal nub, filled proportionally to charge level.
void drawBatteryIcon(TFT_eSPI &tft, int x, int y, int percent, uint16_t fillColor) {
    constexpr int W = 22, H = 12, NUB = 3;
    tft.drawRoundRect(x, y, W, H, 2, TFT_WHITE);
    tft.fillRect(x + W, y + H / 2 - 2, NUB, 4, TFT_WHITE);
    int innerW = W - 4;
    int fillW = (innerW * constrain(percent, 0, 100)) / 100;
    tft.fillRect(x + 2, y + 2, innerW, H - 4, TFT_BLACK);
    if (fillW > 0) {
        tft.fillRect(x + 2, y + 2, fillW, H - 4, fillColor);
    }
}

// Lightning bolt, centered at (cx, cy), about 12 wide x 23 tall. Solid for the
// EG4 (house) load, outline only for the shed's Victron.
struct BoltPt {
    int8_t x, y;
};
constexpr BoltPt BOLT[] = {{3, -11}, {-5, 2}, {-1, 2}, {-3, 11}, {5, -3}, {1, -3}};
constexpr int BOLT_N = 6;
constexpr int BOLT_W = 12;

void drawBolt(TFT_eSPI &tft, int cx, int cy, uint16_t color, bool hollow) {
    if (hollow) {
        for (int i = 0; i < BOLT_N; i++) {
            const BoltPt &a = BOLT[i];
            const BoltPt &b = BOLT[(i + 1) % BOLT_N];
            tft.drawLine(cx + a.x, cy + a.y, cx + b.x, cy + b.y, color);
        }
        return;
    }
    // Even-odd scanline fill (the bolt is concave, so no simple triangle fan).
    for (int y = -11; y <= 11; y++) {
        int xs[BOLT_N];
        int n = 0;
        for (int i = 0; i < BOLT_N; i++) {
            const BoltPt &a = BOLT[i];
            const BoltPt &b = BOLT[(i + 1) % BOLT_N];
            if ((a.y <= y && b.y > y) || (b.y <= y && a.y > y)) {
                xs[n++] = a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y);
            }
        }
        for (int a = 1; a < n; a++) {  // tiny insertion sort
            for (int b = a; b > 0 && xs[b] < xs[b - 1]; b--) {
                int t = xs[b];
                xs[b] = xs[b - 1];
                xs[b - 1] = t;
            }
        }
        for (int k = 0; k + 1 < n; k += 2) {
            tft.drawFastHLine(cx + xs[k], cy + y, xs[k + 1] - xs[k] + 1, color);
        }
    }
}

// Upright battery (nub on top) for the shed, centered vertically on cy.
constexpr int VBATT_W = 12;
void drawVerticalBattery(TFT_eSPI &tft, int x, int cy, int percent, uint16_t fillColor) {
    constexpr int H = 20, NUB = 2;
    int y = cy - H / 2 + 1;
    tft.drawRoundRect(x, y, VBATT_W, H, 2, TFT_WHITE);
    tft.fillRect(x + VBATT_W / 2 - 2, y - NUB, 4, NUB, TFT_WHITE);
    int innerH = H - 4;
    int fillH = (innerH * constrain(percent, 0, 100)) / 100;
    tft.fillRect(x + 2, y + 2, VBATT_W - 4, innerH, TFT_BLACK);
    if (fillH > 0) {
        tft.fillRect(x + 2, y + 2 + innerH - fillH, VBATT_W - 4, fillH, fillColor);
    }
}
}  // namespace

void ClockWeatherPage::begin(TFT_eSPI &tftRef, const WeatherManager &weatherRef, const HomePowerManager *powerRef) {
    tft = &tftRef;
    weather = &weatherRef;
    power = powerRef;
    yOff = power ? POWER_ROW_H : 0;
}

void ClockWeatherPage::onShow() {
    clearScreen(*tft);
    lastDrawnHour = -1;
    lastDrawnMinute = -1;
    lastDrawnYday = -1;
    lastWeatherValid = false;
    lastTempDrawn = -9999;
    lastWeatherCodeDrawn = -1;
    lastPowerValid = false;
    lastBatteryDrawn = -9999;
    lastLoadDrawn = -9999;
    lastShedBatteryDrawn = -9999;
    lastShedLoadDrawn = -9999;
}

void ClockWeatherPage::drawPowerRow() {
    if (!power) {
        return;
    }
    const HomePowerData &p = power->data();
    // -1 = no reading (HA unknown/unavailable): drawn as "--", not as 0.
    const int batt = p.batteryKnown ? p.batteryPercent : -1;
    const int load = p.loadKnown ? p.loadWatts : -1;
    const bool showShed = p.shedConfigured;
    const int shedBatt = p.shedBatteryKnown ? p.shedBatteryPercent : -1;
    const int shedLoad = p.shedLoadKnown ? p.shedLoadWatts : -1;
    if (p.valid == lastPowerValid && batt == lastBatteryDrawn && load == lastLoadDrawn &&
        shedBatt == lastShedBatteryDrawn && shedLoad == lastShedLoadDrawn) {
        return;
    }
    lastPowerValid = p.valid;
    lastBatteryDrawn = batt;
    lastLoadDrawn = load;
    lastShedBatteryDrawn = shedBatt;
    lastShedLoadDrawn = shedLoad;

    tft->fillRect(0, 0, SCREEN_W, POWER_ROW_H, TFT_BLACK);
    if (!p.valid) {
        return;
    }

    const int mid = POWER_ROW_H / 2;
    char battTxt[8], shedBattTxt[8], loadTxt[10], shedLoadTxt[10];
    auto fmt = [](char *out, size_t n, int v, const char *unit) {
        if (v >= 0) {
            snprintf(out, n, "%d%s", v, unit);
        } else {
            snprintf(out, n, "--");
        }
    };
    fmt(battTxt, sizeof(battTxt), batt, "%");
    fmt(shedBattTxt, sizeof(shedBattTxt), shedBatt, "%");
    fmt(loadTxt, sizeof(loadTxt), load, "W");
    fmt(shedLoadTxt, sizeof(shedLoadTxt), shedLoad, "W");

    // Left: [horizontal battery] EG4 %   [upright battery] shed %
    // Right: [hollow bolt] shed W   [solid bolt] EG4 W
    constexpr int BATT_W = 22, ICON_GAP = 8, BLOCK_GAP = 14, SIDE = 10;
    const int leftX = sx(SIDE);
    // Font 4 when everything fits on the row (worst case sums the four strings),
    // otherwise the smaller font 2 -- the 320-px boards can run out of room.
    auto rowWidth = [&](int font) {
        int w = leftX + BATT_W + ICON_GAP + tft->textWidth(battTxt, font) + SIDE + BOLT_W + ICON_GAP +
                tft->textWidth(loadTxt, font);
        if (showShed) {
            w += BLOCK_GAP + VBATT_W + ICON_GAP + tft->textWidth(shedBattTxt, font) + BLOCK_GAP + BOLT_W +
                 ICON_GAP + tft->textWidth(shedLoadTxt, font);
        }
        return w + BLOCK_GAP;  // keep a gap between the left and right groups
    };
    const int font = rowWidth(4) <= SCREEN_W ? 4 : 2;

    uint16_t battColor = batt >= 0 ? batteryColor(*tft, batt) : TFT_DARKGREY;
    drawBatteryIcon(*tft, leftX, mid - 6, batt >= 0 ? batt : 0, battColor);
    tft->setTextDatum(ML_DATUM);
    tft->setTextColor(battColor, TFT_BLACK);
    int x = leftX + BATT_W + ICON_GAP;
    x += tft->drawString(battTxt, x, mid, font);
    if (showShed) {
        x += BLOCK_GAP;
        uint16_t sc = shedBatt >= 0 ? batteryColor(*tft, shedBatt) : TFT_DARKGREY;
        drawVerticalBattery(*tft, x, mid, shedBatt >= 0 ? shedBatt : 0, sc);
        x += VBATT_W + ICON_GAP;
        tft->setTextColor(sc, TFT_BLACK);
        tft->drawString(shedBattTxt, x, mid, font);
    }

    tft->setTextDatum(MR_DATUM);
    int rx = SCREEN_W - sx(SIDE);
    uint16_t loadColor = load >= 0 ? TFT_ORANGE : TFT_DARKGREY;
    tft->setTextColor(loadColor, TFT_BLACK);
    rx -= tft->drawString(loadTxt, rx, mid, font) + ICON_GAP + BOLT_W / 2;
    drawBolt(*tft, rx, mid, loadColor, false);
    rx -= BOLT_W / 2;
    if (showShed) {
        rx -= BLOCK_GAP;
        uint16_t shedColor = shedLoad >= 0 ? TFT_ORANGE : TFT_DARKGREY;
        tft->setTextColor(shedColor, TFT_BLACK);
        rx -= tft->drawString(shedLoadTxt, rx, mid, font) + ICON_GAP + BOLT_W / 2;
        drawBolt(*tft, rx, mid, shedColor, true);
    }
    tft->setTextDatum(TL_DATUM);
}

void ClockWeatherPage::drawTime(const struct tm &timeinfo) {
    if (timeinfo.tm_hour == lastDrawnHour && timeinfo.tm_min == lastDrawnMinute) {
        return;
    }
    lastDrawnHour = timeinfo.tm_hour;
    lastDrawnMinute = timeinfo.tm_min;

    tft->fillRect(0, 2 + yOff, SCREEN_W, sy(102), TFT_BLACK);

    int hour12 = timeinfo.tm_hour % 12;
    if (hour12 == 0) {
        hour12 = 12;
    }
    char buf[8];
    snprintf(buf, sizeof(buf), "%d:%02d", hour12, timeinfo.tm_min);
    const char *ampm = timeinfo.tm_hour < 12 ? "AM" : "PM";

    // Center the whole "time + AM/PM" group instead of anchoring it to a
    // fixed left edge -- a fixed anchor made the group visibly jump right
    // whenever the hour went from one digit to two (9:01 vs 10:00).
    tft->setTextSize(2);
    int timeW = tft->textWidth(buf, 7);
    tft->setTextSize(1);
    int ampmW = tft->textWidth(ampm, 4);
    constexpr int GAP = 8;
    constexpr int RIGHT_MARGIN = 6;
    // True bounding-box center reads as slightly left, since the eye
    // weighs the big digits more than the small AM/PM suffix -- nudged
    // right a bit to compensate, but clamped so a wide time (e.g. "12:59")
    // can't push the AM/PM suffix past the right edge of the panel.
    int startX = (SCREEN_W - (timeW + GAP + ampmW)) / 2 + 10;
    int maxStartX = SCREEN_W - RIGHT_MARGIN - ampmW - GAP - timeW;
    startX = min(startX, maxStartX);

    tft->setTextColor(nightMode ? dimRed(*tft) : TFT_CYAN, TFT_BLACK);
    tft->setTextDatum(ML_DATUM);
    tft->setTextSize(2);
    tft->drawString(buf, startX, sy(59) + yOff, 7);
    tft->setTextSize(1);

    tft->drawString(ampm, startX + timeW + GAP, sy(59) + yOff, 4);
    tft->setTextDatum(TL_DATUM);
}

void ClockWeatherPage::drawDate(const struct tm &timeinfo) {
    if (timeinfo.tm_yday == lastDrawnYday) {
        return;
    }
    lastDrawnYday = timeinfo.tm_yday;

    tft->fillRect(0, sy(104) + yOff, SCREEN_W, sy(30), TFT_BLACK);
    char buf[40];
    strftime(buf, sizeof(buf), "%A, %B %d", &timeinfo);

    tft->setTextColor(nightMode ? dimRed(*tft) : TFT_GREEN, TFT_BLACK);
    tft->setTextDatum(MC_DATUM);
    tft->drawString(buf, SCREEN_CX, sy(119) + yOff, 4);
    tft->setTextDatum(TL_DATUM);

    tft->drawFastHLine(SCREEN_CX - 70, sy(138) + yOff, 140, TFT_DARKGREY);
}

void ClockWeatherPage::drawWeather() {
    const WeatherData &w = weather->data();
    int roundedTemp = static_cast<int>(lroundf(w.currentTempF));

    if (w.valid == lastWeatherValid && roundedTemp == lastTempDrawn && w.weatherCode == lastWeatherCodeDrawn) {
        return;
    }
    lastWeatherValid = w.valid;
    lastTempDrawn = roundedTemp;
    lastWeatherCodeDrawn = w.weatherCode;

    tft->fillRect(0, WEATHER_Y0 + yOff, SCREEN_W, WEATHER_H, TFT_BLACK);

    if (!w.valid) {
        tft->setTextColor(TFT_WHITE, TFT_BLACK);
        tft->setTextDatum(MC_DATUM);
        tft->drawString("Weather unavailable", SCREEN_CX, WEATHER_Y0 + yOff + WEATHER_H / 2, 4);
        tft->setTextDatum(TL_DATUM);
        return;
    }

    int cy = WEATHER_Y0 + yOff + WEATHER_H / 2;
    int iconOverride = nightMode ? static_cast<int>(dimRed(*tft)) : -1;
    drawWeatherIcon(*tft, weatherCodeToIcon(w.weatherCode), sx(95), cy - 6, 2, iconOverride);

    char buf[16];
    snprintf(buf, sizeof(buf), "%dF", roundedTemp);
    tft->setTextColor(nightMode ? dimRed(*tft) : weatherTempColor(w.currentTempF), TFT_BLACK);
    tft->setTextDatum(ML_DATUM);
    tft->setTextSize(2);
    tft->drawString(buf, sx(155), cy - 10, 4);
    tft->setTextSize(1);

    tft->setTextColor(nightMode ? dimRed(*tft) : TFT_SILVER, TFT_BLACK);
    tft->drawString(weatherCodeToText(w.weatherCode), sx(155), cy + 20, 4);
    tft->setTextDatum(TL_DATUM);
}

void ClockWeatherPage::setNightMode(bool night) {
    if (night == nightMode) {
        return;
    }
    nightMode = night;
    // Force the clock/date/weather text to redraw in the new color scheme
    // even though the underlying values haven't changed.
    lastDrawnHour = -1;
    lastDrawnYday = -1;
    lastTempDrawn = -9999;
    lastWeatherCodeDrawn = -1;
}

void ClockWeatherPage::loop() {
    drawPowerRow();

    struct tm timeinfo;
    if (!getLocalTime(&timeinfo, 100)) {
        return;
    }

    drawTime(timeinfo);
    drawDate(timeinfo);
    drawWeather();
}
