// The board's power: restarting, switching off, and the battery.
//
// The AXP2101 power chip (I2C 0x34) switches the board off when told to
// (register 0x10, bit 0), as a long press of PWR does; a press of PWR turns it
// back on. Both restart() and off() first stop the engine, so aria2's session
// and .aria2 files are written and the card's files closed (a few seconds).
#pragma once

namespace power {

void begin();  // after board::begin() (the I2C bus)
void tick();   // from loop(): carries out a restart or power-off once the engine has stopped

// Eject: stops the engine and unmounts the card, and the board stays on; the
// card can come out once pending() is back to None and ejected() is true.
enum class Action { None, Restart, Off, Eject };
void request(Action a);
Action pending();
bool ejected();

struct Battery {
  bool present = false, usb = false, charging = false;
  int percent = -1;  // -1: unknown
  int mv = 0;        // the cell's voltage
  bool operator!=(const Battery &o) const {
    return present != o.present || usb != o.usb || charging != o.charging || percent != o.percent;
  }
};
Battery battery();  // read over I2C; call from the loop task
// The last reading, taken every 5 s by tick(): cheap, for the screens. On
// battery alone, below LOW_PERCENT or LOW_MV three readings running, tick()
// switches the board off the safe way (the engine saves and stops first).
Battery last();
constexpr int LOW_PERCENT = 3, LOW_MV = 3400;
void dump();        // serial "B": the AXP2101's power and charger registers

// Whether holding PWR switches the board off. That is the AXP2101's own doing
// (register 0x22, bit 1: a press longer than its off time is a power-off
// source), not the firmware's, so lockdown turns it off there. The chip keeps
// the setting only while it has power: it is set again on every start. With it
// off, a board that hangs can only be switched off by taking its power away.
// Call from the loop task.
void long_press_off(bool on);

}  // namespace power
