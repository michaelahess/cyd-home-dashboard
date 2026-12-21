#pragma once

// Persisted (NVS) daytime backlight level, as a percentage of full duty.
// Night dimming (night_settings.h) is applied on top of this and is capped at
// this value, so night can never be brighter than day.
namespace BrightnessSettings {
constexpr int MIN_PERCENT = 10;
constexpr int MAX_PERCENT = 100;
constexpr int STEP_PERCENT = 10;

int percent();             // loads from NVS on first call, cached after
void setPercent(int pct);  // clamped to [MIN_PERCENT, MAX_PERCENT], persists immediately
}  // namespace BrightnessSettings
