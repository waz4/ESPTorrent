// ESPTorrent: a BitTorrent client with a touch screen, on the Waveshare
// ESP32-S3 Touch AMOLED 1.8. Torrents come from a phone (the board's web page)
// or from .torrent files on the SD card, and download to the card.
//
//   engine.cpp    aria2 in its own task, and the list of torrents
//   web.cpp       Wi-Fi, NTP and the phone page
//   settings.cpp  limits, seeding, the screen, in NVS
//   ui/           the screens (design/torrent/ESPTorrent.html)
//
// Over USB: "s" sends the screen (tools/screenshot.py in the aria2 spike), "0" to
// "9" and "a" show a screen, "m<magnet link>" adds a magnet link, "t<x>,<y>" taps.
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <lvgl.h>

#include "engine.h"
#include "hal/board.h"
#include "hal/buttons.h"
#include "hal/display.h"
#include "hal/rtc.h"
#include "hal/touch.h"
#include "settings.h"
#include "ui/ui.h"
#include "net.h"
#include "power.h"
#include "web.h"

static uint32_t tick_ms() { return millis(); }

// "t<x>,<y>" over USB taps the screen there: a second pointer, for testing.
static lv_point_t tap_at;
static uint32_t tap_until;
static void tap_read(lv_indev_t *, lv_indev_data_t *d) {
  d->point = tap_at;
  d->state = millis() < tap_until ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void halt(const char *why) {
  Serial.printf("[boot] stopped: %s\n", why);
  for (;;) delay(1000);
}

static void serial_commands() {
  static char line[600];
  static size_t n = 0;
  int tap_x, tap_y;
  while (Serial.available()) {
    const char ch = Serial.read();
    if (ch != '\n' && ch != '\r') {
      if (n < sizeof line - 1) line[n++] = ch;
      continue;
    }
    line[n] = 0;
    if (n == 1 && line[0] == 's') display::capture_usb();
    else if (n == 1 && line[0] >= '0' && line[0] <= '9') tui::show((tui::Screen)(line[0] - '0'));
    else if (n == 1 && line[0] == 'a') tui::show(tui::Screen::Standby);
    else if (n == 1 && line[0] == 'b') tui::show(tui::Screen::Web);
    else if (n == 1 && line[0] == 'c') tui::go_wifi();
    else if (n == 1 && line[0] == 'p') tui::show(tui::Screen::Power);
    else if (n == 1 && line[0] == 'w') net::drop();  // test: as if the router went away
    else if (n == 1 && line[0] == 'B') power::dump();
    else if (n > 1 && line[0] == 'm') engine::add_magnet(line + 1, true, true);
    else if (n > 2 && line[0] == 't' && sscanf(line + 1, "%d,%d", &tap_x, &tap_y) == 2) {
      tap_at = {tap_x, tap_y};
      tap_until = millis() + 120;
    }
    else if (n == 1 && line[0] == 'k') {
      char u[96];
      web::sign_in_url(u, sizeof u);
      Serial.printf("[web] sign in: %s\n", u);
    } else if (n == 1 && line[0] == 'h')
      Serial.printf("[heap] internal %u free (min %u), PSRAM %u free\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                    heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    n = 0;
  }
}

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  const uint32_t t0 = millis();
  while (!Serial && millis() - t0 < 1500) delay(10);
  Serial.printf("\n[boot] ESPTorrent | PSRAM %u KB\n", (unsigned)(ESP.getPsramSize() / 1024));

  setenv("TZ", "WET0WEST,M3.5.0/1,M10.5.0", 1);  // Europe/Lisbon, as the AC firmware
  tzset();
  if (!board::begin()) halt("IO expander");
  rtc::begin();
  power::begin();

  lv_init();
  lv_tick_set_cb(tick_ms);
  if (!display::begin()) halt("display");
  display::set_brightness(0);
  if (!touch::begin()) Serial.println("[boot] going on without touch");
  buttons::begin();
  lv_indev_t *tap = lv_indev_create();
  lv_indev_set_type(tap, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(tap, tap_read);

  web::begin();
  engine::begin();
  settings::begin();
  tui::begin();
  Serial.printf("[boot] ready, %u KB internal RAM free\n", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
}

void loop() {
  serial_commands();
  web::tick();
  settings::tick();
  power::tick();
  switch (buttons::poll()) {
    case buttons::Event::Boot: tui::key_boot(); break;
    case buttons::Event::Pwr: tui::key_pwr(); break;
    default: break;
  }
  uint32_t wait = lv_timer_handler();
  tui::tick();
  if (wait > 5) wait = 5;
  delay(wait);
}
