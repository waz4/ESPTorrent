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
};
Battery battery();  // read over I2C; call from the loop task

}  // namespace power
