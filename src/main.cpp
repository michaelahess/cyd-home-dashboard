#include <Arduino.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include <Wire.h>
#include <time.h>

#include "beep.h"
#include "brightness_settings.h"
#include "screen.h"
#include "big_display.h"
#include "data_mutex.h"
#include "display_settings.h"
#include "fish_pump.h"
#include "ha_client.h"
#include "home_power.h"
#include "hvac_zones.h"
#include "light_sensor.h"
#include "night_settings.h"
#include "ota.h"
#include "pages/camera_page.h"
#include "pages/clock_weather_page.h"
#include "pages/forecast_page.h"
#include "pages/hvac_page.h"
#include "pages/page.h"
#include "pages/pump_page.h"
#include "pages/settings_page.h"
#include "pages/solar_page.h"
#include "pages/tank_page.h"
#include "pages/tesla_page.h"
#include "pages/uptime_page.h"
#include "status_led.h"
#include "tank_temps.h"
#include "tesla.h"
#include "touch.h"
#include "unifi_camera.h"
#include "uptime_kuma.h"
#include "weather.h"
#include "windows_status.h"

// Build profile -- one per physical display, picked by the PlatformIO
// environment (see platformio.ini):
//   pio run -e cyd-solar  -> CYD_PROFILE_SOLAR: clock with house battery/load
//                            row, forecast, Solar page, Tesla, HVAC, status
//   pio run -e cyd-fish   -> CYD_PROFILE_FISH:  clock, forecast, two Tank
//                            Temps pages, Pump page, Tesla, HVAC, status
// Both share one secrets.h.
#if defined(CYD_PROFILE_SOLAR) == defined(CYD_PROFILE_FISH)
#error "Build exactly one profile: pio run -e cyd-solar  or  pio run -e cyd-fish"
#endif

