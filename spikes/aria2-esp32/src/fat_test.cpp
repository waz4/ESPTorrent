// Serial "f": aria2 on a real FAT filesystem (ESP-IDF FatFs, the SD card's
// driver) with no SD card. Mounts the flash data partition ("ffat",
// 3.4 MB, formatted FAT on first use) at /fat and checks patches/0003:
//
//  1. names: a torrent called "a:b?c" holding "x*y|z.txt". FAT refuses those
//     characters; aria2 should write "a%3Ab%3Fc/x%2Ay%7Cz.txt".
//  2. sizes: off_t is 32 bits, so one file can be 2 GiB - 1 at most. aria2
//     refuses a 2.5 GiB single-file torrent when it is added ("Too large file
//     size"), and takes a 3 GiB torrent of two 1.5 GiB files.
//  3. rename over an existing file: the session file is saved every second by
//     renaming a temporary file over it. After torrent 1 is removed, the file
//     must no longer list it; FatFs without the fix keeps the first save.
//
// Every aria2 call happens on the aria2 task (tick() is called from its loop).
#include "fat_test.h"

#include <Arduino.h>
#include <FFat.h>
#include <dirent.h>
#include <sys/stat.h>

#include <string>
#include <utility>
#include <vector>

namespace fat_test {

static aria2::Session *session = nullptr;
static int step = -1;
static uint32_t at = 0;
static aria2::A2Gid gid_names = 0, gid_big = 0, gid_multi = 0;
static int add_big = 0, add_multi = 0;
static int fails = 0;

static std::string bstr(const std::string &s) { return std::to_string(s.size()) + ":" + s; }

// A .torrent with made-up piece hashes: enough for aria2 to create the files.
// files empty: a single-file torrent of length bytes.
static std::string torrent(const char *name, std::vector<std::pair<std::string, int64_t>> files, int64_t length,
                           int64_t piece) {
  if (!files.empty()) {
    length = 0;
    for (auto &f : files) length += f.second;
  }
  const int64_t n = (length + piece - 1) / piece;
  std::string pieces(n * 20, '\x5a');
  std::string info = "d";
  if (!files.empty()) {
    info += "5:filesl";
    for (auto &f : files) info += "d6:lengthi" + std::to_string(f.second) + "e4:pathl" + bstr(f.first) + "ee";
    info += "e4:name" + bstr(name);
  } else {
    info += "6:lengthi" + std::to_string(length) + "e4:name" + bstr(name);
  }
  info += "12:piece lengthi" + std::to_string(piece) + "e6:pieces" + bstr(pieces) + "e";
  return "d4:info" + info + "e";
}

static bool write(const char *path, const std::string &data) {
  FILE *f = fopen(path, "wb");
  if (!f) return false;
  const bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
  return fclose(f) == 0 && ok;
}

static std::string read(const char *path) {
  std::string s;
  if (FILE *f = fopen(path, "rb")) {
    char b[256];
    size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0) s.append(b, n);
    fclose(f);
  }
  return s;
}

static void tree(const std::string &dir, int depth = 0) {
  DIR *d = opendir(dir.c_str());
  if (!d) return;
  while (dirent *e = readdir(d)) {
    const std::string p = dir + "/" + e->d_name;
    struct stat st;
    stat(p.c_str(), &st);
    Serial.printf("[fat]   %*s%s%s  %ld B\n", depth * 2, "", e->d_name, S_ISDIR(st.st_mode) ? "/" : "", (long)st.st_size);
    if (S_ISDIR(st.st_mode)) tree(p, depth + 1);
  }
  closedir(d);
}

static void check(bool ok, const char *what) {
  Serial.printf("[fat] %s  %s\n", ok ? "PASS" : "FAIL", what);
  if (!ok) fails++;
}

