// The test's progress on the AMOLED: what the serial report says, as one
// screen. The aria2 task fills a Status; loop() draws it (LVGL is only
// touched from loop()).
#pragma once

#include <stdint.h>

namespace screen {

struct Status {
  char net[48];      // "192.168.1.108  -52 dBm" or "no Wi-Fi"
  char store[24];    // "RAM disk" or "SD card"
  char name[64];     // torrent name, or "waiting for a magnet"
  char state[24];    // "metadata", "downloading", "complete", "error", "idle"
  int64_t done, total;
  int down, up;      // B/s
  int peers;
  uint32_t secs;     // since boot
  uint32_t int_free, int_min;      // internal RAM, bytes
  uint32_t psram_free, psram_min;  // PSRAM, bytes
  uint32_t disk_used, disk_cap;    // bytes, 0 cap for the SD card
  uint32_t stack_free;             // aria2 task, bytes
  char last_event[40];
};

bool begin();                   // board, LVGL and the panel; false if the display did not start
void publish(const Status &s);  // from any task
void tick();                    // from loop(): redraws when a new Status came in, runs LVGL
void capture();                 // from loop(): sends the screen over USB ("FRAME w h" + RGB565)
extern volatile bool capturing;  // true while capture() runs: other serial output must wait

}  // namespace screen