namespace {
constexpr uint32_t LOOP_INTERVAL_MS = 20;
constexpr uint32_t NETWORK_TASK_STACK_BYTES = 12288;

TFT_eSPI tft;
#if defined(CYD_BIG)
// Mike Solar Big: pages draw the native 480x272 UI into this off-screen sprite and
// BigDisplay copies it to the panel (see big_display.cpp).
TFT_eSprite spr(&tft);
TFT_eSPI &ui = spr;
#else
TFT_eSPI &ui = tft;
#endif
TouchTap touch;
LightSensor lightSensor;
WeatherManager weatherManager;
HomePowerManager homePowerManager;
FishPumpManager fishPumpManager;
TankManager tankManager;
HvacZonesManager hvacZonesManager;
TeslaManager teslaManager;
UptimeKumaManager uptimeKumaManager;
UnifiCameraManager unifiCameraManager;
WindowsStatusManager windowsStatusManager;
Beeper beeper;
StatusLed statusLed;

ClockWeatherPage clockWeatherPage;
ForecastPage forecastPage;
SolarPage solarPage;
TankPage tankPage1;
TankPage tankPage2;
PumpPage pumpPage;
TeslaPage teslaPage;
HvacPage hvacPage;
UptimePage uptimePage;
CameraPage cameraPage;
SettingsPage settingsPage;

// Built at boot from whichever integrations secrets.h has configured (see
// buildPageList()) -- a user who hasn't set up Home Assistant
// just doesn't get those pages instead of seeing broken/empty ones.
constexpr int MAX_PAGES = 12;
Page *pages[MAX_PAGES];
int numPages = 0;
int currentPage = 0;
// Return to the home (clock) page after this long without a tap, except on the
// camera page, which is meant to be left up.
constexpr uint32_t HOME_TIMEOUT_MS = 30UL * 1000UL;
uint32_t lastActivityMs = 0;

// The BOOT button (GPIO0) doubles as a rotation toggle at runtime -- it's
// only needed held-down at power-on to force the flashing bootloader, so
// reading it as a plain button the rest of the time is safe. Rotation
// state itself lives in DisplaySettings (shared with the Settings page's
// on-screen "Rotate" button).
constexpr int BOOT_BTN_PIN = 0;
constexpr uint32_t BOOT_BTN_DEBOUNCE_MS = 50;

#if defined(CYD_BIG)
constexpr int BACKLIGHT_PIN = 1;
#else
constexpr int BACKLIGHT_PIN = 21;
#endif
constexpr int BACKLIGHT_FULL_DUTY = 255;

bool isNightHour(int hour) {
    return hour >= 21 || hour < 6;
}

// Last day/night decision, kept in RTC memory so it survives a software reset
// (OTA update, crash, watchdog). Without it a reboot always came up at full
// daytime brightness and stayed there until WiFi + NTP supplied a valid
// clock, which is a bright flash at night. Unknown (cold power-up) is
// treated as night: briefly dim in the daytime beats a flash in the dark.
constexpr uint32_t NIGHT_STATE_MAGIC = 0x4E495445;  // "NITE"
RTC_NOINIT_ATTR uint32_t g_nightStateMagic;
RTC_NOINIT_ATTR bool g_lastNight;

bool lastKnownNight() {
    return g_nightStateMagic == NIGHT_STATE_MAGIC ? g_lastNight : true;
}

void rememberNight(bool night) {
    g_lastNight = night;
    g_nightStateMagic = NIGHT_STATE_MAGIC;
}

void switchPage(int newIndex) {
    currentPage = (newIndex + numPages) % numPages;
    lastActivityMs = millis();
#if defined(CYD_BIG)
    BigDisplay::clear();  // wipe the margins / any full-screen camera frame
#endif
    pages[currentPage]->onShow();
}

enum class PageId { CLOCK, FORECAST, SOLAR, TANKS1, TANKS2, PUMP, TESLA, HVAC, CAMERA, UPTIME, SETTINGS };

// The swipe/tap order for each profile. Reorder a list to change the order
// pages appear in -- that's the whole mechanism, no other code needs to
// change. Entries for an integration you haven't configured in secrets.h are
// skipped automatically (see buildPageList()), so it's safe to leave them
// listed regardless of which ones apply to you.
#if defined(CYD_PROFILE_SOLAR)
constexpr PageId PAGE_ORDER[] = {
    PageId::CLOCK, PageId::FORECAST, PageId::SOLAR,    PageId::TESLA,
    PageId::HVAC,  PageId::CAMERA,   PageId::UPTIME,   PageId::SETTINGS,
};
#else
constexpr PageId PAGE_ORDER[] = {
    PageId::CLOCK,   PageId::FORECAST, PageId::TANKS1,  PageId::TANKS2,    PageId::PUMP,
    PageId::TESLA,   PageId::HVAC,     PageId::CAMERA,  PageId::UPTIME,  PageId::SETTINGS,
};
#endif

void buildPageList() {
    numPages = 0;
    for (PageId id : PAGE_ORDER) {
        switch (id) {
            case PageId::CLOCK:
                pages[numPages++] = &clockWeatherPage;
                break;
            case PageId::FORECAST:
                pages[numPages++] = &forecastPage;
                break;
            case PageId::SOLAR:
                if (haConfigured()) {
                    pages[numPages++] = &solarPage;
                }
                break;
            case PageId::TANKS1:
                if (haConfigured()) {
                    pages[numPages++] = &tankPage1;
                }
                break;
            case PageId::TANKS2:
                if (haConfigured()) {
                    pages[numPages++] = &tankPage2;
                }
                break;
            case PageId::PUMP:
                if (haConfigured()) {
                    pages[numPages++] = &pumpPage;
                }
                break;
            case PageId::TESLA:
                if (haConfigured()) {
                    pages[numPages++] = &teslaPage;
                }
                break;
            case PageId::HVAC:
                if (haConfigured()) {
                    pages[numPages++] = &hvacPage;
                }
                break;
            case PageId::CAMERA:
                if (UnifiCameraManager::configured()) {
                    pages[numPages++] = &cameraPage;
                }
                break;
            case PageId::UPTIME:
                if (UptimeKumaManager::configured()) {
                    pages[numPages++] = &uptimePage;
                }
                break;
            case PageId::SETTINGS:
                pages[numPages++] = &settingsPage;
                break;
        }
    }
}

// Runs on the other core so a slow HTTP fetch never blocks touch polling or
// drawing in loop() -- that blocking was exactly what made the UI briefly
// stop responding to touch on pages that had just fetched new data.
void networkTask(void * /*pvParameters*/) {
    // A network call fired from this task right at the instant Wi-Fi
    // finished connecting hit a real lwIP assertion once during testing
    // ("Required to lock TCPIP core functionality" in sys_untimeout) --
    // lwIP's own post-connect housekeeping isn't necessarily done the
    // instant the CONNECTED status/event fires. Waiting a couple seconds
    // past that transition before this task's first fetch avoids landing
    // in that window; it's a mitigation for a timing race, not a proven
    // fix, but the device auto-recovers via reboot if it ever recurs.
    constexpr uint32_t WIFI_SETTLE_MS = 2000;
    bool wasConnected = false;
    uint32_t connectedAtMs = 0;

    for (;;) {
        bool connected = (WiFi.status() == WL_CONNECTED);
        if (connected && !wasConnected) {
            connectedAtMs = millis();
        }
        wasConnected = connected;

        // The real race (decoded from the crash backtrace): SNTP's pending DNS
        // lookup for pool.ntp.org gets completed from this task when the first
        // hostByName() clears the DNS cache, tripping the lwIP assertion. Once
        // the clock is set, SNTP has no lookup pending, so wait for that. The
        // 30 s fallback keeps local data flowing if there is no internet.
        constexpr uint32_t CLOCK_WAIT_MAX_MS = 30000;
        bool clockSet = time(nullptr) > 1483228800;  // 2017-01-01
        bool ready = (millis() - connectedAtMs) > WIFI_SETTLE_MS &&
                     (clockSet || (millis() - connectedAtMs) > CLOCK_WAIT_MAX_MS);
        if (connected && !otaInProgress() && ready) {
            weatherManager.loop();
#if defined(CYD_PROFILE_SOLAR)
            homePowerManager.loop();
#else
            fishPumpManager.loop();
            tankManager.loop();
#endif
            hvacZonesManager.loop();
            teslaManager.loop();
            uptimeKumaManager.loop();
            unifiCameraManager.loop();
            windowsStatusManager.loop();
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}
}  // namespace

void setup() {
    Serial.begin(115200);

    pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
    bool flipped = DisplaySettings::flipped();

#if defined(CYD_BIG)
    BigDisplay::begin(flipped);
    spr.setColorDepth(16);
    spr.createSprite(BigDisplay::UI_W, BigDisplay::UI_H);  // lands in PSRAM
    spr.fillSprite(TFT_BLACK);
#else
    tft.init();
    tft.setRotation(flipped ? 3 : 1);  // landscape; BOOT button / Settings page toggles this
    tft.invertDisplay(true);  // this panel batch renders colors inverted otherwise
    tft.fillScreen(TFT_BLACK);
#endif

    ledcAttach(BACKLIGHT_PIN, 20000, 8);
    {
        // Start at the remembered day/night level, not always full day brightness.
        int dayDuty = BACKLIGHT_FULL_DUTY * BrightnessSettings::percent() / 100;
        int nightDuty = min(static_cast<int>(NightSettings::percent() / 100.0f * BACKLIGHT_FULL_DUTY), dayDuty);
        ledcWrite(BACKLIGHT_PIN, lastKnownNight() ? nightDuty : dayDuty);
    }

    touch.begin();
    if (!touch.isCalibrated()) {
        // First boot on this unit (or NVS was erased) -- run the same
        // calibration flow the Settings page's "Recalibrate Touch" button
        // uses, so a fresh board is usable out of the box without needing
        // a separate compile flag or reflash.
        touch.calibrate(tft);
    }

    lightSensor.begin();
    beeper.begin();
    statusLed.begin();

#if defined(CYD_PROFILE_SOLAR)
    clockWeatherPage.begin(ui, weatherManager, &homePowerManager);
#else
    clockWeatherPage.begin(ui, weatherManager);
#endif
    forecastPage.begin(ui, weatherManager);
    solarPage.begin(ui, homePowerManager);
    tankPage1.begin(ui, tankManager, 0, 4);
    tankPage2.begin(ui, tankManager, 4, 3);
    pumpPage.begin(ui, fishPumpManager);
    teslaPage.begin(ui, teslaManager);
    hvacPage.begin(ui, hvacZonesManager, beeper, weatherManager);
    uptimePage.begin(ui, uptimeKumaManager);
    cameraPage.begin(ui, unifiCameraManager);
    settingsPage.begin(ui, touch, beeper);

    buildPageList();
    pages[currentPage]->onShow();

    g_dataMutex = xSemaphoreCreateMutex();

    weatherManager.begin();
    uptimeKumaManager.begin();

    xTaskCreatePinnedToCore(networkTask, "network", NETWORK_TASK_STACK_BYTES, nullptr, 1, nullptr, 0);
}

#if defined(CYD_BIG)
// USB-serial debug commands for the big board (send one character):
//   C  dump the 480x272 panel framebuffer (RGB565, little-endian) between
//      FBBEGIN/FBEND markers, so the screen can be rendered on a computer
//   S  same for the UI sprite (byte-swapped RGB565)
//   n / p  next / previous page      I  scan the touch I2C bus
void handleDebugSerial() {
    while (Serial.available() > 0) {
        int c = Serial.read();
        if (c == 'n') {
            switchPage(currentPage + 1);
        } else if (c == 'p') {
            switchPage(currentPage - 1);
        } else if (c == 'C' || c == 'S') {
            const uint8_t *src = c == 'C' ? reinterpret_cast<const uint8_t *>(BigDisplay::framebuffer())
                                          : static_cast<const uint8_t *>(spr.getPointer());
            if (src == nullptr) {
                continue;
            }
            const size_t total = static_cast<size_t>(BigDisplay::PANEL_W) * BigDisplay::PANEL_H * 2;
            Serial.printf("\nFBBEGIN %c %d %d\n", c, BigDisplay::PANEL_W, BigDisplay::PANEL_H);
            for (size_t off = 0; off < total; off += 1024) {
                Serial.write(src + off, min<size_t>(1024, total - off));
            }
            Serial.print("\nFBEND\n");
        } else if (c == 'F') {
            DisplaySettings::toggleAndReboot();  // flip the saved rotation and reboot
        } else if (c == 'V') {
            Serial.printf("diag: flipped=%d resetReason=%d bootPin=%d uptime=%lus\n", DisplaySettings::flipped(),
                          static_cast<int>(esp_reset_reason()), digitalRead(BOOT_BTN_PIN), millis() / 1000);
        } else if (c == 'i' || c == 'j' || c == 'r' || (c >= '0' && c <= '3')) {
            BigDisplay::debugPanel(static_cast<char>(c));
        } else if (c == 'H') {
            PowerHistory h;
            if (!homePowerManager.history(h)) {
                Serial.print("history: none loaded\n");
            } else {
                Serial.printf("history: endEpoch=%u now=%u\n", h.endEpoch, static_cast<uint32_t>(time(nullptr)));
                const char *names[] = {"solar", "battery", "load", "grid", "battW"};
                for (int sIdx = 0; sIdx < PowerHistory::NUM_SERIES; sIdx++) {
                    int have = 0, mn = 32767, mx = -32768;
                    for (int i = 0; i < PowerHistory::SLOTS; i++) {
                        int16_t x = h.v[sIdx][i];
                        if (x != PowerHistory::NO_DATA) {
                            have++;
                            mn = min<int>(mn, x);
                            mx = max<int>(mx, x);
                        }
                    }
                    Serial.printf("  %-7s slots=%d min=%d max=%d last=%d\n", names[sIdx], have, mn, mx, h.v[sIdx][PowerHistory::SLOTS - 1]);
                }
            }
        } else if (c == 'I') {
            Serial.print("I2C scan (SDA 8 / SCL 4):");
            int found = 0;
            for (int addr = 1; addr < 127; addr++) {
                Wire.beginTransmission(addr);
                if (Wire.endTransmission() == 0) {
                    Serial.printf(" 0x%02X", addr);
                    found++;
                }
            }
            Serial.printf("  -> %d device(s)\n", found);
        }
    }
}
#endif

void loop() {
#if defined(CYD_BIG)
    static bool lateInitDone = false;
    if (!lateInitDone && millis() > 3000) {
        lateInitDone = true;
        Serial.printf("boot diag: flipped=%d resetReason=%d (1=power-on 3=software 11=usb) bootPin=%d\n",
                      DisplaySettings::flipped(), static_cast<int>(esp_reset_reason()), digitalRead(BOOT_BTN_PIN));
    }
#endif
#if defined(CYD_BIG)
    handleDebugSerial();
#endif
    // Serviced every pass (not rate-limited below) so an update is never
    // missed; while one is being received, skip everything else.
    otaLoop();
    if (otaInProgress()) {
        return;
    }

    static uint32_t lastLoopMs = 0;

    uint32_t now = millis();
    if (now - lastLoopMs < LOOP_INTERVAL_MS) {
        return;
    }
    lastLoopMs = now;

    // BOOT button (active-low) toggles display rotation and reboots into
    // it. Edge-triggered off a simple debounce timer rather than every
    // loop iteration the pin reads LOW, since a single press is easily a
    // few hundred ms long at this poll rate.
    static bool lastBootBtnPressed = false;
    static uint32_t bootBtnChangedMs = 0;
    bool bootBtnPressed = (digitalRead(BOOT_BTN_PIN) == LOW);
    // Only act on a press that follows a seen release, so a GPIO0 that reads low
    // at power-up can't flip the saved rotation by itself.
    static bool bootBtnSeenReleased = false;
    if (!bootBtnPressed) {
        bootBtnSeenReleased = true;
    }
    if (bootBtnPressed != lastBootBtnPressed) {
        bootBtnChangedMs = now;
        lastBootBtnPressed = bootBtnPressed;
    }
    if (bootBtnPressed && bootBtnSeenReleased && (now - bootBtnChangedMs) >= BOOT_BTN_DEBOUNCE_MS) {
        DisplaySettings::toggleAndReboot();  // never returns
    }

    lightSensor.loop();
    // Either trigger is enough: the fixed clock window is a safety net in
    // case the light sensor's threshold turns out unreliable (its raw
    // reading is still uncalibrated -- see light_sensor.h). Computed here
    // (not inside ClockWeatherPage) since it also drives backlight dimming
    // on board 2, and needs to keep updating even while a different page
    // is the one currently visible.
    bool night = lightSensor.isDark();
    // Read the clock directly. getLocalTime(&tm, 0) returns false whenever even
    // 1 ms passes before its first check (network task preemption), which used
    // to flip the display to full daytime brightness for a split second.
    struct tm timeinfo;
    time_t nowT = time(nullptr);
    localtime_r(&nowT, &timeinfo);
    if (timeinfo.tm_year > (2016 - 1900)) {
        night = night || isNightHour(timeinfo.tm_hour);
        rememberNight(night);
    } else {
        // Clock not valid yet (just booted, NTP pending): hold the last known
        // state instead of assuming daytime.
        night = night || lastKnownNight();
    }
    clockWeatherPage.setNightMode(night);
    float nightFraction = NightSettings::percent() / 100.0f;
    int dayDuty = BACKLIGHT_FULL_DUTY * BrightnessSettings::percent() / 100;
    int nightDuty = min(static_cast<int>(nightFraction * BACKLIGHT_FULL_DUTY), dayDuty);  // night is never brighter than day
    ledcWrite(BACKLIGHT_PIN, night ? nightDuty : dayDuty);
    statusLed.setBrightness(night ? nightFraction : 1.0f);

    beeper.loop();

    // Priority order (highest first): something down > HVAC actively
    // running > window state > idle/off. Only one color can show at a
    // time, so this is a deliberate choice, not the only reasonable one --
    // easy to reorder if a different priority makes more sense in practice.
    StatusColor led = StatusColor::OFF;
    if (uptimeKumaManager.configLoaded() && uptimeKumaManager.downCount() > 0) {
        led = StatusColor::RED;
    } else if (hvacZonesManager.anyActivelyHeatingOrCooling()) {
        led = StatusColor::PURPLE;
    } else if (windowsStatusManager.hasSensors()) {
        led = windowsStatusManager.anyOpen() ? StatusColor::BLUE : StatusColor::GREEN;
    }
    statusLed.setColor(led);

    TouchEvent ev = touch.poll();
    if (ev.tapped) {
        lastActivityMs = millis();
        bool navAllowed = !pages[currentPage]->blocksPageNav();
#if defined(CYD_BIG)
        if (navAllowed && ev.x >= SCREEN_W) {
            switchPage(ev.y < SCREEN_H / 2 ? currentPage - 1 : currentPage + 1);  // right-hand Up/Down buttons
        } else
#endif
        if (navAllowed && ev.y < NAV_EDGE) {
            switchPage(currentPage - 1);
        } else if (navAllowed && ev.y > SCREEN_H - NAV_EDGE) {
            switchPage(currentPage + 1);
        } else {
            pages[currentPage]->onTap(ev.x, ev.y);
        }
    }

    if (currentPage != 0 && pages[currentPage] != &cameraPage && millis() - lastActivityMs > HOME_TIMEOUT_MS) {
        switchPage(0);
    }

    pages[currentPage]->loop();
#if defined(CYD_BIG)
    BigDisplay::setNavVisible(!pages[currentPage]->blocksPageNav());
    if (!pages[currentPage]->ownsDisplay()) {
        BigDisplay::present(spr.getPointer());
    }
#endif
}
