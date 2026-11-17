// The board's two side keys (Waveshare schematic, V1):
//   BOOT (Key1) pulls GPIO0 low while held.
//   PWR  (Key3) drives the AXP2101's PWRON and, through transistor T1, the
//        expander's EXIO4. Waveshare's 12_LVGL_AXP2101_ADC_Data example reads
//        EXIO4 as a key that reads HIGH while held.
// A long press of PWR also reaches the AXP2101 itself, which switches the
// board off by its own timer; nothing here changes that.
#pragma once

namespace buttons {

enum class Event { None, Boot, Pwr };

void begin();

// Call from loop(). Returns one event at a time: Boot when BOOT goes down,
// Pwr when PWR comes back up after a short press (under a second, so the
// hardware long press that powers off does not also count as one).
Event poll();

// Whether BOOT is down now (settled), for a combination with PWR.
bool boot_held();

// Bring-up: log every raw level change of both keys, before the debounce ("b" over USB).
void trace(bool on);
bool tracing();

}  // namespace buttons
