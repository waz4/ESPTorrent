#include "buttons.h"

#include <Arduino.h>

#include "board.h"

namespace buttons {

static constexpr uint8_t BOOT_PIN = 0;          // Key1 (schematic net GPIO0)
static constexpr uint32_t SETTLE_MS = 30;       // a level must hold this long to count
static constexpr uint32_t PWR_EVERY_MS = 20;    // EXIO4 is an I2C read, so not every loop
static constexpr uint32_t SHORT_MS = 1000;      // a PWR press longer than this is not a press

struct Key {
  bool held = false;     // the settled level
  bool raw = false;      // the last level read
  bool armed = false;    // the press started while we were watching
  uint32_t since = 0;    // when raw last changed
  uint32_t down_at = 0;  // when held last went true
};

static Key boot, pwr;
static uint32_t pwr_read_at = 0;
static bool trace_on = false;

void trace(bool on) {
  trace_on = on;
  Serial.printf("[buttons] trace %s: BOOT raw %d, PWR raw %d\n", on ? "on" : "off",
                digitalRead(BOOT_PIN), (int)board::pwr_key_held());
}
bool tracing() { return trace_on; }
bool boot_held() { return boot.held; }

// Returns true when the settled level changes.
static bool settle(Key &k, bool level, uint32_t now) {
  if (level != k.raw) {
    if (trace_on) Serial.printf("[buttons] raw %s %s at %u ms\n", &k == &boot ? "BOOT" : "PWR", level ? "down" : "up", (unsigned)now);
    k.raw = level;
    k.since = now;
  }
  if (k.raw == k.held || now - k.since < SETTLE_MS) return false;
  k.held = k.raw;
  if (k.held) {
    k.down_at = now;
    k.armed = true;
  }
  return true;
}

void begin() {
  pinMode(BOOT_PIN, INPUT);  // as Waveshare's example; the board has its own pull-up
  // Start from what the keys read now, so a key already held (the PWR press
  // that switched the board on) does not count when it is let go.
  boot.held = boot.raw = digitalRead(BOOT_PIN) == LOW;
  pwr.held = pwr.raw = board::pwr_key_held();
  Serial.printf("[buttons] at start: BOOT %s, PWR %s\n", boot.held ? "held" : "up",
                pwr.held ? "held" : "up");
}

Event poll() {
  const uint32_t now = millis();

  if (settle(boot, digitalRead(BOOT_PIN) == LOW, now) && boot.held) {
    Serial.println("[buttons] BOOT");
    return Event::Boot;
  }

  if (now - pwr_read_at >= PWR_EVERY_MS) {
    pwr_read_at = now;
    if (settle(pwr, board::pwr_key_held(), now) && !pwr.held && pwr.armed) {
      pwr.armed = false;
      const uint32_t ms = now - pwr.down_at;
      Serial.printf("[buttons] PWR %s (%u ms)\n", ms < SHORT_MS ? "short" : "long, ignored",
                    (unsigned)ms);
      if (ms < SHORT_MS) return Event::Pwr;
    }
  }
  return Event::None;
}

}  // namespace buttons
