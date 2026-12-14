#include "settings.h"

#include <Arduino.h>
#include <Preferences.h>
#include <time.h>

#include <atomic>

#include "engine.h"
#include "hal/rtc.h"

namespace settings {

Values v;
static Preferences prefs;
static std::atomic<bool> locked{false};  // read from the web server's task every second
static uint32_t dirty_at = 0;
static bool night_now = false;

static bool is_night() {
  struct tm t;
  return v.night && rtc::local(t) && t.tm_hour < 7;
}

static void apply_limits() {
  night_now = is_night();
  int d = DOWN_LIMITS[v.down], u = UP_LIMITS[v.up];
  if (night_now) {
    d /= 2;
    u /= 2;
  }
  engine::set_limits(d, u);
}

static void apply() {
  apply_limits();
  engine::set_seeding(SEED_RATIOS[v.seed]);
  engine::set_running(RUNNING[v.running]);
}

void begin() {
  prefs.begin("torrent", false);
  locked = prefs.getBool("lock", false);
  if (prefs.getBytesLength("v") == sizeof v) prefs.getBytes("v", &v, sizeof v);
  if (v.down > 3 || v.up > 3 || v.seed >= SEEDS || v.running > 3 || v.sleep > 3 || v.brightness < 5 || v.brightness > 100)
    v = Values();
  apply();
}

bool lockdown() { return locked; }
void set_lockdown(bool on) {
  locked = on;
  prefs.putBool("lock", on);
}

void changed() {
  dirty_at = millis() | 1;
  apply();
}

void tick() {
  if (dirty_at && millis() - dirty_at > 2000) {
    dirty_at = 0;
    prefs.putBytes("v", &v, sizeof v);
  }
  static uint32_t checked = 0;
  if (millis() - checked > 30000) {
    checked = millis();
    if (is_night() != night_now) apply_limits();
  }
}

}  // namespace settings
