#include "brightness_settings.h"

#include <Arduino.h>
#include <Preferences.h>

namespace BrightnessSettings {
namespace {
constexpr int DEFAULT_PERCENT = 100;
bool loaded = false;
int cached = DEFAULT_PERCENT;
}  // namespace

int percent() {
    if (!loaded) {
        Preferences prefs;
        prefs.begin("cyd", true);
        cached = constrain(prefs.getInt("daypct", DEFAULT_PERCENT), MIN_PERCENT, MAX_PERCENT);
        prefs.end();
        loaded = true;
    }
    return cached;
}

void setPercent(int pct) {
    cached = constrain(pct, MIN_PERCENT, MAX_PERCENT);
    loaded = true;
    Preferences prefs;
    prefs.begin("cyd", false);
    prefs.putInt("daypct", cached);
    prefs.end();
}
}  // namespace BrightnessSettings
