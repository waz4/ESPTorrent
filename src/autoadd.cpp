#include "autoadd.h"

#include <Arduino.h>
#include <Preferences.h>
#include <dirent.h>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <mbedtls/platform.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <time.h>

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>

#include "feed.h"
#include "web.h"

namespace autoadd {

static constexpr uint32_t WATCH_MS = 20000;
static constexpr size_t MAX_TORRENT = 4 * 1024 * 1024;
static constexpr size_t MAX_FEED = 2 * 1024 * 1024;  // read no further into a feed than this
static constexpr int PER_FEED = 5;                    // added from one feed each time, at most
static constexpr size_t SEEN_MAX = 1000, SEEN_KEEP = 800;
static constexpr int LOG_LINES = 8;

static std::mutex mu;  // everything below that both tasks touch
static Config cfg;
static Preferences prefs;
static std::atomic<bool> busy{false}, now_wanted{false};
static uint32_t watch_next = 0, rss_next = 0;  // millis()

struct Pending {
  uint32_t id;
  bool magnet;
  int result;  // 0: waiting for the engine's note; 1: added; -1: failed
};
static std::deque<Pending> pending;
static uint32_t pending_id = 0;
static std::deque<std::string> log_lines;
static std::vector<std::pair<std::string, std::string>> feed_notes;  // url, how its last read went

// ---- Small helpers -------------------------------------------------------------

static void json_str(std::string &o, const std::string &s) {
  o += '"';
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') {
      o += '\\';
      o += (char)c;
    } else if (c < 0x20) {
      char b[8];
      snprintf(b, sizeof b, "\\u%04x", c);
      o += b;
    } else o += (char)c;
  }
  o += '"';
}

static bool ends_i(const std::string &s, const char *suffix) {
  const size_t n = strlen(suffix);
  return s.size() >= n && strcasecmp(s.c_str() + s.size() - n, suffix) == 0;
}

static void trim(std::string &s) {
  size_t a = 0, b = s.size();
  while (a < b && isspace((unsigned char)s[a])) a++;
  while (b > a && isspace((unsigned char)s[b - 1])) b--;
  s = s.substr(a, b - a);
}

