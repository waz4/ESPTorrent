// power.h on the Waveshare ESP32-S3-Touch-LCD-3.49, which has no power chip:
// the battery is read through a 1/3 divider on GPIO4 (Waveshare's
// 01_ADC_Test), and the board switches itself off by taking the expander's
// SYS_EN line low (07_BATT_PWR_Test). On USB it stays powered, so off then
// falls back to deep sleep until BOOT. Holding PWR for 3 s switches it off,
// unless long_press_off(false).
#ifdef BOARD_LCD349
#include "power.h"

#include <Arduino.h>
#include <esp_sleep.h>

#include "card.h"
#include "engine.h"
#include "hal/board.h"
#include "hal/display.h"
#include "pin_config.h"

namespace power {

static constexpr uint32_t WAIT_MAX = 9000;
static constexpr uint32_t HOLD_OFF_MS = 3000;

static Action want = Action::None;
static uint32_t asked = 0;
static bool stopping = false, card_ejected = false;
static Battery cached;
static uint32_t read_at = 0;
static int low_count = 0;
static bool hold_off = true;
static uint32_t held_since = 0;

void begin() {
  analogSetPinAttenuation(BAT_ADC, ADC_11db);
  Serial.println("[power] LCD 3.49: battery on GPIO4, off through SYS_EN");
}

void long_press_off(bool on) {
  hold_off = on;
  Serial.printf("[power] long press of PWR %s\n", on ? "switches off" : "does nothing");
}

void request(Action a) {
  if (want != Action::None || a == Action::None) return;
  if (a == Action::Eject && card_ejected) return;
  want = a;
  asked = millis();
  stopping = false;
  Serial.printf("[power] %s requested\n", a == Action::Off ? "power-off" : a == Action::Eject ? "eject" : "restart");
}

Action pending() { return want; }
bool ejected() { return card_ejected; }

// A single-cell Li-ion's resting voltage to percent, piecewise linear.
static int percent_of(int mv) {
  static const int16_t V[] = {3300, 3500, 3600, 3700, 3750, 3800, 3850, 3900, 4000, 4100, 4200};
  static const int8_t P[] = {0, 5, 10, 20, 30, 40, 50, 60, 75, 90, 100};
  if (mv <= V[0]) return 0;
  for (int i = 1; i < 11; i++)
    if (mv <= V[i]) return P[i - 1] + (P[i] - P[i - 1]) * (mv - V[i - 1]) / (V[i] - V[i - 1]);
  return 100;
}

Battery battery() {
  Battery b;
  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) sum += analogReadMilliVolts(BAT_ADC);
  b.mv = (int)(sum / 8) * 3;
  // No cell: the pin reads near zero. Over 4.25 V: the charger with no cell
  // (or still charging); USB either way.
  b.present = b.mv > 2500 && b.mv < 4300;
  b.usb = b.mv >= 4300;
  if (b.present) b.percent = percent_of(b.mv);
  return b;
}

Battery last() { return cached; }

void dump() {
  const Battery b = battery();
  Serial.printf("[power] battery %d mV (%d%%), PWR %s\n", b.mv, b.percent, board::pwr_key_held() ? "held" : "up");
}

static void watch_battery() {
  if (read_at && millis() - read_at < 5000) return;
  read_at = millis();
  const Battery b = battery();
  if (b != cached) Serial.printf("[power] battery: %s, %d%%, %d mV\n", b.present ? "present" : "none", b.percent, b.mv);
  cached = b;
  const bool low = b.present && b.mv > 0 && b.mv < LOW_MV;
  low_count = low ? low_count + 1 : 0;
  if (low_count == 3 && want == Action::None) {
    Serial.printf("[power] battery low (%d mV): switching off\n", b.mv);
    request(Action::Off);
  }
}

static void watch_key() {
  if (!board::pwr_key_held()) {
    held_since = 0;
    return;
  }
  if (!held_since) held_since = millis() | 1;
  if (hold_off && millis() - held_since >= HOLD_OFF_MS && want == Action::None) {
    Serial.println("[power] PWR held: switching off");
    request(Action::Off);
  }
}

void tick() {
  watch_battery();
  watch_key();
  if (want == Action::None) return;
  if (millis() - asked < 400) return;
  if (!stopping) {
    stopping = true;
    engine::stop();
  }
  if (!engine::stopped() && millis() - asked < WAIT_MAX) return;
  if (!engine::stopped()) Serial.println("[power] the engine did not stop in time; going anyway");
  if (want == Action::Eject) {
    if (!engine::stopped()) {
      Serial.println("[power] eject: aria2 still running, card left mounted");
      want = Action::None;
      return;
    }
    engine::card_out();
    delay(300);
    card::unmount();
    card_ejected = true;
    want = Action::None;
    Serial.println("[power] card ejected: safe to take out");
    return;
  }
  card::unmount();
  Serial.flush();
  if (want == Action::Off) {
    Serial.println("[power] off");
    Serial.flush();
    display::set_brightness(0);
    while (board::pwr_key_held()) delay(10);  // let go first, or the key powers it straight back on
    board::sys_power(false);
    delay(1500);
    Serial.println("[power] still powered (USB): deep sleep until BOOT");
    Serial.flush();
    esp_sleep_enable_ext0_wakeup(GPIO_NUM_0, 0);
    esp_deep_sleep_start();
  }
  Serial.println("[power] restarting");
  Serial.flush();
  esp_restart();
}

}  // namespace power

#endif
