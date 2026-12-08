#ifndef BOARD_LCD349  // the LCD 3.49 has no AXP2101: power_lcd349.cpp
#include "power.h"

#include <Arduino.h>
#include <Wire.h>
#include <esp_sleep.h>

#include "card.h"
#include "engine.h"
#include "hal/display.h"

namespace power {

static constexpr uint8_t AXP = 0x34;
static constexpr uint8_t STATUS1 = 0x00, STATUS2 = 0x01, COMMON = 0x10, GAUGE_EN = 0x18, PERCENT = 0xA4,
                        VBAT_H = 0x34, VBAT_L = 0x35, PWROFF_EN = 0x22;
static constexpr uint32_t WAIT_MAX = 9000;  // the engine gets this long to stop

static bool axp = false;
static Action want = Action::None;
static uint32_t asked = 0;
static bool stopping = false, card_ejected = false;
static Battery cached;
static uint32_t read_at = 0;
static int low_count = 0;

static int rd(uint8_t reg) {
  Wire.beginTransmission(AXP);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(AXP, (uint8_t)1) != 1) return -1;
  return Wire.read();
}

static bool wr(uint8_t reg, uint8_t v) {
  Wire.beginTransmission(AXP);
  Wire.write(reg);
  Wire.write(v);
  return Wire.endTransmission() == 0;
}

void begin() {
  const int g = rd(GAUGE_EN);
  axp = g >= 0;
  if (axp && !(g & 0x08)) wr(GAUGE_EN, g | 0x08);  // the fuel gauge, for the battery's percent
  if (axp) {
    // The board has no thermistor on the TS pin: as an NTC input it reads out
    // of range, and the charger holds off. Make it a plain ADC input instead.
    const int ts = rd(0x50), adc = rd(0x30);
    if (ts >= 0) wr(0x50, ts | 0x10);
    if (adc >= 0) wr(0x30, (adc & ~0x02) | 0x01);  // battery voltage on, TS off
  }
  Serial.printf("[power] AXP2101 %s\n", axp ? "found" : "not answering: power-off unavailable");
}

void long_press_off(bool on) {
  if (!axp) return;
  const int v = rd(PWROFF_EN);
  if (v < 0) return;
  const uint8_t next = on ? (v | 0x02) : (v & ~0x02);
  if (next != v) wr(PWROFF_EN, next);
  Serial.printf("[power] long press of PWR %s (0x22: %02X -> %02X)\n", on ? "switches off" : "does nothing", v, rd(PWROFF_EN) & 0xFF);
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

void dump() {
  static const uint8_t R[] = {0x00, 0x01, 0x10, 0x22, 0x27, 0x14, 0x15, 0x16, 0x18, 0x30, 0x50, 0x34, 0x35, 0x61, 0x62, 0x63, 0x64, 0x68, 0xA4};
  Serial.print("[power] AXP2101");
  for (uint8_t r : R) Serial.printf(" %02X=%02X", r, rd(r) & 0xFF);
  Serial.println();
}

Battery battery() {
  Battery b;
  const int s1 = rd(STATUS1), s2 = rd(STATUS2);
  if (s1 < 0 || s2 < 0) return b;
  b.usb = s1 & 0x20;
  b.present = s1 & 0x08;
  b.charging = ((s2 >> 5) & 3) == 1;
  if (b.present) {
    const int p = rd(PERCENT), hi = rd(VBAT_H), lo = rd(VBAT_L);
    if (p >= 0 && p <= 100) b.percent = p;
    if (hi >= 0 && lo >= 0) b.mv = ((hi & 0x3F) << 8) | lo;
  }
  return b;
}

Battery last() { return cached; }

static void watch_battery() {
  if (!axp || (read_at && millis() - read_at < 5000)) return;
  read_at = millis();
  const Battery b = battery();
  if (b != cached)
    Serial.printf("[power] battery: %s%s%s, %d%%, %d mV\n", b.present ? "present" : "none", b.usb ? ", USB" : "",
                  b.charging ? ", charging" : "", b.percent, b.mv);
  cached = b;
  const bool low = b.present && !b.usb && ((b.percent >= 0 && b.percent <= LOW_PERCENT) || (b.mv > 0 && b.mv < LOW_MV));
  low_count = low ? low_count + 1 : 0;
  if (low_count == 3 && want == Action::None) {
    Serial.printf("[power] battery low (%d%%, %d mV): switching off\n", b.percent, b.mv);
    request(Action::Off);
  }
}

void tick() {
  watch_battery();
  if (want == Action::None) return;
  // A moment for the screen to say what is happening before anything blocks.
  if (millis() - asked < 400) return;
  if (!stopping) {
    stopping = true;
    engine::stop();
  }
  if (!engine::stopped() && millis() - asked < WAIT_MAX) return;
  if (!engine::stopped()) Serial.println("[power] the engine did not stop in time; going anyway");
  if (want == Action::Eject) {
    if (!engine::stopped()) {  // aria2 still has files open: unmounting now could damage the card
      Serial.println("[power] eject: aria2 still running, card left mounted");
      want = Action::None;
      return;
    }
    engine::card_out();  // the web page and screens stop using /sd
    delay(300);          // a web request already reading a file gets to finish
    card::unmount();
    card_ejected = true;
    want = Action::None;
    Serial.println("[power] card ejected: safe to take out");
    return;
  }
  card::unmount();
  Serial.flush();
  if (want == Action::Off && axp) {
    Serial.println("[power] off");
    Serial.flush();
    const int c = rd(COMMON);
    wr(COMMON, (c < 0 ? 0 : c) | 0x01);
    delay(1500);
    // Still here (the chip kept the power on): sleep as deep as the ESP32 goes,
    // until the BOOT key.
    Serial.println("[power] still powered: deep sleep until BOOT");
    Serial.flush();
    display::set_brightness(0);
    esp_sleep_enable_ext0_wakeup(GPIO_NUM_0, 0);
    esp_deep_sleep_start();
  }
  Serial.println("[power] restarting");
  Serial.flush();
  esp_restart();
}

}  // namespace power

#endif
