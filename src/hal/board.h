// Board bring-up: the shared I2C bus and the TCA9554 expander that holds the
// display, its power switch and the touch controller in reset.
// Pins and the reset sequence come from Waveshare's V1 example 13_LVGL_Widgets
// (ESP32-S3-Touch-AMOLED-1.8, arduino/examples) and its pin_config.h.
#pragma once

#include <stdint.h>

namespace board {

// I2C address of the TCA9554 expander (Waveshare: expander.begin(0x20)).
constexpr uint8_t EXPANDER_ADDR = 0x20;

// Expander lines (Waveshare schematic, V1).
constexpr uint8_t EXIO_LCD_RESET = 0;
constexpr uint8_t EXIO_DSI_PWR_EN = 1;
constexpr uint8_t EXIO_TP_RESET = 2;
constexpr uint8_t EXIO_PWR_KEY = 4;  // the PWR key, through T1 (HIGH while held)

// Starts Wire on Waveshare's pins, scans the bus, pulses the three resets on
// the expander, waits for the parts to wake and scans again.
// Returns false if the expander did not answer.
bool begin();

// Prints every address that ACKs, with the part Waveshare's schematic puts there.
void i2c_scan(const char *label);

// The PWR key's level on EXIO4, read over I2C: true while held.
bool pwr_key_held();

#ifdef BOARD_LCD349
// LCD 3.49: the expander's SYS_EN line keeps the board powered from the
// battery; low switches it off (on USB it stays on).
void sys_power(bool on);
#endif

}  // namespace board
