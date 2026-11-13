// The FT3168 capacitive touch controller (I2C 0x38 on the V1 board), as an
// LVGL pointer input.
#pragma once

#include <lvgl.h>
#include <stdint.h>

namespace touch {

// Starts the controller the way Waveshare's V1 example does (monitor power
// mode) and creates the LVGL input device. Call after board::begin().
bool begin();

lv_indev_t *lv();

// The last sample read by LVGL, in screen pixels.
struct Sample {
  int16_t x;
  int16_t y;
  bool pressed;
  uint32_t reads;   // I2C reads so far
  uint32_t errors;  // reads that failed
};
Sample last();

}  // namespace touch