static void say(const char *fmt, ...) {
  char m[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(m, sizeof m, fmt, ap);
  va_end(ap);
  Serial.printf("[autoadd] %s\n", m);
  char line[176];
  const time_t now = time(nullptr);
  struct tm t;
  if (now > 1600000000 && localtime_r(&now, &t)) snprintf(line, sizeof line, "%02d:%02d %s", t.tm_hour, t.tm_min, m);
  else snprintf(line, sizeof line, "%s", m);
  std::lock_guard<std::mutex> g(mu);
  log_lines.push_back(line);
  while (log_lines.size() > LOG_LINES) log_lines.pop_front();
}

static void feed_note(const std::string &url, const char *fmt, ...) {
  char m[120];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(m, sizeof m, fmt, ap);
  va_end(ap);
  std::lock_guard<std::mutex> g(mu);
  for (auto &n : feed_notes)
    if (n.first == url) {
      n.second = m;
      return;
    }
  feed_notes.push_back({url, m});
}

static std::string root() {  // "/sd", from the engine's "/sd/torrents"
  const std::string t = engine::torrent_dir();
  const size_t s = t.rfind('/');
  return s == std::string::npos ? "" : t.substr(0, s);
}

static bool exists(const std::string &p) {
  struct stat st;
  return stat(p.c_str(), &st) == 0;
}

// A free name for a .torrent file in the torrents folder, from a title or a file name.
static std::string torrent_path(std::string name) {
  if (ends_i(name, ".torrent")) name.resize(name.size() - 8);
  std::string o;
  for (char c : name) {
    if (o.size() >= 80) break;
    o += (isalnum((unsigned char)c) || strchr(" ._-()[]", c)) ? c : '_';
  }
  trim(o);
  if (o.empty() || o[0] == '.') o = "feed" + o;
  const std::string base = std::string(engine::torrent_dir()) + "/" + o;
  std::string p = base + ".torrent";
  for (int i = 2; exists(p) && i < 100; i++) p = base + " (" + std::to_string(i) + ").torrent";
  return p;
}

// ---- Settings -------------------------------------------------------------------

static bool dir_ok(const std::string &d) {
  if (d.empty() || d.size() > 32 || d[0] == '.') return false;
  for (char c : d)
    if (!isalnum((unsigned char)c) && !strchr(" ._-", c)) return false;
  return true;
}

bool parse_feeds(const std::string &text, std::vector<Feed> &out, std::string &err) {
  out.clear();
  size_t p = 0;
  while (p < text.size()) {
    size_t nl = text.find('\n', p);
    if (nl == std::string::npos) nl = text.size();
    std::string line = text.substr(p, nl - p);
    p = nl + 1;
    Feed f;
    std::string *parts[] = {&f.url, &f.include, &f.exclude};
    size_t q = 0;
    for (int i = 0; i < 3 && q <= line.size(); i++) {
      size_t tab = line.find('\t', q);
      if (tab == std::string::npos || i == 2) tab = line.size();
      *parts[i] = line.substr(q, tab - q);
      trim(*parts[i]);
      q = tab + 1;
    }
    if (f.url.empty()) continue;
    if (strncasecmp(f.url.c_str(), "http://", 7) && strncasecmp(f.url.c_str(), "https://", 8)) {
      err = "A feed address must start with http:// or https://.";
      return false;
    }
    for (const std::string *s : parts)
      for (unsigned char c : *s)
        if (c < 0x20) {
          err = "A feed or filter has a character that can't be used.";
          return false;
        }
    if (f.url.size() > 512 || f.url.find(' ') != std::string::npos) {
      err = "That feed address can't be right.";
      return false;
    }
    if (f.include.size() > 128 || f.exclude.size() > 128) {
      err = "Keep each filter under 128 characters.";
      return false;
    }
    if ((int)out.size() >= MAX_FEEDS) {
      err = "At most 8 feeds.";
      return false;
    }
    out.push_back(f);
  }
  return true;
}

static std::string feeds_text(const std::vector<Feed> &feeds) {
  std::string o;
  for (const auto &f : feeds) o += f.url + "\t" + f.include + "\t" + f.exclude + "\n";
  return o;
}

Config config() {
  std::lock_guard<std::mutex> g(mu);
  return cfg;
}

bool set(const Config &c, std::string &err) {
  if (!dir_ok(c.dir)) {
    err = "Use a folder name of letters, digits, spaces, dots and dashes.";
    return false;
  }
  if (c.every >= sizeof EVERY / sizeof EVERY[0] || (int)c.feeds.size() > MAX_FEEDS) {
    err = "That can't be right.";
    return false;
  }
  std::lock_guard<std::mutex> g(mu);
  const bool rss_was = cfg.rss;
  const bool feeds_changed = feeds_text(c.feeds) != feeds_text(cfg.feeds);
  cfg = c;
  prefs.putBool("watch", c.watch);
  prefs.putString("dir", c.dir.c_str());
  prefs.putBool("rss", c.rss);
  prefs.putUChar("every", c.every);
  prefs.putString("feeds", feeds_text(c.feeds).c_str());
  watch_next = millis();
  if (c.rss && (!rss_was || feeds_changed)) rss_next = millis() + 2000;  // read the new feeds soon
  for (size_t i = 0; i < feed_notes.size();) {  // forget notes on feeds that went
    bool kept = false;
    for (const auto &f : c.feeds) kept |= f.url == feed_notes[i].first;
    if (kept) i++;
    else feed_notes.erase(feed_notes.begin() + i);
  }
  return true;
}

void check_now() { now_wanted = true; }

void json(std::string &o) {
  std::lock_guard<std::mutex> g(mu);
  o = "{\"watch\":";
  o += cfg.watch ? "true" : "false";
  o += ",\"dir\":";
  json_str(o, cfg.dir);
  o += ",\"rss\":";
  o += cfg.rss ? "true" : "false";
  o += ",\"every\":" + std::to_string(cfg.every) + ",\"feeds\":[";
  for (size_t i = 0; i < cfg.feeds.size(); i++) {
    const Feed &f = cfg.feeds[i];
    if (i) o += ',';
    o += "{\"url\":";
    json_str(o, f.url);
    o += ",\"inc\":";
    json_str(o, f.include);
    o += ",\"exc\":";
    json_str(o, f.exclude);
    o += ",\"note\":";
    std::string note;
    for (const auto &n : feed_notes)
      if (n.first == f.url) note = n.second;
    json_str(o, note);
    o += '}';
  }
  o += "],\"busy\":";
  o += busy ? "true" : "false";
  o += ",\"log\":[";
  for (size_t i = 0; i < log_lines.size(); i++) {
    if (i) o += ',';
    json_str(o, log_lines[i]);
  }
  o += "]}";
}

// ---- Adding, and the engine's notes ------------------------------------------------

bool claim(const engine::Note &n) {
  using engine::Event;
  if (n.from_phone || (n.event != Event::Added && n.event != Event::AddFailed)) return false;
  std::lock_guard<std::mutex> g(mu);
  for (auto &p : pending) {
    if (p.result || (n.event == Event::Added && p.magnet != n.magnet)) continue;
    p.result = n.event == Event::Added ? 1 : -1;
    // A .torrent comes in paused for the picker: start it with every file.
    if (n.event == Event::Added && !n.magnet) engine::skip_picking(n.gid);
    return true;
  }
  return false;
}

// 1: added; 0: it was on the list already; -1: the engine could not add it.
static int add_and_wait(const std::string &source, bool magnet) {
  if (engine::added(source)) return 0;
  uint32_t id;
  {
    std::lock_guard<std::mutex> g(mu);
    id = ++pending_id;
    pending.push_back({id, magnet, 0});
  }
  if (magnet) engine::add_magnet(source, false, false);  // no picker: everything starts
  else engine::add_torrent(source, false);
  int result = 0;
  for (int i = 0; i < 300 && !result; i++) {  // up to 30 s for the engine's note
    vTaskDelay(pdMS_TO_TICKS(100));
    std::lock_guard<std::mutex> g(mu);
    for (auto it = pending.begin(); it != pending.end(); ++it)
      if (it->id == id) {
        result = it->result;
        if (result || i == 299) pending.erase(it);
        break;
      }
  }
  return result ? result : engine::added(source) ? 1 : -1;
}

// ---- The watch folder ----------------------------------------------------------------

static std::vector<std::pair<std::string, long>> last_sizes;  // the task's own: one runs at a time

static void mark(const std::string &path, const char *suffix) {
  const std::string to = path + suffix;
  ::remove(to.c_str());
  if (rename(path.c_str(), to.c_str()) != 0) ::remove(path.c_str());  // never twice
}

static bool copy_file(const std::string &from, const std::string &to) {
  FILE *a = fopen(from.c_str(), "rb");
  if (!a) return false;
  FILE *b = fopen(to.c_str(), "wb");
  char *buf = (char *)heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
  bool ok = b && buf;
  size_t n;
  while (ok && (n = fread(buf, 1, 4096, a)) > 0) ok = fwrite(buf, 1, n, b) == n;
  if (ok && ferror(a)) ok = false;
  fclose(a);
  if (b) fclose(b);
  heap_caps_free(buf);
  if (!ok) ::remove(to.c_str());
  return ok;
}

static void watch_torrent(const std::string &path, const std::string &name, long size) {
  int first = -1;
  if (FILE *f = fopen(path.c_str(), "rb")) {
    first = fgetc(f);
    fclose(f);
  }
  if (size > (long)MAX_TORRENT || first != 'd') {
    say("%s: not a .torrent file", name.c_str());
    mark(path, ".bad");
    return;
  }
  // The engine keeps the .torrent it was added from (to add it back, to seed it
  // again): a copy in the torrents folder, as the web page's uploads.
  const std::string dest = torrent_path(name);
  if (!copy_file(path, dest)) {
    say("%s: could not copy it to %s", name.c_str(), engine::torrent_dir());
    return;  // tried again next time
  }
  const int r = add_and_wait(dest, false);
  if (r < 0) {
    ::remove(dest.c_str());
    say("%s: could not add it (a broken .torrent, or on the list already)", name.c_str());
    mark(path, ".bad");
  } else {
    say("%s: added", name.c_str());
    mark(path, ".added");
  }
}

static bool find_magnet(const std::string &text, std::string &out) {
  const size_t a = text.find("magnet:?");
  if (a == std::string::npos) return false;
  size_t b = a;
  while (b < text.size() && !isspace((unsigned char)text[b]) && !strchr("\"'<>", text[b])) b++;
  out = text.substr(a, b - a);
  return true;
}

static void watch_magnet(const std::string &path, const std::string &name, long size) {
  std::string text, uri;
  if (size <= 16384)
    if (FILE *f = fopen(path.c_str(), "rb")) {
      text.resize(size);
      text.resize(fread(&text[0], 1, size, f));
      fclose(f);
    }
  if (!find_magnet(text, uri)) {
    say("%s: no magnet link in it", name.c_str());
    mark(path, ".bad");
    return;
  }
  const int r = add_and_wait(uri, true);
  say("%s: %s", name.c_str(), r > 0 ? "added" : r == 0 ? "on the list already" : "could not add it");
  mark(path, r < 0 ? ".bad" : ".added");
}

static void scan_watch(const Config &c) {
  const std::string dir = root() + "/" + c.dir;
  if (!exists(dir) && mkdir(dir.c_str(), 0777) != 0) {
    say("Could not make the folder %s", dir.c_str());
    return;
  }
  DIR *d = opendir(dir.c_str());
  if (!d) return;
  std::vector<std::pair<std::string, long>> now;
  while (dirent *e = readdir(d)) {
    const std::string name = e->d_name;
    if (name.empty() || name[0] == '.') continue;
    if (!ends_i(name, ".torrent") && !ends_i(name, ".magnet") && !ends_i(name, ".txt")) continue;
    struct stat st;
    if (stat((dir + "/" + name).c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
    now.push_back({name, (long)st.st_size});
    if (now.size() >= 32) break;  // the rest next time
  }
  closedir(d);
  for (const auto &f : now) {
    // Only once its size has held still since the last look: not one still being copied.
    bool steady = false;
    for (const auto &l : last_sizes) steady |= l.first == f.first && l.second == f.second;
    if (!steady || f.second <= 0) continue;
    const std::string path = dir + "/" + f.first;
    if (ends_i(f.first, ".torrent")) watch_torrent(path, f.first, f.second);
    else watch_magnet(path, f.first, f.second);
  }
  last_sizes.swap(now);
}

// ---- RSS ------------------------------------------------------------------------------

// TLS's buffers (some 40 KB a connection) in PSRAM: aria2 needs the internal RAM.
static void *tls_calloc(size_t n, size_t size) {
  void *p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

// GET, the body to sink a piece at a time. false with a reason.
static bool http_get(const std::string &url, size_t max, const std::function<bool(const char *, int)> &sink,
                     std::string &err) {
  esp_http_client_config_t hc = {};
  hc.url = url.c_str();
  hc.timeout_ms = 15000;
  hc.crt_bundle_attach = esp_crt_bundle_attach;
  hc.buffer_size = 2048;
  hc.buffer_size_tx = 1024;
  hc.user_agent = "ESPTorrent";
  esp_http_client_handle_t h = esp_http_client_init(&hc);
  if (!h) {
    err = "out of memory";
    return false;
  }
  esp_http_client_set_header(h, "Accept", "application/rss+xml, application/atom+xml, application/xml, text/xml, */*");
  char *buf = (char *)heap_caps_malloc(2048, MALLOC_CAP_SPIRAM);
  bool ok = false;
  err = "out of memory";
  for (int hop = 0; buf && hop < 6; hop++) {
    if (esp_http_client_open(h, 0) != ESP_OK) {
      err = "could not connect";
      break;
    }
    esp_http_client_fetch_headers(h);
    const int status = esp_http_client_get_status_code(h);
    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
      esp_http_client_set_redirection(h);
      esp_http_client_close(h);
      err = "too many redirects";
      continue;
    }
    if (status != 200) {
      err = "HTTP " + std::to_string(status);
      break;
    }
    size_t got = 0;
    int n;
    ok = true;
    while ((n = esp_http_client_read(h, buf, 2048)) > 0) {
      got += n;
      if (got > max) {
        err = "too big";
        ok = false;
        break;
      }
      if (!sink(buf, n)) break;
    }
    if (n < 0) {
      err = "the connection dropped";
      ok = false;
    }
    break;
  }
  esp_http_client_close(h);
  esp_http_client_cleanup(h);
  heap_caps_free(buf);
  return ok;
}

static std::vector<uint64_t> seen;

static std::string seen_path() { return root() + "/.esptorrent/autoadd-seen.txt"; }

static void load_seen() {
  seen.clear();
  FILE *f = fopen(seen_path().c_str(), "r");
  if (!f) return;
  char line[24];
  while (fgets(line, sizeof line, f))
    if (line[0] != '\n') seen.push_back(strtoull(line, nullptr, 16));
  fclose(f);
}

static bool is_seen(uint64_t h) {
  for (uint64_t s : seen)
    if (s == h) return true;
  return false;
}

static void remember(uint64_t h) {
  seen.push_back(h);
  const bool trim_it = seen.size() > SEEN_MAX;
  if (trim_it) seen.erase(seen.begin(), seen.end() - SEEN_KEEP);
  FILE *f = fopen(seen_path().c_str(), trim_it ? "w" : "a");
  if (!f) return;
  for (size_t i = trim_it ? 0 : seen.size() - 1; i < seen.size(); i++) fprintf(f, "%016llx\n", (unsigned long long)seen[i]);
  fclose(f);
}

// A .torrent from a feed, onto the card. "" if it did not come.
static std::string fetch_torrent(const std::string &url, const std::string &title, std::string &err) {
  const std::string path = torrent_path(title);
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) {
    err = "could not write to the card";
    return "";
  }
  bool first = true, bencoded = true;
  bool ok = http_get(url, MAX_TORRENT, [&](const char *d, int n) {
    if (first) bencoded = d[0] == 'd';
    first = false;
    return bencoded && fwrite(d, 1, n, f) == (size_t)n;
  }, err);
  fclose(f);
  if (ok && (first || !bencoded)) {
    ok = false;
    err = "not a .torrent file";
  }
  if (!ok) {
    ::remove(path.c_str());
    return "";
  }
  return path;
}

static void read_feed(const Feed &fd) {
  struct Want {
    uint64_t h;
    std::string title, target;
    bool magnet;
  };
  std::vector<Want> want;
  int items = 0, matched = 0;
  feed::Parser parser([&](const feed::Item &it) {
    items++;
    if (!feed::wanted(it.title, fd.include, fd.exclude)) return;
    bool magnet;
    std::string t = feed::target(it, magnet);
    if (t.empty()) return;
    matched++;
    const uint64_t h = feed::hash(feed::id(it));
    if ((int)want.size() < PER_FEED && !is_seen(h)) want.push_back({h, it.title, t, magnet});
  });
  std::string err;
  if (!http_get(fd.url, MAX_FEED, [&](const char *d, int n) { parser.feed(d, n); return true; }, err)) {
    say("Feed %.60s: %s", fd.url.c_str(), err.c_str());
    feed_note(fd.url, "Could not read it: %s", err.c_str());
    return;
  }
  int added = 0;
  for (const Want &w : want) {
    std::string source = w.target;
    if (!w.magnet) {
      source = fetch_torrent(w.target, w.title, err);
      if (source.empty()) {
        say("%.60s: %s", w.title.c_str(), err.c_str());
        continue;  // tried again next time
      }
    }
    const int r = add_and_wait(source, w.magnet);
    if (r < 0 && !w.magnet) ::remove(source.c_str());
    remember(w.h);  // added or not, once: a bad one isn't tried every time
    if (r > 0) added++;
    say("%.60s: %s", w.title.c_str(), r > 0 ? "added" : r == 0 ? "on the list already" : "could not add it");
  }
  const time_t now = time(nullptr);
  struct tm t;
  char when[8] = "";
  if (now > 1600000000 && localtime_r(&now, &t)) snprintf(when, sizeof when, "%02d:%02d", t.tm_hour, t.tm_min);
  feed_note(fd.url, "%s%s%d items, %d match, %d added", when, *when ? " · " : "", items, matched, added);
}

static void read_feeds(const Config &c) {
  static bool tls_in_psram = false;
  if (!tls_in_psram) {
    mbedtls_platform_set_calloc_free(tls_calloc, heap_caps_free);
    tls_in_psram = true;
  }
  load_seen();
  for (const Feed &f : c.feeds) {
    if (!web::connected() || !engine::sd_ok()) break;
    read_feed(f);
  }
  seen.clear();
  seen.shrink_to_fit();
}

// ---- The task ---------------------------------------------------------------------------

enum : uint32_t { WATCH = 1, RSS = 2 };

static void task(void *arg) {
  const uint32_t what = (uint32_t)(uintptr_t)arg;
  const Config c = config();
  if (what & WATCH) scan_watch(c);
  if (what & RSS) read_feeds(c);
  busy = false;
  vTaskDelete(nullptr);
}

void begin() {
  std::lock_guard<std::mutex> g(mu);
  prefs.begin("autoadd", false);
  cfg.watch = prefs.getBool("watch", false);
  cfg.dir = prefs.getString("dir", "watch").c_str();
  if (!dir_ok(cfg.dir)) cfg.dir = "watch";
  cfg.rss = prefs.getBool("rss", false);
  cfg.every = prefs.getUChar("every", 1);
  if (cfg.every >= sizeof EVERY / sizeof EVERY[0]) cfg.every = 1;
  std::string err;
  if (!parse_feeds(prefs.getString("feeds", "").c_str(), cfg.feeds, err)) cfg.feeds.clear();
  watch_next = millis() + 5000;
  rss_next = millis() + 30000;  // the network and the engine first
}

void tick() {
  if (busy || !engine::sd_ok()) return;
  const uint32_t now = millis();
  uint32_t what = 0;
  {
    std::lock_guard<std::mutex> g(mu);
    const bool online = web::connected();
    const bool asked = now_wanted.exchange(false);
    if (cfg.watch && (asked || (int32_t)(now - watch_next) >= 0)) {
      what |= WATCH;
      watch_next = now + WATCH_MS;
    }
    if (cfg.rss && !cfg.feeds.empty() && online && (asked || (int32_t)(now - rss_next) >= 0)) {
      what |= RSS;
      rss_next = now + EVERY[cfg.every] * 60000u;
    }
  }
  if (!what) return;
  busy = true;
  if (xTaskCreate(task, "autoadd", 8192, (void *)(uintptr_t)what, 1, nullptr) != pdPASS) {
    busy = false;
    say("Not enough memory to start");
  }
}

}  // namespace autoadd
