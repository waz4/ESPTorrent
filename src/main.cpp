// ESPTorrent: a BitTorrent client with a touch screen, on the Waveshare
// ESP32-S3 Touch AMOLED 1.8. Torrents come from a phone (the board's web page)
// or from .torrent files on the SD card, and download to the card.
//
//   storage.cpp   the SD card, then the torrent engine (aria2-embedded)
//   web.cpp       Wi-Fi, NTP and the phone page
//   settings.cpp  limits, seeding, the screen, in NVS
//   autoadd.cpp   the watch folder and RSS feeds
//   ui/           the screens (design/ESPTorrent-v3.html)
//
// Over USB: "s" sends the screen (tools/screenshot.py in the aria2 spike), "0" to
// "9" and "a" show a screen, "m<magnet link>" adds a magnet link, "t<x>,<y>" taps,
// "N" shows the routes and the tailnet's guard (tailnet.h).
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_heap_caps.h>
#include <lvgl.h>
#include <mbedtls/platform.h>

#include "auth.h"
#include "autoadd.h"
#include "engine.h"
#include "hal/board.h"
#include "hal/buttons.h"
#include "hal/display.h"
#include "hal/rtc.h"
#include "hal/touch.h"
#include "settings.h"
#include "storage.h"
#include "ui/ui.h"
#include "net.h"
#include "power.h"
#include "tailnet.h"
#include "web.h"

void big_test();  // big_test.cpp

static constexpr const char *VERSION = "1.0";  // also the git tag, v1.0

static uint32_t tick_ms() { return millis(); }

