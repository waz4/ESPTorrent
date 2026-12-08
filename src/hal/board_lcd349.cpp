// Board bring-up for the Waveshare ESP32-S3-Touch-LCD-3.49: the main I2C bus
// (RTC, IMU, TCA9554) and the expander's SYS_EN line, which Waveshare's
// 07_BATT_PWR_Test sets high at once so the board stays on from the battery.
#ifdef BOARD_LCD349

#include "board.h"

#include <Adafruit_XCA9554.h>
#include <Arduino.h>
#include <Wire.h>

#include "../pin_config.h"

namespace board {

static Adafruit_XCA9554 expander;
static bool have_expander = false;

static const char *part_at(uint8_t addr) {
  switch (addr) {
    case 0x20: return "TCA9554 IO expander";
    case 0x51: return "PCF85063 RTC";
    case 0x6A:
    case 0x6B: return "QMI8658 IMU";
    default: return "?";
  }
}

void i2c_scan(const char *label) {
  Serial.printf("[i2c] scan %s:", label);
  int found = 0;
  for (uint8_t a = 1; a < 0x7F; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      Serial.printf(" 0x%02X(%s)", a, part_at(a));
      found++;
    }
  }
  Serial.printf("  -> %d device(s)\n", found);
}

bool begin() {
  Wire.begin(IIC_SDA, IIC_SCL);
  have_expander = expander.begin(EXPANDER_ADDR, &Wire);
  if (have_expander) {
    expander.pinMode(EXIO_SYS_EN, OUTPUT);
    expander.digitalWrite(EXIO_SYS_EN, HIGH);
  } else {
    Serial.println("[board] TCA9554 expander not found at 0x20");
  }
  pinMode(PWR_KEY, INPUT_PULLUP);
  i2c_scan("main bus");
  return have_expander;
}

bool pwr_key_held() { return digitalRead(PWR_KEY) == LOW; }

void sys_power(bool on) {
  if (have_expander) expander.digitalWrite(EXIO_SYS_EN, on ? HIGH : LOW);
}

}  // namespace board

#endif
