// aria2 on the ESP32-S3: does a BitTorrent-only libaria2 run on this board,
// and what does it cost?
//
// Mounts the SD card (1-bit SDMMC) at /sd, or with no card a 3 MB RAM disk in
// PSRAM at /ram. Joins Wi-Fi from secrets.h, or else the network the Wi-Fi
// driver has saved. Starts one aria2 session in its own task and adds
// /sd/test.torrent if it exists; otherwise it waits for a magnet link or
// .torrent path typed over USB serial.
// Every 2 s it prints progress, speeds, peers and heap figures, and shows them
// on the AMOLED (screen.cpp).
//
// Serial commands: a magnet:?... or a path to a .torrent adds it; "q" stops
// aria2; "f" runs the FAT test (fat_test.cpp); "s" sends the screen over USB (tools/screenshot.py saves it as a PNG).
#include <Arduino.h>
#include <SD_MMC.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_psram.h>
#include <sys/stat.h>

#include <string>

#include <aria2/aria2.h>

#include "pin_config.h"
#include "ramfs.h"
#include "fat_test.h"
#include "memwatch.h"
#include "screen.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif

static aria2::Session *session = nullptr;
static TaskHandle_t aria2_task = nullptr;
static QueueHandle_t adds = nullptr;  // char* (heap) from the serial reader
static volatile bool stop = false;
static bool sd_ok = false;
#ifndef ARIA2_STACK
#define ARIA2_STACK (24 * 1024)  // peak use seen: ~6 KB
#endif
#ifndef LOG_LEVEL
#define LOG_LEVEL "notice"
#endif
#ifndef HEAP_CHECK
#define HEAP_CHECK 0  // check the whole heap around every aria2::run(): slow, but catches corruption at once
#endif
#ifndef ENABLE_DHT
#define ENABLE_DHT "true"
#endif
#ifndef EXTMEM_LIMIT
#define EXTMEM_LIMIT 4096
#endif

static std::string root;  // "/sd" or "/ram"

// What the screen shows; written by the aria2 task only. A finished or failed
// download keeps its last figures on screen.
static screen::Status st = {};
static uint32_t boot_ms = 0;

static void heap_line(const char *tag) {
  Serial.printf("[heap] %s  int free %u (min %u, big %u)  psram free %u (min %u, big %u)\n", tag,
                heap_caps_get_free_size(MALLOC_CAP_INTERNAL), heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM), heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
}

static void add(const char *what) {
  aria2::A2Gid gid;
  int rv;
  if (strncmp(what, "magnet:", 7) == 0) {
    rv = aria2::addUri(session, &gid, {what}, {});
  } else {
    rv = aria2::addTorrent(session, &gid, what, {});
  }
  Serial.printf("[aria2] add %s -> %s\n", what, rv == 0 ? aria2::gidToHex(gid).c_str() : "FAILED");
}

