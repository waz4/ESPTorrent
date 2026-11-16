// Serial 'G' (a test): files past 2 GiB on the card, through big_file.h, and
// whether aria2 takes a torrent with a 3 GiB file and a 5 GiB one (refused on
// FAT32, taken on exFAT). On exFAT it also writes at 5 GiB.
#include <Arduino.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>

#include <string>
#include <vector>

#include "../../spikes/aria2-esp32/lib/aria2/port/big_file.h"
#include "engine.h"

namespace {

void fill(uint8_t *b, int n, uint32_t seed) {
  for (int i = 0; i < n; i++) b[i] = (uint8_t)((seed >> (8 * (i & 3))) + i * 7);
}

// A .torrent of one file of this many bytes, with made-up piece hashes.
bool make_torrent(const char *path, const char *name, int64_t length) {
  const int64_t piece = 16 << 20;
  const int64_t pieces = (length + piece - 1) / piece;
  FILE *f = fopen(path, "wb");
  if (!f) return false;
  const std::string head = "d4:infod6:lengthi" + std::to_string(length) + "e4:name" + std::to_string(strlen(name)) +
                           ":" + name + "12:piece lengthi" + std::to_string(piece) + "e6:pieces" +
                           std::to_string(pieces * 20) + ":";
  fputs(head.c_str(), f);
  uint8_t h[20];
  for (int64_t i = 0; i < pieces; i++) {
    fill(h, 20, (uint32_t)i);
    fwrite(h, 1, 20, f);
  }
  fputs("ee", f);
  fclose(f);
  return true;
}

// Off the list: the test's torrents (they would never finish: made-up hashes).
void clean_up() {
  engine::Snapshot snap;
  engine::snapshot(snap);
  for (const auto &t : snap.list) {
    Serial.printf("[big] on the list: %s \"%s\"%s\n", t.gid.c_str(), t.name.c_str(),
                  t.name.rfind("bigtest", 0) == 0 ? ": removing it" : "");
    if (t.name.rfind("bigtest", 0) == 0) engine::remove(t.gid, true);
  }
}

void run(void *) {
  clean_up();  // what an earlier run left
  static const char *P = "/sd/bigtest.bin";
  // Just past 2 GiB and 3.5 GiB, then 5 GiB when the card takes it (exFAT).
  std::vector<int64_t> AT = {0x80000000LL + 123, 0xE0000000LL};
  if (a2big_size_max() > 0xFFFFFFFFLL) AT.push_back((5LL << 30) + 77);
  static uint8_t w[4096], r[4096];
  bool ok = true;
  uint32_t t0 = millis();
  int fd = a2big_open(P, O_CREAT | O_RDWR | O_TRUNC, 0666);
  Serial.printf("[big] open %s -> %d\n", P, fd);
  if (fd < 0) ok = false;
  for (int64_t at : AT) {
    if (!ok) break;
    const uint32_t t = millis();
    errno = 0;
    const int64_t s = a2big_lseek(fd, at, SEEK_SET);
    if (s != at) Serial.printf("[big] seek failed: errno %d\n", errno);
    fill(w, sizeof w, (uint32_t)at);
    const ssize_t n = s == at ? a2big_write(fd, w, sizeof w) : -1;
    Serial.printf("[big] write 4 KB at %lld: seek %lld, wrote %d (%lu ms)\n", (long long)at, (long long)s, (int)n,
                  (unsigned long)(millis() - t));
    ok = ok && n == (ssize_t)sizeof w;
  }
  if (fd >= 0) a2big_close(fd);
  const int64_t want = AT.back() + (int64_t)sizeof w;
  const int64_t size = a2big_size(P);
  struct stat st;
  stat(P, &st);
  Serial.printf("[big] size %lld (want %lld); the VFS's stat says %ld\n", (long long)size, (long long)want, (long)st.st_size);
  ok = ok && size == want;
  fd = a2big_open(P, O_RDONLY, 0);
  for (int64_t at : AT) {
    if (!ok || fd < 0) break;
    fill(w, sizeof w, (uint32_t)at);
    const bool s = a2big_lseek(fd, at, SEEK_SET) == at;
    const bool same = s && a2big_read(fd, r, sizeof r) == (ssize_t)sizeof r && memcmp(w, r, sizeof r) == 0;
    Serial.printf("[big] read back at %lld: %s\n", (long long)at, same ? "same" : "DIFFERENT");
    ok = ok && same;
  }
  if (fd >= 0) a2big_close(fd);
  Serial.printf("[big] remove: %d\n", remove(P));
  Serial.printf("[big] files past 2 GiB: %s (%lu ms), biggest file %lld\n", ok ? "PASS" : "FAIL",
                (unsigned long)(millis() - t0), (long long)a2big_size_max());

  // aria2: a 1 GiB file (a control) and a 3 GiB one are taken; a 5 GiB one only on exFAT.
  mkdir("/sd/torrents", 0777);
  if (make_torrent("/sd/torrents/bigtest-1g.torrent", "bigtest-1g.bin", 1LL << 30))
    engine::add_torrent("/sd/torrents/bigtest-1g.torrent", false);
  delay(3000);
  if (make_torrent("/sd/torrents/bigtest-3g.torrent", "bigtest-3g.bin", 3LL << 30))
    engine::add_torrent("/sd/torrents/bigtest-3g.torrent", false);
  delay(3000);
  if (make_torrent("/sd/torrents/bigtest-5g.torrent", "bigtest-5g.bin", 5LL << 30))
    engine::add_torrent("/sd/torrents/bigtest-5g.torrent", false);
  delay(3000);  // aria2 has read them: off the card's list of .torrent files
  remove("/sd/torrents/bigtest-1g.torrent");
  remove("/sd/torrents/bigtest-3g.torrent");
  remove("/sd/torrents/bigtest-5g.torrent");
  clean_up();
  vTaskDelete(nullptr);
}

}  // namespace

void big_test() { xTaskCreate(run, "big_test", 8192, nullptr, 1, nullptr); }