// "t<x>,<y>" over USB taps the screen there: a second pointer, for testing.
// "d<x1>,<y1>,<x2>,<y2>,<ms>" drags from one point to the other in ms.
static lv_point_t tap_at, drag_to;
static uint32_t tap_until, drag_start, drag_ms;
static void tap_read(lv_indev_t *, lv_indev_data_t *d) {
  const uint32_t now = millis();
  if (drag_ms && now - drag_start <= drag_ms + 80) {
    const uint32_t t = now - drag_start > drag_ms ? drag_ms : now - drag_start;
    d->point.x = tap_at.x + (drag_to.x - tap_at.x) * (int32_t)t / (int32_t)drag_ms;
    d->point.y = tap_at.y + (drag_to.y - tap_at.y) * (int32_t)t / (int32_t)drag_ms;
    d->state = LV_INDEV_STATE_PRESSED;
    return;
  }
  if (drag_ms) {
    tap_at = drag_to;
    drag_ms = 0;
  }
  d->point = tap_at;
  d->state = now < tap_until ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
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
    // Lockdown: the board is not trusted, its USB port included. Only the screen
    // capture, read-only checks, the keys (which do nothing then) and U<password> work.
    if (n && tui::locked_down() && !strchr("sBWfhNPKCU", line[0])) {
      Serial.println("[lockdown] serial command ignored");
      n = 0;
      continue;
    }
    if (n && line[0] != 's') lv_display_trigger_activity(nullptr);  // a command is a touch, for the sleep timer
    if (n == 1 && line[0] == 's') display::capture_usb();
    else if (n == 1 && line[0] >= '0' && line[0] <= '9') tui::show((tui::Screen)(line[0] - '0'));
    else if (n == 1 && line[0] == 'a') tui::show(tui::Screen::Standby);
    else if (n == 1 && line[0] == 'b') tui::show(tui::Screen::Web);
    else if (n == 1 && line[0] == 'c') tui::go_wifi();
    else if (n == 1 && line[0] == 'p') tui::show(tui::Screen::Power);
    else if (n == 1 && line[0] == 'w') net::drop();  // test: as if the router went away
    else if (n == 1 && line[0] == 'B') power::dump();
    else if (line[0] == 'N') tailnet::dump(line + 1);  // the tailnet's routing rule, checked
    else if (n == 1 && line[0] == 'W') {  // the networks in range, and how strong
      if (!net::connected()) WiFi.disconnect(false, false);  // a join in progress makes the scan fail
      wifi_country_t cc{};
      esp_wifi_get_country(&cc);
      int8_t txp = 0;
      esp_wifi_get_max_tx_power(&txp);
      int k = WiFi.scanNetworks(false, true, false, 400);
      if (k < 0) {
        delay(500);
        k = WiFi.scanNetworks(false, true, false, 400);
      }
      Serial.printf("[net] scan: %d network(s); status %d; country %.2s ch %u-%u; tx %d dBm\n", k, (int)WiFi.status(),
                    cc.cc, cc.schan, cc.schan + cc.nchan - 1, txp / 4);
      for (int i = 0; i < k; i++)
        Serial.printf("[net]   %-32s %4d dBm ch %2d %s\n", WiFi.SSID(i).c_str(), (int)WiFi.RSSI(i), (int)WiFi.channel(i),
                      WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "open" : "");
      WiFi.scanDelete();
    }
    else if (n == 1 && line[0] == 'f') display::benchmark(10);  // full redraws of what is showing, timed
    else if (n == 1 && line[0] == 'P') tui::key_pwr();          // test: as the PWR key
    else if (n == 1 && line[0] == 'K') tui::key_boot();         // test: as the BOOT key
    else if (n == 1 && line[0] == 'C') tui::key_combo();        // test: as PWR pressed with BOOT held
    else if (n == 1 && line[0] == 'G') big_test();  // test: files past 2 GiB, a 3 GiB torrent
    else if (n > 1 && line[0] == 'U') {  // "U<password>": out of lockdown without the network
      if (auth::check(line + 1) == auth::Result::Ok) {
        settings::set_lockdown(false);
        tui::lockdown(false);
      } else Serial.println("[lockdown] wrong password");
    }
    else if (n > 1 && line[0] == 'm') engine::add_magnet(line + 1, true, true);
    else if (n > 2 && line[0] == 't' && sscanf(line + 1, "%d,%d", &tap_x, &tap_y) == 2) {
      tap_at = {tap_x, tap_y};
      tap_until = millis() + 120;
    } else if (n > 2 && line[0] == 'd') {
      int x1, y1, x2, y2, ms;
      if (sscanf(line + 1, "%d,%d,%d,%d,%d", &x1, &y1, &x2, &y2, &ms) == 5 && ms > 0) {
        tap_at = {x1, y1};
        drag_to = {x2, y2};
        drag_start = millis();
        drag_ms = ms;
      }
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

// mbedTLS's buffers (some 40 KB a TLS session) in PSRAM, internal RAM only if PSRAM is
// full. Set before anything starts TLS, so it covers everyone: Tailscale's DERP relay and
// control server, and the RSS reader. Left to mbedTLS's default, the DERP session at boot
// failed for ~20 s (mbedtls_ssl_setup -0x7f00) while aria2 took the internal RAM.
static void *tls_calloc(size_t n, size_t size) {
  void *p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  const uint32_t t0 = millis();
  while (!Serial && millis() - t0 < 1500) delay(10);
  Serial.printf("\n[boot] ESPTorrent %s | PSRAM %u KB\n", VERSION, (unsigned)(ESP.getPsramSize() / 1024));
  mbedtls_platform_set_calloc_free(tls_calloc, heap_caps_free);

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
  // Touch read every 10 ms, not LVGL's 30: a dragged panel follows the finger at the frame rate.
  if (lv_indev_t *t = touch::lv()) lv_timer_set_period(lv_indev_get_read_timer(t), 10);
  buttons::begin();
  lv_indev_t *tap = lv_indev_create();
  lv_indev_set_type(tap, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(tap, tap_read);
  lv_timer_set_period(lv_indev_get_read_timer(tap), 10);

  web::begin();
  tailnet::begin();  // starts once Wi-Fi is up, if turned on
  settings::begin();  // first: the engine reads the seeding setting before it brings torrents back
  storage::begin();
  autoadd::begin();
  tui::begin();
  Serial.printf("[boot] ready, %u KB internal RAM free\n", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
}

void loop() {
  serial_commands();
  web::tick();
  tailnet::tick();
  settings::tick();
  autoadd::tick();
  power::tick();
  switch (buttons::poll()) {
    case buttons::Event::Boot: tui::key_boot(); break;
    case buttons::Event::Pwr:
      if (buttons::boot_held()) tui::key_combo();  // BOOT held, PWR pressed: where the web page is
      else tui::key_pwr();
      break;
    default: break;
  }
  uint32_t wait = lv_timer_handler();
  tui::tick();
  if (wait > 5) wait = 5;
  delay(wait);
}
