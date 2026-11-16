#include "touch.h"

#include <Arduino.h>
#include <Arduino_DriveBus_Library.h>
#include <Wire.h>

#include "../pin_config.h"
#include "display.h"

namespace touch {

// Waveshare's objects (V1 example): the FT3168 on the shared Wire bus. No reset
// pin here (the expander pulses TP_RESET in board::begin()) and no interrupt
// handler: LVGL polls the controller.
static std::shared_ptr<Arduino_IIC_DriveBus> i2c_bus =
    std::make_shared<Arduino_HWIIC>(IIC_SDA, IIC_SCL, &Wire);
static Arduino_FT3x68 *ft = nullptr;

static lv_indev_t *indev = nullptr;
static Sample s = {0, 0, false, 0, 0};

// Registers 0x02 (finger count) to 0x06 (Y1 low) in one read. The register
// map is the one in Waveshare's Arduino_FT3x68.h.
static bool read_regs(uint8_t *b) {
  Wire.beginTransmission(FT3168_DEVICE_ADDRESS);
  Wire.write(FT3x68_RD_DEVICE_FINGERNUM);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)FT3168_DEVICE_ADDRESS, (uint8_t)5) != 5) return false;
  for (int i = 0; i < 5; i++) b[i] = Wire.read();
  return true;
}

static void read_cb(lv_indev_t *dev, lv_indev_data_t *data) {
  (void)dev;
  uint8_t b[5];
  s.reads++;
  if (!read_regs(b)) {
    s.errors++;
    s.pressed = false;
  } else {
    const uint8_t fingers = b[0] & 0x0F;
    if (fingers >= 1 && fingers <= 2) {
      int16_t x = ((b[1] & 0x0F) << 8) | b[2];
      int16_t y = ((b[3] & 0x0F) << 8) | b[4];
      if (x > display::WIDTH - 1) x = display::WIDTH - 1;
      if (y > display::HEIGHT - 1) y = display::HEIGHT - 1;
      s.x = x;
      s.y = y;
      s.pressed = true;
    } else {
      s.pressed = false;
    }
  }
  // Waveshare maps the controller's X and Y straight to the screen's.
  data->point.x = s.x;
  data->point.y = s.y;
  data->state = s.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

bool begin() {
  ft = new Arduino_FT3x68(i2c_bus, FT3168_DEVICE_ADDRESS, DRIVEBUS_DEFAULT_VALUE, TP_INT, nullptr);
  // begin() writes power mode "monitor" (0x01 to 0xA5), as Waveshare's example
  // does again right after it.
  if (!ft->begin()) {
    Serial.println("[touch] FT3168 did not answer at 0x38");
    return false;
  }
  Serial.println("[touch] FT3168 ready (monitor mode), polled by LVGL");

  indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, read_cb);
  return true;
}

lv_indev_t *lv() { return indev; }

Sample last() { return s; }

bool finger_down() {
  uint8_t b[5];
  if (!read_regs(b)) return false;
  const uint8_t fingers = b[0] & 0x0F;
  return fingers >= 1 && fingers <= 2;
}

}  // namespace touch
