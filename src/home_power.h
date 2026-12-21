#pragma once

#include <Arduino.h>

struct HomePowerData {
    bool valid = false;
    int batteryPercent = 0;
    int loadWatts = 0;
    // False when Home Assistant reports the entity as unknown/unavailable
    // (the value above is then 0 and must not be shown as a real reading).
    bool batteryKnown = false;
    bool loadKnown = false;

    // Victron system in the storage shed ("rusty"), shown next to the EG4
    // readings on the clock page. shedConfigured is false when the SHED_*
    // entities aren't set in secrets.h.
    bool shedConfigured = false;
    bool shedBatteryKnown = false;
    bool shedLoadKnown = false;
    int shedBatteryPercent = 0;
    int shedLoadWatts = 0;

    // Solar/grid detail, for the dedicated solar page -- all from the same
    // EG4 FlexBoss21 integration as battery/load above, fetched together in
    // one request rather than polling the inverter twice.
    int solarWatts = 0;         // current PV production
    float dailyYieldKwh = 0;    // today's production so far
    int gridWatts = 0;          // + = importing from grid, - = exporting
    int batteryPowerWatts = 0;  // + = charging, - = discharging
    String batteryStatus;       // e.g. "Charging" / "Idle"
};

// Rolling 24h of power data in 5-minute buckets, backfilled from Home
// Assistant's history API and kept current from the live poll. Big board only
// (the plain CYDs don't have the RAM to spare and keep the tile layout).
struct PowerHistory {
    static constexpr int SLOTS = 288;       // 24 hours
    static constexpr int SLOT_SEC = 300;    // 5 minutes
    static constexpr int16_t NO_DATA = INT16_MIN;
    enum Series { SOLAR = 0, BATTERY, LOAD, GRID, BATT_POWER, NUM_SERIES };

    int16_t v[NUM_SERIES][SLOTS];
    uint32_t endEpoch = 0;  // end of the newest slot; slot i covers [endEpoch-(SLOTS-i)*300, +300)
    bool valid = false;

    PowerHistory() {
        for (auto &series : v) {
            for (auto &x : series) {
                x = NO_DATA;
            }
        }
    }
};

// Polls the house EG4 battery/inverter system via Home Assistant's
// /api/template endpoint -- one small POST returning several sensor values
// in a single response, no direct Modbus/serial-bridge access.
class HomePowerManager {
public:
    void loop();

    // Returns a locked copy -- safe to call from the render loop while the
    // background task may be mid-write to `current`.
    HomePowerData data() const;

    // Copies the history into `out` under the lock; false if none loaded yet.
    bool history(PowerHistory &out) const;

private:
    HomePowerData current;
    unsigned long lastFetchMs = 0;

    bool fetchNow();

    PowerHistory *hist = nullptr;  // heap (PSRAM-friendly), big board only
    unsigned long lastHistoryMs = 0;
    bool fetchHistory();
    void noteLive(const HomePowerData &d);
};
