#include "weather_icon.h"

namespace {
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
    return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

struct Stop {
    float t;
    uint8_t r, g, b;
};

template <size_t N>
uint16_t ramp(const Stop (&stops)[N], float v) {
    if (v <= stops[0].t) {
        return rgb(stops[0].r, stops[0].g, stops[0].b);
    }
    for (size_t i = 1; i < N; i++) {
        if (v <= stops[i].t) {
            float f = (v - stops[i - 1].t) / (stops[i].t - stops[i - 1].t);
            return rgb(stops[i - 1].r + (stops[i].r - stops[i - 1].r) * f,
                       stops[i - 1].g + (stops[i].g - stops[i - 1].g) * f,
                       stops[i - 1].b + (stops[i].b - stops[i - 1].b) * f);
        }
    }
    return rgb(stops[N - 1].r, stops[N - 1].g, stops[N - 1].b);
}

void drawCloudBase(TFT_eSPI &tft, int cx, int cy, int s, int dy, uint16_t color) {
    tft.fillCircle(cx - 6 * s, cy - 4 * s + dy, 7 * s, color);
    tft.fillCircle(cx + 4 * s, cy - 7 * s + dy, 8 * s, color);
    tft.fillCircle(cx + 12 * s, cy - 4 * s + dy, 6 * s, color);
    tft.fillRoundRect(cx - 8 * s, cy - 4 * s + dy, 26 * s, 8 * s, 4 * s, color);
}
}  // namespace

uint16_t weatherLowColor(float f) {
    static const Stop stops[] = {{0, 70, 100, 255}, {20, 80, 150, 255}, {32, 110, 195, 255}, {50, 150, 225, 255}, {70, 190, 240, 255}};
    return ramp(stops, f);
}

uint16_t weatherHighColor(float f) {
    static const Stop stops[] = {{20, 255, 235, 150}, {45, 255, 205, 70}, {65, 255, 155, 35}, {80, 255, 105, 25}, {95, 255, 55, 35}};
    return ramp(stops, f);
}

uint16_t weatherTempColor(float f) {
    static const Stop stops[] = {{10, 80, 120, 255}, {32, 110, 200, 255}, {55, 120, 230, 170}, {70, 255, 215, 70}, {85, 255, 125, 35}, {100, 255, 55, 40}};
    return ramp(stops, f);
}

void drawWeatherIcon(TFT_eSPI &tft, WeatherIcon icon, int cx, int cy, int scale, int monochromeOverride) {
    int s = scale;
    bool mono = monochromeOverride >= 0;
    auto pick = [&](uint16_t normal) { return mono ? static_cast<uint16_t>(monochromeOverride) : normal; };

    switch (icon) {
        case WeatherIcon::SUN: {
            uint16_t body = pick(rgb(255, 205, 20));
            uint16_t rays = pick(rgb(255, 160, 0));
            tft.fillCircle(cx, cy, 9 * s, body);
            for (int a = 0; a < 360; a += 45) {
                float rad = a * PI / 180.0f;
                int x0 = cx + static_cast<int>(cosf(rad) * 12 * s);
                int y0 = cy + static_cast<int>(sinf(rad) * 12 * s);
                int x1 = cx + static_cast<int>(cosf(rad) * 17 * s);
                int y1 = cy + static_cast<int>(sinf(rad) * 17 * s);
                tft.drawLine(x0, y0, x1, y1, rays);
                tft.drawLine(x0 + 1, y0, x1 + 1, y1, rays);
            }
            break;
        }
        case WeatherIcon::PARTLY_CLOUDY: {
            uint16_t sun = pick(rgb(255, 205, 20));
            uint16_t cloud = pick(rgb(205, 215, 230));
            tft.fillCircle(cx - 6 * s, cy - 4 * s, 7 * s, sun);
            tft.fillCircle(cx + 2 * s, cy + 2 * s, 8 * s, cloud);
            tft.fillCircle(cx + 10 * s, cy + 2 * s, 6 * s, cloud);
            tft.fillRoundRect(cx - 6 * s, cy + 2 * s, 22 * s, 9 * s, 4 * s, cloud);
            break;
        }
        case WeatherIcon::CLOUDY: {
            uint16_t cloud = pick(rgb(150, 160, 178));
            tft.fillCircle(cx - 6 * s, cy, 8 * s, cloud);
            tft.fillCircle(cx + 4 * s, cy - 4 * s, 9 * s, cloud);
            tft.fillCircle(cx + 12 * s, cy, 7 * s, cloud);
            tft.fillRoundRect(cx - 10 * s, cy, 28 * s, 9 * s, 4 * s, cloud);
            break;
        }
        case WeatherIcon::FOG: {
            uint16_t cloud = pick(rgb(170, 180, 195));
            uint16_t haze = pick(rgb(215, 225, 235));
            tft.fillCircle(cx - 6 * s, cy - 3 * s, 7 * s, cloud);
            tft.fillCircle(cx + 4 * s, cy - 6 * s, 8 * s, cloud);
            tft.fillCircle(cx + 12 * s, cy - 3 * s, 6 * s, cloud);
            tft.fillRoundRect(cx - 9 * s, cy - 3 * s, 27 * s, 7 * s, 3 * s, cloud);
            for (int i = 0; i < 3; i++) {
                tft.fillRoundRect(cx - 10 * s + (i % 2) * 3 * s, cy + (6 + i * 4) * s / 1 - 2 * s, 24 * s, 2 * s, s, haze);
            }
            break;
        }
        case WeatherIcon::RAIN: {
            uint16_t cloud = pick(rgb(105, 125, 160));
            uint16_t drop = pick(rgb(50, 170, 255));
            drawCloudBase(tft, cx, cy, s, 0, cloud);
            for (int i = 0; i < 3; i++) {
                int x = cx - 4 * s + i * 7 * s;
                tft.drawLine(x, cy + 8 * s, x - 2 * s, cy + 15 * s, drop);
                tft.drawLine(x + 1, cy + 8 * s, x - 1, cy + 15 * s, drop);
            }
            break;
        }
        case WeatherIcon::SNOW: {
            uint16_t cloud = pick(rgb(165, 185, 215));
            uint16_t flake = pick(rgb(255, 255, 255));
            drawCloudBase(tft, cx, cy, s, 0, cloud);
            for (int i = 0; i < 3; i++) {
                int x = cx - 4 * s + i * 7 * s;
                int y = cy + (i % 2 ? 13 : 10) * s;
                tft.drawFastHLine(x - 2 * s, y, 4 * s + 1, flake);
                tft.drawFastVLine(x, y - 2 * s, 4 * s + 1, flake);
                tft.drawLine(x - s, y - s, x + s, y + s, flake);
                tft.drawLine(x - s, y + s, x + s, y - s, flake);
            }
            break;
        }
        case WeatherIcon::STORM: {
            uint16_t cloud = pick(rgb(85, 92, 115));
            uint16_t bolt = pick(rgb(255, 225, 0));
            drawCloudBase(tft, cx, cy, s, 0, cloud);
            int bx = cx + 2 * s;
            int by = cy + 6 * s;
            tft.fillTriangle(bx, by, bx + 6 * s, by, bx, by + 8 * s, bolt);
            tft.fillTriangle(bx, by + 8 * s, bx + 6 * s, by, bx + 6 * s, by + 8 * s, bolt);
            break;
        }
    }
}
