#include "solar_page.h"

#include <time.h>

#include <algorithm>
#include "../screen.h"

namespace {
constexpr uint32_t REDRAW_INTERVAL_MS = 1000;

#if defined(CYD_BIG)
constexpr uint32_t FORCE_REDRAW_MS = 60000;  // history moves slowly; redraw the charts about once a minute
uint32_t lastFullDrawMs = 0;

constexpr uint16_t rgb565(int r, int g, int b) {
    return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// Round up to a "nice" axis maximum (1, 2, 5 x 10^k).
float niceMax(float v) {
    if (v <= 1) return 1;
    float mag = 1;
    while (mag * 10 <= v) mag *= 10;
    for (float m : {1.0f, 2.0f, 5.0f, 10.0f}) {
        if (v <= m * mag) return m * mag;
    }
    return 10 * mag;
}

String axisLabel(float v, bool kilo) {
    char b[12];
    if (kilo) {
        snprintf(b, sizeof(b), (v == static_cast<int>(v / 1000) * 1000) ? "%.0fk" : "%.1fk", v / 1000.0f);
    } else {
        snprintf(b, sizeof(b), "%.0f", v);
    }
    return String(b);
}

String hourLabel(uint32_t epoch) {
    time_t t = epoch;
    struct tm tmv;
    localtime_r(&t, &tmv);
    int h12 = tmv.tm_hour % 12 == 0 ? 12 : tmv.tm_hour % 12;
    return String(h12) + (tmv.tm_hour < 12 ? "a" : "p");
}

// One line chart cell. `d` holds `n` points, point i being the 5-minute slot
// starting at firstEpoch + i*SLOT_SEC; the x axis spans [axisStart, axisEnd].
void drawChart(TFT_eSPI &t, int x, int y, int w, int h, const char *title, const String &value, uint16_t color,
               const int16_t *d, int n, uint32_t firstEpoch, uint32_t axisStart, uint32_t axisEnd, float yMin,
               float yMax) {
    t.fillRect(x, y, w, h, TFT_BLACK);
    t.setTextDatum(TL_DATUM);
    t.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    t.drawString(title, x + 2, y, 2);
    t.setTextDatum(TR_DATUM);
    t.setTextColor(color, TFT_BLACK);
    t.drawString(value, x + w - 2, y, 2);

    const int px = x + 28, py = y + 19, pw = w - 32, ph = h - 19 - 11;
    const bool kilo = yMax >= 2000 || yMin <= -2000;
    const uint16_t gridC = rgb565(40, 44, 52), axisC = rgb565(90, 96, 108);
    auto yOf = [&](float v) {
        float f = (v - yMin) / (yMax - yMin);
        return py + ph - 1 - static_cast<int>(constrain(f, 0.0f, 1.0f) * (ph - 1));
    };
    // grid + y labels
    for (int g = 0; g <= 4; g++) {
        float v = yMin + (yMax - yMin) * g / 4;
        int gy = yOf(v);
        t.drawFastHLine(px, gy, pw, g == 0 ? axisC : gridC);
        if (g == 0 || g == 2 || g == 4) {
            t.setTextDatum(MR_DATUM);
            t.setTextColor(rgb565(130, 136, 148), TFT_BLACK);
            t.drawString(axisLabel(v, kilo), px - 3, gy, 1);
        }
    }
    if (yMin < 0 && yMax > 0) {
        t.drawFastHLine(px, yOf(0), pw, rgb565(150, 156, 168));  // zero line (grid export below it)
    }
    // x ticks: start, middle, end
    for (int k = 0; k <= 2; k++) {
        uint32_t e = axisStart + (axisEnd - axisStart) * k / 2;
        int tx = px + static_cast<int>(static_cast<uint64_t>(pw - 1) * k / 2);
        t.drawFastVLine(tx, py, ph, gridC);
        t.setTextDatum(k == 0 ? TL_DATUM : (k == 2 ? TR_DATUM : TC_DATUM));
        t.setTextColor(rgb565(130, 136, 148), TFT_BLACK);
        t.drawString(hourLabel(e), tx, py + ph + 2, 1);
    }
    // data: dim filled area down to the baseline + a 2px bright line
    const uint16_t fillC = rgb565(((color >> 11) & 31) * 255 / 31 / 4, ((color >> 5) & 63) * 255 / 63 / 4, (color & 31) * 255 / 31 / 4);
    const int baseY = yOf(max(0.0f, yMin));
    int prevX = -1, prevY = 0;
    for (int i = 0; i < n; i++) {
        if (d[i] == PowerHistory::NO_DATA) {
            prevX = -1;
            continue;
        }
        uint32_t ep = firstEpoch + i * PowerHistory::SLOT_SEC;
        if (ep < axisStart || ep > axisEnd) {
            continue;
        }
        int cx = px + static_cast<int>(static_cast<uint64_t>(ep - axisStart) * (pw - 1) / (axisEnd - axisStart));
        int cy = yOf(d[i]);
        if (prevX >= 0) {
            for (int fx = prevX; fx <= cx; fx++) {  // fill between the two points
                int fy = prevY + (cy - prevY) * (fx - prevX) / max(1, cx - prevX);
                if (fy < baseY) t.drawFastVLine(fx, fy, baseY - fy, fillC);
                else if (fy > baseY) t.drawFastVLine(fx, baseY, fy - baseY, fillC);
            }
        }
        prevX = cx;
        prevY = cy;
    }
    prevX = -1;
    for (int i = 0; i < n; i++) {
        if (d[i] == PowerHistory::NO_DATA) {
            prevX = -1;
            continue;
        }
        uint32_t ep = firstEpoch + i * PowerHistory::SLOT_SEC;
        if (ep < axisStart || ep > axisEnd) {
            continue;
        }
        int cx = px + static_cast<int>(static_cast<uint64_t>(ep - axisStart) * (pw - 1) / (axisEnd - axisStart));
        int cy = yOf(d[i]);
        if (prevX >= 0) {
            t.drawLine(prevX, prevY, cx, cy, color);
            t.drawLine(prevX, prevY + 1, cx, cy + 1, color);
        }
        prevX = cx;
        prevY = cy;
    }
}
#endif
}  // namespace

void SolarPage::begin(TFT_eSPI &tftRef, const HomePowerManager &powerRef) {
    tft = &tftRef;
    power = &powerRef;
}

void SolarPage::onShow() {
    clearScreen(*tft);
    tft->setTextColor(TFT_WHITE, TFT_BLACK);
    tft->setTextDatum(TC_DATUM);
#if !defined(CYD_BIG)
    tft->drawString("Solar", SCREEN_CX, 4, 4);
#endif
    tft->setTextDatum(TL_DATUM);
    lastDrawMs = 0;
    hasLastDrawn = false;
}

bool SolarPage::sameValues(const HomePowerData &a, const HomePowerData &b) {
    return a.valid == b.valid && a.batteryPercent == b.batteryPercent && a.loadWatts == b.loadWatts &&
           a.solarWatts == b.solarWatts && a.dailyYieldKwh == b.dailyYieldKwh && a.gridWatts == b.gridWatts &&
           a.batteryPowerWatts == b.batteryPowerWatts && a.batteryStatus == b.batteryStatus;
}

void SolarPage::drawTile(int x, int y, int w, int h, const char *label, const String &value, uint16_t color) {
    tft->fillRect(x, y, w, h, TFT_BLACK);
    tft->drawRect(x, y, w, h, TFT_DARKGREY);
    tft->setTextDatum(TC_DATUM);
    tft->setTextColor(TFT_DARKGREY, TFT_BLACK);
    tft->drawString(label, x + w / 2, y + 4, 2);
    tft->setTextColor(color, TFT_BLACK);
    tft->drawString(value, x + w / 2, y + h / 2, 4);
    tft->setTextDatum(TL_DATUM);
}

void SolarPage::drawAll() {
    const HomePowerData &p = power->data();

    if (!p.valid) {
        tft->fillRect(0, sy(30), SCREEN_W, sy(180), TFT_BLACK);
        tft->setTextColor(TFT_WHITE, TFT_BLACK);
        tft->setTextDatum(MC_DATUM);
        tft->drawString("Solar data unavailable", SCREEN_CX, SCREEN_H / 2, 4);
        tft->setTextDatum(TL_DATUM);
        return;
    }

#if defined(CYD_BIG)
    {
        static PowerHistory h;  // static: ~3 KB, keep it off the stack
        constexpr int CW = (SCREEN_W - 12) / 2, CH = (SCREEN_H - NAV_EDGE - 4) / 2;  // 2x2 cells
        const int x1 = 4, x2 = 8 + CW, y1 = 2, y2 = 4 + CH;
        char buf[40];
        const uint16_t green = tft->color565(0x0c, 0xa3, 0x0c);
        if (!power->history(h)) {
            clearScreen(*tft);
            tft->setTextColor(TFT_LIGHTGREY, TFT_BLACK);
            tft->setTextDatum(MC_DATUM);
            tft->drawString("Loading history...", SCREEN_CX, SCREEN_H / 2, 4);
            tft->setTextDatum(TL_DATUM);
            return;
        }
        time_t nowT = time(nullptr);
        struct tm lt;
        localtime_r(&nowT, &lt);
        uint32_t midnight = static_cast<uint32_t>(nowT) - (lt.tm_hour * 3600 + lt.tm_min * 60 + lt.tm_sec);
        const uint32_t firstEpoch = h.endEpoch - PowerHistory::SLOTS * PowerHistory::SLOT_SEC;
        const int N12 = 144;  // 12 hours of 5-minute slots
        const int s12 = PowerHistory::SLOTS - N12;
        const uint32_t first12 = firstEpoch + s12 * PowerHistory::SLOT_SEC;
        const uint32_t axis12End = h.endEpoch, axis12Start = h.endEpoch - 12 * 3600;

        auto maxOf = [&](int series, int from) {
            float m = 0;
            for (int i = from; i < PowerHistory::SLOTS; i++) {
                if (h.v[series][i] != PowerHistory::NO_DATA) m = max<float>(m, h.v[series][i]);
            }
            return m;
        };
        // Axis scale from the 97th percentile, so a few sensor spikes don't flatten the chart.
        auto pctMax = [&](int series, int from) {
            int16_t tmp[PowerHistory::SLOTS];
            int cnt = 0;
            for (int i = from; i < PowerHistory::SLOTS; i++) {
                if (h.v[series][i] != PowerHistory::NO_DATA) tmp[cnt++] = h.v[series][i];
            }
            if (cnt == 0) return 0.0f;
            std::sort(tmp, tmp + cnt);
            return static_cast<float>(max<int16_t>(0, tmp[min(cnt - 1, cnt * 97 / 100)]));
        };
        auto minOf = [&](int series, int from) {
            float m = 0;
            for (int i = from; i < PowerHistory::SLOTS; i++) {
                if (h.v[series][i] != PowerHistory::NO_DATA) m = min<float>(m, h.v[series][i]);
            }
            return m;
        };

        // 1) today's production, 05:00-21:00 so the ramp reads left to right
        snprintf(buf, sizeof(buf), "%dW  %.1fkWh", p.solarWatts, p.dailyYieldKwh);
        drawChart(*tft, x1, y1, CW, CH, "Solar today", buf, TFT_YELLOW, h.v[PowerHistory::SOLAR], PowerHistory::SLOTS,
                  firstEpoch, midnight + 5 * 3600, midnight + 21 * 3600, 0,
                  niceMax(max(1000.0f, pctMax(PowerHistory::SOLAR, 0) * 1.1f)));
        // 2) battery %
        snprintf(buf, sizeof(buf), "%d%% %s", p.batteryPercent, p.batteryStatus.c_str());
        drawChart(*tft, x2, y1, CW, CH, "Battery 12h", buf, green, &h.v[PowerHistory::BATTERY][s12], N12, first12,
                  axis12Start, axis12End, 0, 100);
        // 3) house load
        snprintf(buf, sizeof(buf), "%dW", p.loadWatts);
        drawChart(*tft, x1, y2, CW, CH, "House load 12h", buf, TFT_ORANGE, &h.v[PowerHistory::LOAD][s12], N12, first12,
                  axis12Start, axis12End, 0, niceMax(max(1000.0f, pctMax(PowerHistory::LOAD, s12) * 1.1f)));
        // 4) grid (import above the zero line, export below)
        snprintf(buf, sizeof(buf), "%s %dW", p.gridWatts >= 0 ? "Import" : "Export", abs(p.gridWatts));
        float gmax = niceMax(max(1000.0f, pctMax(PowerHistory::GRID, s12) * 1.1f));
        float gmin = minOf(PowerHistory::GRID, s12) < -300 ? -niceMax(-minOf(PowerHistory::GRID, s12)) : 0;
        drawChart(*tft, x2, y2, CW, CH, "Grid 12h", buf, TFT_CYAN, &h.v[PowerHistory::GRID][s12], N12, first12,
                  axis12Start, axis12End, gmin, gmax);
        return;
    }
#endif
    constexpr int COL1_X = sx(8), COL2_X = sx(164), TILE_W = sx(148), TILE_H = sy(62);
    constexpr int ROW1_Y = sy(30), ROW2_Y = sy(97), ROW3_Y = sy(164);

    char buf[24];
    uint16_t green = tft->color565(0x0c, 0xa3, 0x0c);

    snprintf(buf, sizeof(buf), "%dW", p.solarWatts);
    drawTile(COL1_X, ROW1_Y, TILE_W, TILE_H, "CURRENT PRODUCTION", buf, TFT_YELLOW);

    snprintf(buf, sizeof(buf), "%.1fkWh", p.dailyYieldKwh);
    drawTile(COL2_X, ROW1_Y, TILE_W, TILE_H, "TODAY'S PRODUCTION", buf, TFT_YELLOW);

    snprintf(buf, sizeof(buf), "%d%%", p.batteryPercent);
    drawTile(COL1_X, ROW2_Y, TILE_W, TILE_H, "BATTERY LEVEL", buf, green);

    snprintf(buf, sizeof(buf), "%dW", p.loadWatts);
    drawTile(COL2_X, ROW2_Y, TILE_W, TILE_H, "HOUSE LOAD", buf, TFT_ORANGE);

    const char *gridLabel = p.gridWatts >= 0 ? "GRID IMPORT" : "GRID EXPORT";
    snprintf(buf, sizeof(buf), "%dW", abs(p.gridWatts));
    drawTile(COL1_X, ROW3_Y, TILE_W, TILE_H, gridLabel, buf, TFT_CYAN);

    snprintf(buf, sizeof(buf), "%dW", abs(p.batteryPowerWatts));
    drawTile(COL2_X, ROW3_Y, TILE_W, TILE_H, p.batteryStatus.length() ? p.batteryStatus.c_str() : "BATTERY POWER", buf, green);
}

void SolarPage::loop() {
    uint32_t now = millis();
    if (hasLastDrawn && (now - lastDrawMs) < REDRAW_INTERVAL_MS) {
        return;
    }
    lastDrawMs = now;

    HomePowerData current = power->data();
#if defined(CYD_BIG)
    bool stale = now - lastFullDrawMs > FORCE_REDRAW_MS;
    if (hasLastDrawn && sameValues(current, lastDrawn) && !stale) {
        return;
    }
    lastFullDrawMs = now;
#else
    if (hasLastDrawn && sameValues(current, lastDrawn)) {
        return;
    }
#endif
    hasLastDrawn = true;
    lastDrawn = current;
    drawAll();
}
