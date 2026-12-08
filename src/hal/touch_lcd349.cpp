// The AXS15231B's touch controller on the LCD 3.49 (I2C 0x3B, on a bus of its
// own: GPIO17/18), as an LVGL pointer input. Protocol and mapping from
// Waveshare's V1 lvgl_port.c.
#ifdef BOARD_LCD349

#include "touch.h"

#include <Arduino.h>
#include <Wire.h>

#include "../pin_config.h"
#include "display.h"

namespace touch {

static lv_indev_t *indev = nullptr;
static Sample s = {0, 0, false, 0, 0};

// Returns the number of touches (0 on none or error), and the first point.
static int read_point(int16_t &x, int16_t &y, bool &ok) {
  static const uint8_t ask[11] = {0xB5, 0xAB, 0xA5, 0x5A, 0x00, 0x00, 0x00, 0x0E, 0x00, 0x00, 0x00};
  uint8_t b[8] = {0};
  ok = false;
  Wire1.beginTransmission(TP_ADDR);
  Wire1.write(ask, sizeof ask);
  if (Wire1.endTransmission(false) != 0) return 0;
  if (Wire1.requestFrom((uint8_t)TP_ADDR, (uint8_t)8) != 8) return 0;
  for (int i = 0; i < 8; i++) b[i] = Wire1.read();
  ok = true;
  const int n = b[1];
  if (n < 1 || n > 4) return 0;
  const int16_t rx = ((b[2] & 0x0F) << 8) | b[3];  // along the long side
  const int16_t ry = ((b[4] & 0x0F) << 8) | b[5];  // along the short side
  x = ry;
  y = display::HEIGHT - rx;
  if (x < 0) x = 0;
  if (x > display::WIDTH - 1) x = display::WIDTH - 1;
  if (y < 0) y = 0;
  if (y > display::HEIGHT - 1) y = display::HEIGHT - 1;
  return n;
}

static void read_cb(lv_indev_t *, lv_indev_data_t *data) {
  int16_t x, y;
  bool ok;
  s.reads++;
  const int n = read_point(x, y, ok);
  if (!ok) s.errors++;
  if (n) {
    s.x = x;
    s.y = y;
  }
  s.pressed = n > 0;
  data->point.x = s.x;
  data->point.y = s.y;
  data->state = s.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

bool begin() {
  Wire1.begin(TP_SDA, TP_SCL, 400000);
  Wire1.beginTransmission(TP_ADDR);
  const bool found = Wire1.endTransmission() == 0;
  Serial.printf("[touch] AXS15231B touch %s at 0x3B\n", found ? "answers" : "did not answer");
  indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, read_cb);
  return found;
}

lv_indev_t *lv() { return indev; }

Sample last() { return s; }

bool finger_down() {
  int16_t x, y;
  bool ok;
  return read_point(x, y, ok) > 0;
}

}  // namespace touch

#endif