static void report() {
  static uint32_t t0 = millis();
  while (screen::capturing) vTaskDelay(20);  // keep the frame's bytes contiguous on the USB serial
  if (!st.name[0]) strcpy(st.name, "waiting for a magnet");
  if (!st.state[0]) strcpy(st.state, "idle");
  aria2::GlobalStat gs = aria2::getGlobalStat(session);
  Serial.printf("[aria2] t=%lus  down %d B/s  up %d B/s  active %d waiting %d stopped %d\n",
                (unsigned long)((millis() - t0) / 1000), gs.downloadSpeed, gs.uploadSpeed, gs.numActive,
                gs.numWaiting, gs.numStopped);
  for (aria2::A2Gid gid : aria2::getActiveDownload(session)) {
    aria2::DownloadHandle *dh = aria2::getDownloadHandle(session, gid);
    if (!dh) continue;
    int64_t total = dh->getTotalLength(), done = dh->getCompletedLength();
    Serial.printf("[aria2]   %s  %lld/%lld (%.1f%%)  peers %d  pieces %d x %u\n", aria2::gidToHex(gid).c_str(),
                  (long long)done, (long long)total, total ? 100.0 * done / total : 0.0, dh->getConnections(),
                  dh->getNumPieces(), (unsigned)dh->getPieceLength());
    aria2::BtMetaInfoData bt = dh->getBtMetaInfo();
    if (!bt.name.empty()) {
      strlcpy(st.name, bt.name.c_str(), sizeof st.name);
      strcpy(st.state, "downloading");
    } else {
      snprintf(st.name, sizeof st.name, "torrent %s", aria2::gidToHex(gid).c_str());
      strcpy(st.state, "getting metadata");
    }
    st.done = done;
    st.total = total;
    st.peers = dh->getConnections();
    aria2::deleteDownloadHandle(dh);
  }
  if (gs.numActive == 0) st.peers = 0;
  if (!sd_ok) Serial.printf("[ram] %u of %u KB used\n", (unsigned)(ramfs::bytes_used() >> 10), (unsigned)(ramfs::bytes_cap() >> 10));
  heap_line("now");
  Serial.printf("[task] stack free (bytes): aria2 %u  idle0 %u  idle1 %u\n",
                (unsigned)uxTaskGetStackHighWaterMark(aria2_task),
                (unsigned)uxTaskGetStackHighWaterMark(xTaskGetIdleTaskHandleForCore(0)),
                (unsigned)uxTaskGetStackHighWaterMark(xTaskGetIdleTaskHandleForCore(1)));

  if (WiFi.status() == WL_CONNECTED)
    snprintf(st.net, sizeof st.net, "%s  %d dBm", WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
  else
    strcpy(st.net, "no Wi-Fi");
  strcpy(st.store, sd_ok ? "SD card" : "RAM disk");
  st.down = gs.numActive ? gs.downloadSpeed : 0;  // aria2 keeps the last speed of a stopped download
  st.up = gs.numActive ? gs.uploadSpeed : 0;
  st.secs = (millis() - boot_ms) / 1000;
  st.int_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  st.int_min = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
  st.psram_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  st.psram_min = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
  st.disk_used = sd_ok ? 0 : ramfs::bytes_used();
  st.disk_cap = sd_ok ? 0 : ramfs::bytes_cap();
  st.stack_free = uxTaskGetStackHighWaterMark(aria2_task);
  screen::publish(st);
}

static int on_event(aria2::Session *, aria2::DownloadEvent ev, aria2::A2Gid gid, void *) {
  static const char *names[] = {"?", "START", "PAUSE", "STOP", "COMPLETE", "ERROR", "BT_COMPLETE"};
  Serial.printf("[aria2] event %s %s\n", ev >= 1 && ev <= 6 ? names[ev] : "?", aria2::gidToHex(gid).c_str());
  int code = 0;
  if (aria2::DownloadHandle *dh = aria2::getDownloadHandle(session, gid)) {
    code = dh->getErrorCode();
    aria2::deleteDownloadHandle(dh);
  }
  if (ev == aria2::EVENT_ON_DOWNLOAD_ERROR) {
    // aria2's exit codes: 9 is "not enough disk space", the end of a RAM-disk run
    snprintf(st.state, sizeof st.state, code == 9 ? "stopped: disk full" : "error %d", code);
  } else if (ev == aria2::EVENT_ON_DOWNLOAD_COMPLETE || ev == aria2::EVENT_ON_BT_DOWNLOAD_COMPLETE) {
    if (strcmp(st.state, "getting metadata")) strcpy(st.state, "complete");
  }
  snprintf(st.last_event, sizeof st.last_event, "%s %.8s", ev >= 1 && ev <= 6 ? names[ev] : "?",
           aria2::gidToHex(gid).c_str());
  return 0;
}

static void aria2_main(void *) {
  aria2::libraryInit();
  heap_line("after libraryInit");

  aria2::SessionConfig cfg;
  cfg.keepRunning = true;         // stay up with nothing queued, waiting for serial adds
  cfg.useSignalHandler = false;   // no signals here
  cfg.downloadEventCallback = on_event;
  aria2::KeyVals opts = {
      {"dir", root + "/dl"},
      {"log", "-"},  // stdout, which is the USB serial here
      {"log-level", LOG_LEVEL},
      {"quiet", "true"},
      {"file-allocation", "none"},
      {"disk-cache", "0"},
      {"max-concurrent-downloads", "1"},
      {"bt-max-peers", "8"},
      {"bt-max-open-files", "4"},
      {"bt-request-peer-speed-limit", "0"},
      {"enable-dht", ENABLE_DHT},
      {"enable-dht6", "false"},
      {"disable-ipv6", "true"},
      {"dht-file-path", root + "/dht.dat"},
      {"bt-enable-lpd", "false"},
      {"enable-peer-exchange", "true"},
      {"listen-port", "6881"},
      {"dht-listen-port", "6881"},
      {"seed-time", "0"},
      {"bt-save-metadata", "false"},
      {"auto-save-interval", "0"},
      {"save-session-interval", "1"},  // only once a save-session is set (the "f" test sets one)
      {"summary-interval", "0"},
  };
  session = aria2::sessionNew(opts, cfg);
  if (!session) {
    Serial.println("[aria2] sessionNew failed (see the log lines above)");
    vTaskDelete(nullptr);
  }
  heap_line("after sessionNew");
  if (sd_ok && SD_MMC.exists("/test.torrent")) add("/sd/test.torrent");
  else Serial.println("[aria2] no /sd/test.torrent: type a magnet link or a .torrent path");

  uint32_t last = 0;
  while (!stop) {
    char *what;
    while (xQueueReceive(adds, &what, 0) == pdTRUE) {
      if (!strcmp(what, "f")) fat_test::start(session);
      else add(what);
      free(what);
    }
    fat_test::tick();
    static uint32_t runs = 0;
    runs++;
#if HEAP_CHECK
    if (!heap_caps_check_integrity_all(true)) {
      Serial.printf("[check] heap corrupt BEFORE run #%lu\n", (unsigned long)runs);
      for (;;) vTaskDelay(1000);
    }
#endif
    if (aria2::run(session, aria2::RUN_ONCE) < 0) Serial.println("[aria2] run() error");
#if HEAP_CHECK
    if (!heap_caps_check_integrity_all(true)) {
      Serial.printf("[check] heap corrupt AFTER run #%lu (aria2 did it, or lwIP inside its socket calls)\n",
                    (unsigned long)runs);
      for (;;) vTaskDelay(1000);
    }
#endif
    if (millis() - last >= 2000) {
      last = millis();
      report();
    }
    vTaskDelay(1);  // run() returns about every 100 ms or on socket activity; let the idle task run
  }
  aria2::shutdown(session, true);
  while (aria2::run(session, aria2::RUN_ONCE) == 1) vTaskDelay(10);
  int rv = aria2::sessionFinal(session);
  aria2::libraryDeinit();
  Serial.printf("[aria2] stopped (%d)\n", rv);
  heap_line("after stop");
  vTaskDelete(nullptr);
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.printf("\n[spike] aria2 on ESP32-S3, PSRAM %u B\n", (unsigned)esp_psram_get_size());

  boot_ms = millis();
#ifndef SCREEN
#define SCREEN 1  // 0: no display (for telling a display problem from an aria2 one)
#endif
  if (SCREEN && !screen::begin()) Serial.println("[spike] going on without the screen");

  // Allocations of 4 KB and up go to PSRAM (the framework's default). Lowering
  // this to 64 B moved Wi-Fi/lwIP queues out of internal RAM and the Wi-Fi
  // interrupt crashed on one within seconds of the first peers.
  heap_caps_malloc_extmem_enable(EXTMEM_LIMIT);
  heap_line("boot");

  SD_MMC.setPins(SDMMC_CLK, SDMMC_CMD, SDMMC_DATA);
  if (!SD_MMC.begin("/sd", true)) {
    Serial.println("[sd] mount failed: no card?");
  } else {
    Serial.printf("[sd] %llu MB card, %llu MB free\n", SD_MMC.cardSize() >> 20,
                  (SD_MMC.totalBytes() - SD_MMC.usedBytes()) >> 20);
    SD_MMC.mkdir("/dl");
    sd_ok = true;
    root = "/sd";
  }
  if (!sd_ok) {
    ramfs::begin("/ram", 3 * 1024 * 1024);
    mkdir("/ram/dl", 0777);
    root = "/ram";
    Serial.println("[ram] downloads go to a 3 MB RAM disk at /ram instead");
  }

#if defined(WIFI_SSID) && defined(WIFI_PASSWORD)
  WiFi.persistent(false);  // as in the main firmware: no copy in the Wi-Fi driver's flash
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // modem sleep costs throughput
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("[net] joining the network in secrets.h");
#else
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin();  // whatever network the Wi-Fi driver kept in NVS, if any
  Serial.print("[net] no include/secrets.h: trying the network the Wi-Fi driver saved");
#endif
  for (int i = 0; i < 60 && WiFi.status() != WL_CONNECTED; i++) {
    delay(250);
    Serial.print('.');
  }
  if (WiFi.status() == WL_CONNECTED)
    Serial.printf("\n[net] connected to %s as %s, RSSI %d\n", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(),
                  WiFi.RSSI());
  else
    Serial.println("\n[net] NOT connected: aria2 will find no peers");
  heap_line("after Wi-Fi");

  adds = xQueueCreate(4, sizeof(char *));
  xTaskCreatePinnedToCore(aria2_main, "aria2", ARIA2_STACK, nullptr, 5, &aria2_task, 1);
}

void loop() {
  static char line[512];
  static size_t n = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r' || c == '\n') {
      line[n] = 0;
      if (n == 1 && line[0] == 'q') stop = true;
      else if (n == 1 && line[0] == 's') screen::capture();
      else if (n > 2 && line[0] == 'w' && line[1] == ' ') memwatch::arm(strtoul(line + 2, nullptr, 16));
      else if (n > 0 && session) {
        char *copy = strdup(line);
        if (xQueueSend(adds, &copy, 0) != pdTRUE) free(copy);
      }
      n = 0;
    } else if (n < sizeof(line) - 1) {
      line[n++] = c;
    }
  }
  screen::tick();
  delay(10);
}
