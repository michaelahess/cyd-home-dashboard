#include "home_power.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <time.h>

#include "data_mutex.h"
#include "ha_client.h"
#include "secrets.h"

#ifndef SHED_BATTERY_SOC
#define SHED_BATTERY_SOC ""
#endif
#ifndef SHED_LOAD_W
#define SHED_LOAD_W ""
#endif

namespace {
// Jinja for one numeric field: the number, or JSON null when HA says
// unknown/unavailable (instead of float(0) turning "no data" into 0).
String numOrNull(const char *entity) {
    String e = String("states('") + entity + "')";
    return "{{ (" + e + " | float) if is_number(" + e + ") else 'null' }}";
}
constexpr unsigned long FETCH_INTERVAL_MS = 30UL * 1000UL;
}  // namespace

void HomePowerManager::loop() {
    if (WiFi.status() != WL_CONNECTED) {
        return;
    }

    unsigned long now = millis();
    if (lastFetchMs != 0 && (now - lastFetchMs) < FETCH_INTERVAL_MS) {
        return;
    }
    lastFetchMs = now;
    fetchNow();
#if defined(CYD_BIG)
    // Backfill at boot (once the clock is set) and resync every 30 minutes.
    if (time(nullptr) > 1700000000 && (lastHistoryMs == 0 || now - lastHistoryMs > 30UL * 60UL * 1000UL)) {
        lastHistoryMs = now;
        fetchHistory();
    }
#endif
}

bool HomePowerManager::fetchNow() {
    // Which Home Assistant entities to read are secrets.h variables -- see
    // POWER_* in secrets.h.example.
    String tpl = "{";
    tpl += "\"battery\": " + numOrNull(POWER_BATTERY_SOC) + ", ";
    tpl += "\"load\": " + numOrNull(POWER_LOAD_W) + ", ";
    const bool shed = SHED_BATTERY_SOC[0] != '\0' || SHED_LOAD_W[0] != '\0';
    if (shed) {
        tpl += "\"shedbatt\": " + (SHED_BATTERY_SOC[0] ? numOrNull(SHED_BATTERY_SOC) : String("null")) + ", ";
        tpl += "\"shedload\": " + (SHED_LOAD_W[0] ? numOrNull(SHED_LOAD_W) : String("null")) + ", ";
    }
    tpl += "\"solar\": {{ states('" + String(POWER_SOLAR_W) + "') | float(0) }}, ";
    tpl += "\"yield\": {{ states('" + String(POWER_YIELD_TODAY_KWH) + "') | float(0) }}, ";
    tpl += "\"grid\": {{ states('" + String(POWER_GRID_W) + "') | float(0) }}, ";
    tpl += "\"battpower\": {{ states('" + String(POWER_BATTERY_W) + "') | float(0) }}, ";
    tpl += "\"battstatus\": \"{{ states('" + String(POWER_BATTERY_STATUS) + "') }}\"";
    tpl += "}";
    JsonDocument doc;
    bool ok = haFetchTemplate(tpl, doc);
    if (!ok) {
        return false;
    }

    HomePowerData snapshot;
    {
    DataLock lock;
    current.batteryKnown = !doc["battery"].isNull();
    current.loadKnown = !doc["load"].isNull();
    current.batteryPercent = static_cast<int>(lroundf(doc["battery"] | 0.0f));
    current.loadWatts = static_cast<int>(lroundf(doc["load"] | 0.0f));
    current.shedConfigured = shed;
    current.shedBatteryKnown = !doc["shedbatt"].isNull();
    current.shedLoadKnown = !doc["shedload"].isNull();
    current.shedBatteryPercent = static_cast<int>(lroundf(doc["shedbatt"] | 0.0f));
    current.shedLoadWatts = static_cast<int>(lroundf(doc["shedload"] | 0.0f));
    current.solarWatts = static_cast<int>(lroundf(doc["solar"] | 0.0f));
    current.dailyYieldKwh = doc["yield"] | 0.0f;
    current.gridWatts = static_cast<int>(lroundf(doc["grid"] | 0.0f));
    current.batteryPowerWatts = static_cast<int>(lroundf(doc["battpower"] | 0.0f));
    current.batteryStatus = doc["battstatus"] | "";
    current.valid = true;
    snapshot = current;
    }  // release the data lock before noteLive(), which takes it again
    noteLive(snapshot);
    return true;
}