void start(aria2::Session *s) {
  session = s;
  if (!FFat.begin(true, "/fat", 10, "ffat")) {
    Serial.println("[fat] could not mount or format the ffat partition (partitions.csv)");
    return;
  }
  Serial.printf("[fat] /fat mounted: %u KB, %u KB free\n", (unsigned)(FFat.totalBytes() >> 10),
                (unsigned)(FFat.freeBytes() >> 10));
  // A clean slate: earlier runs' files.
  for (const char *p : {"/fat/session.txt", "/fat/t1.torrent", "/fat/t2.torrent", "/fat/t3.torrent"}) unlink(p);
  mkdir("/fat/dl", 0777);

  // FatFs itself: rename onto an existing file (what patches/0003 works round).
  write("/fat/r1", "one");
  write("/fat/r2", "two");
  const int r = rename("/fat/r1", "/fat/r2");
  Serial.printf("[fat] plain rename() over an existing file: %d (errno %d)%s\n", r, r ? errno : 0,
                r ? ", so aria2 needs the fix" : "");
  unlink("/fat/r1");
  unlink("/fat/r2");

  write("/fat/t1.torrent", torrent("a:b?c", {{"x*y|z.txt", 100 * 1024}}, 0, 16 * 1024));
  write("/fat/t2.torrent", torrent("big.bin", {}, 2560LL << 20, 4 << 20));
  write("/fat/t3.torrent", torrent("two", {{"one.bin", 1536LL << 20}, {"two.bin", 1536LL << 20}}, 0, 4 << 20));
  aria2::changeGlobalOption(session, {{"save-session", "/fat/session.txt"}});
  const aria2::KeyVals opts = {{"dir", "/fat/dl"}};
  const int a = aria2::addTorrent(session, &gid_names, "/fat/t1.torrent", opts);
  add_big = aria2::addTorrent(session, &gid_big, "/fat/t2.torrent", opts);
  add_multi = aria2::addTorrent(session, &gid_multi, "/fat/t3.torrent", opts);
  Serial.printf("[fat] added: names -> %d, one 2.5 GiB file -> %d, two 1.5 GiB files -> %d\n", a, add_big,
                add_multi);
  fails = 0;
  step = 0;
  at = millis();
}

static aria2::DownloadStatus status(aria2::A2Gid g, int *code = nullptr) {
  aria2::DownloadHandle *h = aria2::getDownloadHandle(session, g);
  if (!h) return aria2::DOWNLOAD_REMOVED;
  auto s = h->getStatus();
  if (code) *code = h->getErrorCode();
  aria2::deleteDownloadHandle(h);
  return s;
}

void tick() {
  if (step < 0 || millis() - at < 4000) return;
  at = millis();
  if (step == 0) {
    Serial.println("[fat] /fat/dl after 4 s:");
    tree("/fat/dl");
    struct stat st;
    check(stat("/fat/dl/a%3Ab%3Fc/x%2Ay%7Cz.txt", &st) == 0, "names: a%3Ab%3Fc/x%2Ay%7Cz.txt was created");
    check(status(gid_names) == aria2::DOWNLOAD_ACTIVE, "names: the torrent is running");
    check(add_big != 0, "sizes: a 2.5 GiB single file is refused when added");
    const auto m = status(gid_multi);  // waiting: the harness runs one download at a time
    check(add_multi == 0 && (m == aria2::DOWNLOAD_ACTIVE || m == aria2::DOWNLOAD_WAITING),
          "sizes: 3 GiB in two 1.5 GiB files is taken (running or queued)");
    aria2::removeDownload(session, gid_multi, true);
    const std::string ses = read("/fat/session.txt");
    Serial.printf("[fat] session.txt (%u B):\n%s", (unsigned)ses.size(), ses.c_str());
    check(ses.find("gid=" + aria2::gidToHex(gid_names)) != std::string::npos, "session: torrent 1 is in the saved session");
    aria2::removeDownload(session, gid_names, true);
    step = 1;
  } else if (step == 1) {
    const std::string ses = read("/fat/session.txt");
    Serial.printf("[fat] session.txt 4 s after removing torrent 1 (%u B):\n%s", (unsigned)ses.size(),
                  ses.c_str());
    check(ses.find("gid=" + aria2::gidToHex(gid_names)) == std::string::npos,
          "rename: a later save replaced the session file");
    struct stat st;
    check(stat("/fat/session.txt__temp", &st) != 0, "rename: no temporary file left behind");
    Serial.printf("[fat] %s: %d failed\n", fails ? "FAILED" : "ALL PASSED", fails);
    aria2::changeGlobalOption(session, {{"save-session", ""}});
    step = -1;
  }
}

}  // namespace fat_test
