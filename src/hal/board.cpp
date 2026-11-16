#include "board.h"

#include <Adafruit_XCA9554.h>
#include <Arduino.h>
#include <Wire.h>

#include "../pin_config.h"

namespace board {

static Adafruit_XCA9554 expander;

static const char *part_at(uint8_t addr) {
  switch (addr) {
    case 0x18: return "ES8311 audio codec";
    case 0x20: return "TCA9554 IO expander";
    case 0x34: return "AXP2101 power";
    case 0x38: return "FT3168 touch";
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
  // Waveshare: Wire.begin(IIC_SDA, IIC_SCL). Pins passed explicitly because the
  // core's variant file for this board swaps SDA and SCL.
  Wire.begin(IIC_SDA, IIC_SCL);

  i2c_scan("before resets");

  if (!expander.begin(EXPANDER_ADDR, &Wire)) {
    Serial.println("[board] TCA9554 expander not found at 0x20");
    return false;
  }

  // Waveshare's sequence: outputs, LOW, 20 ms, HIGH. Their example also drives
  // EXIO6, but on this board EXIO6 is the QMI8658's INT1 output (schematic), so
  // it is left as an input here: the IMU is not used before phase 6 and driving
  // the line would fight the IMU's own pin.
  const uint8_t lines[] = {EXIO_LCD_RESET, EXIO_DSI_PWR_EN, EXIO_TP_RESET};
  for (uint8_t p : lines) expander.pinMode(p, OUTPUT);
  for (uint8_t p : lines) expander.digitalWrite(p, LOW);
  delay(20);
  for (uint8_t p : lines) expander.digitalWrite(p, HIGH);

  // Waveshare's AXP2101 example also sets EXIO4 (the PWR key) as an input. It
  // is one after power-up anyway; said here so nobody makes it an output.
  expander.pinMode(EXIO_PWR_KEY, INPUT);

  // The FT3168 needs time after its reset before it answers on I2C
  // (Waveshare's driver waits 50 ms after a hardware reset).
  delay(60);

  i2c_scan("after resets");
  return true;
}

bool pwr_key_held() { return expander.digitalRead(EXIO_PWR_KEY); }

}  // namespace board
