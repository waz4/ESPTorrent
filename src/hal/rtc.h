// The PCF85063 clock chip at 0x51 (Waveshare schematic, V1), through SensorLib
// 0.3.3 as Waveshare's 05_GFX_PCF85063_simpleTime example uses it.
//
// The chip holds UTC. At boot the system clock (time()) is set from it, and
// whenever the system clock is set (NTP, or "T<epoch>" over USB) it is written
// back. The time zone is the C library's (TZ, set by store::begin).
#pragma once

#include <time.h>

namespace rtc {

// After board::begin (the I2C bus is up) and store::begin (TZ is set).
// Returns false if the chip did not answer.
bool begin();

// Writes the system time to the chip (nothing while the time is unknown).
void save();

// The system clock holds a real date.
bool valid();

// The local time now; false while the time is unknown.
bool local(struct tm &out);

// "2026-11-13 21:40:05 WET" or "unknown", for the log.
void print_now(const char *label);

}  // namespace rtc
