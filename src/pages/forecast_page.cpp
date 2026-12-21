#include "forecast_page.h"
#include "../screen.h"

#include "weather_icon.h"

namespace {
constexpr int ROW_Y0 = sy(34);
constexpr int ROW_H = sy(41);
constexpr uint16_t STRIPE_COLOR = 0x18E3;  // faint dark blue-grey, barely-there row banding
}  // namespace

void ForecastPage::begin(TFT_eSPI &tftRef, const WeatherManager &weatherRef) {
    tft = &tftRef;
    weather = &weatherRef;
}

void ForecastPage::onShow() {
    clearScreen(*tft);
    tft->setTextColor(TFT_WHITE, TFT_BLACK);
    tft->setTextDatum(TC_DATUM);
    tft->drawString("5-Day Forecast", SCREEN_CX, sy(6), 4);
    tft->drawFastHLine(sx(60), sy(30), sx(200), TFT_DARKGREY);
    tft->setTextDatum(TL_DATUM);
    drawnOnce = false;
    lastValid = false;
}

void ForecastPage::drawRow(int rowIndex, const DailyForecast &day) {
    int y = ROW_Y0 + rowIndex * ROW_H;
    uint16_t bg = (rowIndex % 2 == 1) ? STRIPE_COLOR : TFT_BLACK;
    tft->fillRect(0, y, SCREEN_W, ROW_H, bg);

    int cy = y + ROW_H / 2;

    tft->setTextColor(TFT_WHITE, bg);
    tft->setTextDatum(ML_DATUM);
    tft->drawString(day.dayLabel, sx(14), cy, 4);

    drawWeatherIcon(*tft, weatherCodeToIcon(day.weatherCode), sx(100), cy, 1);

    // High in a warm colour, low in a cold one, each scaled by its own value:
    // "40 / 19 F" drawn as three coloured pieces, the group centred.
    char hi[8], lo[8];
    snprintf(hi, sizeof(hi), "%d", static_cast<int>(lroundf(day.tempMaxF)));
    snprintf(lo, sizeof(lo), "%d", static_cast<int>(lroundf(day.tempMinF)));
    int wHi = tft->textWidth(hi, 4), wSep = tft->textWidth(" / ", 4), wLo = tft->textWidth(lo, 4), wF = tft->textWidth(" F", 4);
    int x = sx(195) - (wHi + wSep + wLo + wF) / 2;
    tft->setTextDatum(ML_DATUM);
    tft->setTextColor(weatherHighColor(day.tempMaxF), bg);
    tft->drawString(hi, x, cy, 4);
    tft->setTextColor(TFT_DARKGREY, bg);
    tft->drawString(" / ", x + wHi, cy, 4);
    tft->setTextColor(weatherLowColor(day.tempMinF), bg);
    tft->drawString(lo, x + wHi + wSep, cy, 4);
    tft->setTextColor(TFT_DARKGREY, bg);
    tft->drawString(" F", x + wHi + wSep + wLo, cy, 4);
    char buf[24];

    tft->setTextColor(TFT_SKYBLUE, bg);
    snprintf(buf, sizeof(buf), "%d%%", day.precipProbability);
    tft->setTextDatum(MR_DATUM);
    tft->drawString(buf, SCREEN_W - 15, cy, 4);

    tft->setTextDatum(TL_DATUM);
}

void ForecastPage::drawAll() {
    const WeatherData &w = weather->data();
    drawnOnce = true;
    lastValid = w.valid;

    if (!w.valid) {
        tft->fillRect(0, ROW_Y0, SCREEN_W, WeatherData::NUM_DAYS * ROW_H, TFT_BLACK);
        tft->setTextColor(TFT_WHITE, TFT_BLACK);
        tft->setTextDatum(MC_DATUM);
        tft->drawString("Weather unavailable", SCREEN_CX, ROW_Y0 + sy(80), 4);
        tft->setTextDatum(TL_DATUM);
        return;
    }

    for (int i = 0; i < WeatherData::NUM_DAYS; i++) {
        drawRow(i, w.daily[i]);
    }
}

void ForecastPage::loop() {
    if (!drawnOnce || weather->data().valid != lastValid) {
        drawAll();
    }
}
