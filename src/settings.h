// The settings, kept in NVS (Preferences, namespace "torrent"), and handed to
// the engine. Each one is an index into its list of choices, as the screens
// show them.
#pragma once

#include <stdint.h>

namespace settings {

struct Values {
  uint8_t down = 3;      // DOWN_LIMITS: None
  uint8_t up = 1;        // UP_LIMITS: 500 KB/s
  bool night = false;    // halve both limits from 00:00 to 07:00
  uint8_t seed = 2;      // SEED_RATIOS: 1.0
  uint8_t running = 1;   // RUNNING: 2
  uint8_t brightness = 60;  // percent, 5 to 100
  uint8_t sleep = 1;     // SLEEPS: 1 min
};
extern Values v;

constexpr int DOWN_LIMITS[] = {1 << 20, 3 << 20, 5 << 20, 0};   // bytes a second, 0: none
constexpr int UP_LIMITS[] = {100 << 10, 500 << 10, 1 << 20, 0};
// "No limit" is a ratio no torrent reaches: the engine seeds until it, so in practice until stopped.
constexpr float SEED_NO_LIMIT = 1000;
constexpr float SEED_RATIOS[] = {0, 0.5f, 1.0f, 2.0f, SEED_NO_LIMIT};  // 0: no seeding
// Where a torrent's seeding stops, as shown: 0 for never (no limit, or not seeding).
inline float shown_ratio(float r) { return r >= SEED_NO_LIMIT ? 0 : r; }
constexpr int SEEDS = 5;
inline bool seeding_on() { return SEED_RATIOS[v.seed] != 0; }
constexpr int RUNNING[] = {1, 2, 3, 4};
constexpr uint16_t SLEEPS[] = {30, 60, 300, 0};                  // seconds, 0: never

void begin();   // loads, then hands everything to the engine

// Lockdown (ui.h): kept on its own, so a restart does not unlock the board.
bool lockdown();
void set_lockdown(bool on);  // saved at once
void changed(); // after a change to v: saves it (2 s later) and applies it
void tick();    // from loop(): the save, and the night limits turning on and off

}  // namespace settings