HomePowerData HomePowerManager::data() const {
    DataLock lock;
    return current;
}

bool HomePowerManager::history(PowerHistory &out) const {
#if defined(CYD_BIG)
    DataLock lock;
    if (hist == nullptr || !hist->valid) {
        return false;
    }
    out = *hist;
    return true;
#else
    (void)out;
    return false;
#endif
}

#if defined(CYD_BIG)
namespace {
// Days since 1970-01-01 for a proleptic Gregorian date (Howard Hinnant's algorithm).
int64_t daysFromCivil(int y, int m, int d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = static_cast<unsigned>(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

bool parseIsoUtc(const String &ts, int64_t &epoch) {
    int y, mo, d, h, mi, sec;
    if (sscanf(ts.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &sec) != 6) {
        return false;
    }
    epoch = daysFromCivil(y, mo, d) * 86400 + h * 3600 + mi * 60 + sec;  // HA history timestamps are UTC (+00:00)
    return true;
}

// Value of `"key":"..."` inside one flat JSON object string, or "" if absent.
String jsonStringField(const String &obj, const char *key) {
    String pat = String("\"") + key + "\":\"";
    int i = obj.indexOf(pat);
    if (i < 0) {
        return "";
    }
    i += pat.length();
    int j = obj.indexOf('"', i);
    return j < 0 ? String("") : obj.substring(i, j);
}

int seriesForEntity(const String &id) {
    if (id == POWER_SOLAR_W) return PowerHistory::SOLAR;
    if (id == POWER_BATTERY_SOC) return PowerHistory::BATTERY;
    if (id == POWER_LOAD_W) return PowerHistory::LOAD;
    if (id == POWER_GRID_W) return PowerHistory::GRID;
    if (id == POWER_BATTERY_W) return PowerHistory::BATT_POWER;
    return -1;
}

String isoUtc(uint32_t epoch) {
    time_t t = epoch;
    struct tm tmv;
    gmtime_r(&t, &tmv);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &tmv);
    return String(buf) + "%2B00:00";  // "+" must be URL-encoded
}
}  // namespace

bool HomePowerManager::fetchHistory() {
    if (!haConfigured() || WiFi.status() != WL_CONNECTED) {
        return false;
    }
    time_t nowT = time(nullptr);
    uint32_t endEpoch = (static_cast<uint32_t>(nowT) / PowerHistory::SLOT_SEC + 1) * PowerHistory::SLOT_SEC;
    uint32_t startEpoch = endEpoch - PowerHistory::SLOTS * PowerHistory::SLOT_SEC;

    String url = String(HA_BASE_URL) + "/api/history/period/" + isoUtc(startEpoch) +
                 "?filter_entity_id=" + POWER_SOLAR_W + "," + POWER_BATTERY_SOC + "," + POWER_LOAD_W + "," +
                 POWER_GRID_W + "," + POWER_BATTERY_W + "&end_time=" + isoUtc(endEpoch) +
                 "&minimal_response&no_attributes";

    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    http.begin(client, url);
    http.addHeader("Authorization", String("Bearer ") + HA_TOKEN);
    http.useHTTP10(true);  // no chunked encoding, so the body can be parsed as a plain stream
    http.setTimeout(15000);
    int code = http.GET();
    if (code != 200) {
        Serial.printf("HA history fetch failed, HTTP %d\n", code);
        http.end();
        return false;
    }

    PowerHistory *tmp = new PowerHistory();
    WiFiClient *stream = http.getStreamPtr();
    String obj;
    bool inObj = false;
    int depth = 0, series = -1;
    uint32_t records = 0, bytes = 0;
    uint8_t buf[512];
    uint32_t lastData = millis();
    while ((http.connected() || stream->available() > 0) && millis() - lastData < 15000) {
        int avail = stream->available();
        if (avail <= 0) {
            delay(2);
            continue;
        }
        int n = stream->read(buf, min(avail, static_cast<int>(sizeof(buf))));
        if (n <= 0) {
            continue;
        }
        lastData = millis();
        bytes += n;
        for (int i = 0; i < n; i++) {
            char c = static_cast<char>(buf[i]);
            if (inObj) {
                obj += c;
                if (c == '}') {
                    inObj = false;
                    String id = jsonStringField(obj, "entity_id");
                    if (id.length()) {
                        series = seriesForEntity(id);
                    }
                    String st = jsonStringField(obj, "state");
                    String lc = jsonStringField(obj, "last_changed");
                    int64_t ep;
                    if (series >= 0 && st.length() && (isdigit(st[0]) || st[0] == '-') && parseIsoUtc(lc, ep)) {
                        int64_t slot = (ep - startEpoch) / PowerHistory::SLOT_SEC;
                        if (ep < startEpoch) slot = 0;  // state carried in from before the window
                        if (slot >= 0 && slot < PowerHistory::SLOTS) {
                            tmp->v[series][slot] = static_cast<int16_t>(constrain(lroundf(st.toFloat()), -32000, 32000));
                            records++;
                        }
                    }
                    obj = "";
                } else if (obj.length() > 600) {
                    inObj = false;  // not one of our flat objects; skip it
                    obj = "";
                }
            } else if (c == '{') {
                inObj = true;
                obj = "{";
            } else if (c == '[') {
                if (++depth == 2) series = -1;  // new per-entity array
            } else if (c == ']') {
                depth--;
            }
        }
    }
    http.end();

    // HA only records changes, so carry each value forward through quiet slots.
    for (auto &s : tmp->v) {
        int16_t last = PowerHistory::NO_DATA;
        for (auto &x : s) {
            if (x == PowerHistory::NO_DATA) {
                x = last;
            } else {
                last = x;
            }
        }
    }
    tmp->endEpoch = endEpoch;
    tmp->valid = records > 0;
    Serial.printf("HA history: %u bytes, %u records\n", bytes, records);

    {
        DataLock lock;
        if (hist == nullptr) {
            hist = new PowerHistory();
        }
        *hist = *tmp;
    }
    delete tmp;
    return records > 0;
}

// Keep the newest bucket current between history refreshes, sliding the
// window forward when a 5-minute boundary passes.
void HomePowerManager::noteLive(const HomePowerData &d) {
    DataLock lock;
    if (hist == nullptr || !hist->valid || time(nullptr) < 1700000000) {
        return;
    }
    uint32_t nowEp = static_cast<uint32_t>(time(nullptr));
    while (nowEp >= hist->endEpoch) {  // shift left one slot per elapsed bucket
        for (auto &s : hist->v) {
            int16_t last = s[PowerHistory::SLOTS - 1];
            memmove(&s[0], &s[1], (PowerHistory::SLOTS - 1) * sizeof(int16_t));
            s[PowerHistory::SLOTS - 1] = last;
        }
        hist->endEpoch += PowerHistory::SLOT_SEC;
    }
    const int last = PowerHistory::SLOTS - 1;
    hist->v[PowerHistory::SOLAR][last] = static_cast<int16_t>(d.solarWatts);
    hist->v[PowerHistory::BATTERY][last] = static_cast<int16_t>(d.batteryPercent);
    hist->v[PowerHistory::LOAD][last] = static_cast<int16_t>(d.loadWatts);
    hist->v[PowerHistory::GRID][last] = static_cast<int16_t>(d.gridWatts);
    hist->v[PowerHistory::BATT_POWER][last] = static_cast<int16_t>(d.batteryPowerWatts);
}
#else
bool HomePowerManager::fetchHistory() { return false; }
void HomePowerManager::noteLive(const HomePowerData &) {}
#endif
