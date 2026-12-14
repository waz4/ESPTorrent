#include "web.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <dirent.h>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <esp_rom_crc.h>
#include <esp_sntp.h>

#include <fcntl.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "port/big_file.h"  // aria2-embedded's aria2
#include "auth.h"
#include "autoadd.h"
#include "bulk.h"
#include "engine.h"
#include "hal/rtc.h"
#include "net.h"
#include "settings.h"
#include "setup_page.h"
#include "tailnet.h"
#include "ui/ui.h"

// ESP-IDF's HTTP server, not Arduino's WebServer: aria2's source folder has its
// own base64.h, which WebServer would include in place of Arduino's. The server
// runs in its own task. The engine's calls are safe from it; settings and the
// screens are not, so a settings change waits for tick() on the loop task.

#ifdef TORRENT_IDF_BUILD  // torrent_fast: ESP-IDF names it by the file's name alone
extern const char page_start[] asm("_binary_index_html_start");
extern const char page_end[] asm("_binary_index_html_end");
#else
extern const char page_start[] asm("_binary_web_index_html_start");
extern const char page_end[] asm("_binary_web_index_html_end");
#endif

namespace web {

static httpd_handle_t server = nullptr;
static volatile bool ntp_synced = false;
static constexpr size_t MAX_TORRENT = 4 * 1024 * 1024;

static std::mutex lock;
static bool settings_waiting = false;
static std::atomic<int> lock_wanted{-1};  // -1: nothing asked; 0, 1: for tick() to carry out
static settings::Values settings_new;

// ---- Small helpers -------------------------------------------------------------

static void url_decode(std::string &s) {
  std::string o;
  o.reserve(s.size());
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
      o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16);
      i += 2;
    } else {
      o += s[i] == '+' ? ' ' : s[i];
    }
  }
  s.swap(o);
}

// A field of "a=1&b=2" (a form body or a query string), decoded.
static bool field(const std::string &form, const char *key, std::string &out) {
  const size_t kl = strlen(key);
  for (size_t p = 0; p <= form.size();) {
    size_t amp = form.find('&', p);
    if (amp == std::string::npos) amp = form.size();
    if (amp - p > kl && form.compare(p, kl, key) == 0 && form[p + kl] == '=') {
      out = form.substr(p + kl + 1, amp - p - kl - 1);
      url_decode(out);
      return true;
    }
    p = amp + 1;
  }
  return false;
}

static int field_int(const std::string &form, const char *key, int fallback) {
  std::string v;
  return field(form, key, v) && !v.empty() ? atoi(v.c_str()) : fallback;
}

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
    } else {
      o += (char)c;
    }
  }
  o += '"';
}

static esp_err_t send_json(httpd_req_t *r, const std::string &body, const char *status = "200 OK") {
  httpd_resp_set_status(r, status);
  httpd_resp_set_type(r, "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_send(r, body.data(), body.size());
}

static esp_err_t fail(httpd_req_t *r, const char *status, const char *message) {
  std::string o = "{\"error\":";
  json_str(o, message);
  o += '}';
  return send_json(r, o, status);
}

// How long a client may keep a connection open without moving any bytes, sending
// or receiving, before we give up on it. Without a limit, one that stops reading
// (or sending its body) holds the sender for good; on the httpd thread that
// freezes the whole web server until the socket closes.
static constexpr uint32_t STALL_MS = 30 * 1000;

// Fails if the body is over max (nothing read), or the client went away or
// stopped sending part way: then the rest of the body is still on the socket,
// so the session is closed after the answer.
static bool read_body(httpd_req_t *r, std::string &out, size_t max) {
  if (r->content_len > max) return false;
  out.resize(r->content_len);
  size_t got = 0;
  uint32_t last = millis();
  while (got < r->content_len) {
    const int n = httpd_req_recv(r, &out[got], r->content_len - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT && millis() - last < STALL_MS) continue;
    if (n <= 0) {
      if (n == HTTPD_SOCK_ERR_TIMEOUT) Serial.printf("[web] %s: the client stopped sending, giving up\n", r->uri);
      httpd_sess_trigger_close(r->handle, httpd_req_to_sockfd(r));
      return false;
    }
    got += n;
    last = millis();
  }
  return true;
}

// What to answer when read_body fails.
static esp_err_t body_fail(httpd_req_t *r, size_t max, const char *too_long) {
  if (r->content_len > max) return fail(r, "413 Payload Too Large", too_long);
  return fail(r, "408 Request Timeout", "The request did not arrive whole.");
}

static std::string cookie(httpd_req_t *r) {
  char v[40];
  size_t n = sizeof v;
  if (httpd_req_get_cookie_val(r, "sid", v, &n) != ESP_OK) return "";
  return v;
}

static void set_cookie(httpd_req_t *r, const std::string &token) {
  static char c[160];  // must outlive the call: httpd sends headers later
  snprintf(c, sizeof c, "sid=%s; Path=/; HttpOnly; SameSite=Strict; Max-Age=%d", token.c_str(),
           token.empty() ? 0 : 400 * 24 * 3600);
  httpd_resp_set_hdr(r, "Set-Cookie", c);
}

static const char *state_name(engine::State s) {
  using engine::State;
  switch (s) {
    case State::Metadata: return "metadata";
    case State::Downloading: return "downloading";
    case State::Waiting: return "waiting";
    case State::Paused: return "paused";
    case State::Seeding: return "seeding";
    case State::Done: return "done";
    case State::Error: return "error";
  }
  return "";
}

// ---- The API ----------------------------------------------------------------------

static esp_err_t api_state(httpd_req_t *r) {
  engine::Snapshot s;
  engine::snapshot(s);
  std::string o;
  o.reserve(256 + s.list.size() * 320);
  char b[320];
  snprintf(b, sizeof b,
           "{\"down\":%d,\"up\":%d,\"sd\":%s,\"ram\":%s,\"sd_total\":%llu,\"sd_free\":%llu,\"seq\":%lu,\"list\":[",
           s.down, s.up, s.sd ? "true" : "false", s.ram ? "true" : "false", (unsigned long long)s.sd_total,
           (unsigned long long)s.sd_free, (unsigned long)s.seq);
  o += b;
  for (size_t i = 0; i < s.list.size(); i++) {
    const auto &t = s.list[i];
    if (i) o += ',';
    o += "{\"gid\":";
    json_str(o, t.gid);
    o += ",\"name\":";
    json_str(o, t.name);
    snprintf(b, sizeof b,
             ",\"state\":\"%s\",\"total\":%lld,\"done\":%lld,\"uploaded\":%lld,\"down\":%d,\"up\":%d,\"peers\":%d,"
             "\"files\":%d,\"picked\":%d,\"error\":%d,\"finished\":%lu,\"ratio\":%.2f,\"choosing\":%s,\"checking\":%s,\"no_seed\":%s}",
             state_name(t.state), (long long)t.total, (long long)t.done, (long long)t.uploaded, t.down, t.up, t.peers,
             t.files, t.picked, t.error, (unsigned long)t.finished, settings::shown_ratio(t.seed_ratio), t.choosing ? "true" : "false",
             t.checking ? "true" : "false", t.no_seed ? "true" : "false");
    o += b;
  }
  const settings::Values &v = settings::v;
  snprintf(b, sizeof b,
           "],\"settings\":{\"down\":%d,\"up\":%d,\"night\":%s,\"seed\":%d,\"running\":%d,\"brightness\":%d,"
           "\"sleep\":%d},\"locked\":%s,\"running\":%d,\"paused\":%d,\"ip\":\"%s\",\"ssid\":",
           v.down, v.up, v.night ? "true" : "false", v.seed, v.running, v.brightness, v.sleep,
           settings::lockdown() ? "true" : "false", bulk::count_running(s), bulk::count_paused(s),
           net::connected() ? WiFi.localIP().toString().c_str() : "");
  o += b;
  json_str(o, net::connected() ? net::ssid() : "");
  o += '}';
  return send_json(r, o);
}

static esp_err_t api_files(httpd_req_t *r, const std::string &query) {
  std::string gid;
  field(query, "gid", gid);
  std::vector<engine::File> fl;
  if (!engine::files(gid, fl)) return fail(r, "404 Not Found", "No file list for that torrent yet.");
  std::string o = "{\"files\":[";
  char b[120];
  for (size_t i = 0; i < fl.size(); i++) {
    if (i) o += ',';
    snprintf(b, sizeof b, "{\"i\":%d,\"len\":%lld,\"done\":%lld,\"sel\":%s,\"path\":", fl[i].index,
             (long long)fl[i].length, (long long)fl[i].completed, fl[i].selected ? "true" : "false");
    o += b;
    json_str(o, fl[i].path);
    o += '}';
  }
  o += "]}";
  return send_json(r, o);
}

// ---- The card's files: listing and downloading -----------------------------------

// A path inside the card, as the page sends it ("downloads/Film/a.mkv", "" for the
// top): no "..", no hidden parts, no backslashes. Gives "/sd/..." or "" if refused.
static std::string card_path(const std::string &rel) {
  std::string out = "/sd";
  size_t p = 0;
  while (p < rel.size()) {
    size_t q = rel.find('/', p);
    if (q == std::string::npos) q = rel.size();
    const std::string part = rel.substr(p, q - p);
    if (part.empty() || part[0] == '.' || part.find('\\') != std::string::npos) return "";
    out += '/';
    out += part;
    p = q + 1;
  }
  return out;
}

static bool ends_with(const std::string &s, const char *end) {
  const size_t n = strlen(end);
  return s.size() >= n && s.compare(s.size() - n, n, end) == 0;
}

static esp_err_t api_browse(httpd_req_t *r, const std::string &query) {
  if (!engine::sd_ok()) return fail(r, "503 Service Unavailable", "The board has no SD card.");
  std::string rel;
  field(query, "path", rel);
  const std::string dir = card_path(rel);
  if (dir.empty()) return fail(r, "400 Bad Request", "Not a folder on the card.");
  DIR *d = opendir(dir.c_str());
  if (!d) return fail(r, "404 Not Found", "That folder is not on the card.");
  struct Item {
    std::string name;
    bool folder;
    long long size;
  };
  std::vector<Item> items;
  std::vector<std::string> control;  // aria2's "<name>.aria2": that name is still downloading
  while (dirent *e = readdir(d)) {
    const std::string n = e->d_name;
    if (n.empty() || n[0] == '.') continue;
    if (ends_with(n, ".aria2")) {
      control.push_back(n.substr(0, n.size() - 6));
      continue;
    }
    items.push_back({n, e->d_type == DT_DIR, 0});
  }
  closedir(d);
  for (auto &it : items) {
    struct stat st;
    if (stat((dir + "/" + it.name).c_str(), &st) == 0) {
      it.folder = S_ISDIR(st.st_mode);
      if (!it.folder) {  // off_t is 32-bit: FatFs has the true size (exFAT goes past 4 GB)
        const int64_t big = a2big_size((dir + "/" + it.name).c_str());
        it.size = big >= 0 ? big : (long long)(unsigned long)st.st_size;
      }
    }
  }
  std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) {
    if (a.folder != b.folder) return a.folder;
    return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
  });
  std::string o = "{\"items\":[";
  char b[64];
  for (size_t i = 0; i < items.size(); i++) {
    const Item &it = items[i];
    if (i) o += ',';
    o += "{\"name\":";
    json_str(o, it.name);
    const bool partial = std::find(control.begin(), control.end(), it.name) != control.end();
    snprintf(b, sizeof b, ",\"dir\":%s,\"size\":%lld,\"partial\":%s}", it.folder ? "true" : "false", it.size,
             partial ? "true" : "false");
    o += b;
  }
  o += "]}";
  return send_json(r, o);
}

// A download runs in a task of its own, so a long one does not hold up the page:
// the server task hands the request over (async) and goes back to serving.
static std::atomic<int> sending{0};
static constexpr int MAX_SENDING = 2;
static constexpr size_t SEND_CHUNK = 16 * 1024;

struct Send {
  httpd_req_t *req;
  std::string path, name;
  long long from, to, size;  // bytes from..to of size (inclusive)
  bool partial;              // answering a Range request
};

// False if the client went away or stopped reading (nothing went out for
// STALL_MS). Callers then close the session: the length already sent no longer holds.
static bool send_all(httpd_req_t *r, const char *p, size_t n) {
  uint32_t last = millis();
  while (n) {
    const int k = httpd_send(r, p, n);
    if (k == HTTPD_SOCK_ERR_TIMEOUT && millis() - last < STALL_MS) continue;
    if (k <= 0) {
      if (k == HTTPD_SOCK_ERR_TIMEOUT) Serial.printf("[web] %s: the client stopped reading, giving up\n", r->uri);
      return false;
    }
    p += k, n -= k;
    last = millis();
  }
  return true;
}

// For Content-Disposition: aria2 writes " * : < > ? \ |" as %XX on the card; the
// phone gets the real name back (RFC 5987), with a plain-ASCII fallback.
static void disposition(std::string &o, const std::string &raw) {
  std::string name;
  for (size_t i = 0; i < raw.size(); i++) {
    if (raw[i] == '%' && i + 2 < raw.size() && isxdigit((unsigned char)raw[i + 1]) && isxdigit((unsigned char)raw[i + 2])) {
      name += (char)strtol(raw.substr(i + 1, 2).c_str(), nullptr, 16);
      i += 2;
    } else {
      name += raw[i];
    }
  }
  std::string ascii, enc;
  for (unsigned char c : name) {
    ascii += (c >= 0x20 && c < 0x7f && c != '"' && c != '\\' && c != '%') ? (char)c : '_';
    if (isalnum(c) || strchr("-._~", c)) enc += (char)c;
    else {
      char h[4];
      snprintf(h, sizeof h, "%%%02X", c);
      enc += h;
    }
  }
  o += "Content-Disposition: attachment; filename=\"" + ascii + "\"; filename*=UTF-8''" + enc + "\r\n";
}

static void send_task(void *arg) {
  Send *s = (Send *)arg;
  // Through FatFs directly: the VFS's 32-bit off_t cannot seek past 2 GB.
  const int f = a2big_open(s->path.c_str(), O_RDONLY, 0);
  char *buf = (char *)heap_caps_malloc(SEND_CHUNK, MALLOC_CAP_SPIRAM);
  bool ok = f >= 0 && buf && (s->from == 0 || a2big_lseek(f, s->from, SEEK_SET) == s->from);
  std::string h;
  char line[160];
  if (ok) {
    h = s->partial ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
    snprintf(line, sizeof line, "Content-Length: %lld\r\n", s->to - s->from + 1);
    h += line;
    if (s->partial) {
      snprintf(line, sizeof line, "Content-Range: bytes %lld-%lld/%lld\r\n", s->from, s->to, s->size);
      h += line;
    }
    h += "Content-Type: application/octet-stream\r\nAccept-Ranges: bytes\r\nCache-Control: no-store\r\n"
         "X-Content-Type-Options: nosniff\r\n";
    disposition(h, s->name);
    h += "\r\n";
  } else {
    h = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\n\r\n";
  }
  bool sent = send_all(s->req, h.data(), h.size());
  long long left = s->to - s->from + 1;
  while (ok && sent && left > 0) {
    const size_t want = left < (long long)SEND_CHUNK ? (size_t)left : SEND_CHUNK;
    const ssize_t got = a2big_read(f, buf, want);
    if (got <= 0) break;
    sent = send_all(s->req, buf, got);
    left -= got;
  }
  if (f >= 0) a2big_close(f);
  heap_caps_free(buf);
  // Cut short (the phone stopped it, or a read failed): close the connection, as
  // the length already sent no longer holds.
  if (!ok || !sent || left > 0) httpd_sess_trigger_close(server, httpd_req_to_sockfd(s->req));
  httpd_req_async_handler_complete(s->req);
  Serial.printf("[web] sent %s%s\n", s->name.c_str(), left > 0 ? " (cut short)" : "");
  delete s;
  sending--;
  vTaskDelete(nullptr);
}

static esp_err_t api_download(httpd_req_t *r, const std::string &query) {
  if (!engine::sd_ok()) return fail(r, "503 Service Unavailable", "The board has no SD card.");
  std::string rel;
  field(query, "path", rel);
  const std::string path = card_path(rel);
  struct stat st;
  if (path.empty() || stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
    return fail(r, "404 Not Found", "That file is not on the card.");
  const int64_t big = a2big_size(path.c_str());
  const long long size = big >= 0 ? big : (long long)(unsigned long)st.st_size;
  long long from = 0, to = size - 1;
  bool partial = false;
  char range[48];
  if (size > 0 && httpd_req_get_hdr_value_str(r, "Range", range, sizeof range) == ESP_OK) {
    long long a = -1, b = -1;
    if (sscanf(range, "bytes=%lld-%lld", &a, &b) >= 1 && a >= 0 && a < size) {
      from = a;
      if (b >= a && b < size) to = b;
      partial = true;
    }
  }
  if (++sending > MAX_SENDING) {
    sending--;
    return fail(r, "503 Service Unavailable", "Two files are downloading already. Try again when one is done.");
  }
  httpd_req_t *copy = nullptr;
  if (httpd_req_async_handler_begin(r, &copy) != ESP_OK) {
    sending--;
    return fail(r, "500 Internal Server Error", "Could not start the download.");
  }
  Send *s = new Send{copy, path, path.substr(path.rfind('/') + 1), from, to, size, partial};
  if (xTaskCreate(send_task, "web_send", 4096, s, 4, nullptr) != pdPASS) {
    httpd_req_async_handler_complete(copy);
    delete s;
    sending--;
    return fail(r, "500 Internal Server Error", "Could not start the download.");
  }
  return ESP_OK;
}

// ---- A whole folder, as one ZIP -----------------------------------------------------
//
// Stored, not compressed (films and archives do not shrink, and the chip has no
// time for it), and written straight to the phone as the files are read: each
// file's CRC goes after its bytes (a data descriptor), and the list of files at
// the end. Sizes come from the card first, so the answer has a Content-Length
// and the browser shows how far along it is. ZIP64 fields only where a size or
// a place in the archive passes 4 GB. Files aria2 is still writing are left out.

struct ZipEntry {
  std::string path;  // on the card
  std::string name;  // in the archive, '/' between folders
  uint64_t size, offset;
  uint32_t crc;
  uint16_t dos_time, dos_date;
  bool big() const { return size >= 0xFFFFFFFFull; }
  bool far() const { return offset >= 0xFFFFFFFFull; }
};
static constexpr size_t ZIP_MAX_FILES = 3000;

static void le16(std::string &o, uint16_t v) { o.append((const char *)&v, 2); }
static void le32(std::string &o, uint32_t v) { o.append((const char *)&v, 4); }
static void le64(std::string &o, uint64_t v) { o.append((const char *)&v, 8); }

static void zip_local(std::string &o, const ZipEntry &e) {
  le32(o, 0x04034b50);
  le16(o, e.big() ? 45 : 20);
  le16(o, 0x0808);  // sizes and CRC follow the data; names are UTF-8
  le16(o, 0);       // stored
  le16(o, e.dos_time);
  le16(o, e.dos_date);
  le32(o, 0);
  le32(o, e.big() ? 0xFFFFFFFF : 0);
  le32(o, e.big() ? 0xFFFFFFFF : 0);
  le16(o, e.name.size());
  le16(o, e.big() ? 20 : 0);
  o += e.name;
  if (e.big()) {
    le16(o, 1);
    le16(o, 16);
    le64(o, 0);
    le64(o, 0);
  }
}
static void zip_descriptor(std::string &o, const ZipEntry &e) {
  le32(o, 0x08074b50);
  le32(o, e.crc);
  if (e.big()) {
    le64(o, e.size);
    le64(o, e.size);
  } else {
    le32(o, e.size);
    le32(o, e.size);
  }
}
static void zip_central(std::string &o, const ZipEntry &e) {
  const int extra = (e.big() ? 16 : 0) + (e.far() ? 8 : 0);
  le32(o, 0x02014b50);
  le16(o, 0x0300 | 45);  // made on Unix
  le16(o, extra ? 45 : 20);
  le16(o, 0x0808);
  le16(o, 0);
  le16(o, e.dos_time);
  le16(o, e.dos_date);
  le32(o, e.crc);
  le32(o, e.big() ? 0xFFFFFFFF : e.size);
  le32(o, e.big() ? 0xFFFFFFFF : e.size);
  le16(o, e.name.size());
  le16(o, extra ? extra + 4 : 0);
  le16(o, 0);
  le16(o, 0);
  le16(o, 0);
  le32(o, 0100644u << 16);
  le32(o, e.far() ? 0xFFFFFFFF : e.offset);
  o += e.name;
  if (extra) {
    le16(o, 1);
    le16(o, extra);
    if (e.big()) {
      le64(o, e.size);
      le64(o, e.size);
    }
    if (e.far()) le64(o, e.offset);
  }
}
static void zip_end(std::string &o, size_t count, uint64_t dir_at, uint64_t dir_size) {
  const bool z64 = count >= 0xFFFF || dir_at >= 0xFFFFFFFFull || dir_size >= 0xFFFFFFFFull;
  if (z64) {
    le32(o, 0x06064b50);
    le64(o, 44);
    le16(o, 45);
    le16(o, 45);
    le32(o, 0);
    le32(o, 0);
    le64(o, count);
    le64(o, count);
    le64(o, dir_size);
    le64(o, dir_at);
    le32(o, 0x07064b50);
    le32(o, 0);
    le64(o, dir_at + dir_size);
    le32(o, 1);
  }
  le32(o, 0x06054b50);
  le16(o, 0);
  le16(o, 0);
  le16(o, z64 ? 0xFFFF : count);
  le16(o, z64 ? 0xFFFF : count);
  le32(o, z64 ? 0xFFFFFFFF : dir_size);
  le32(o, z64 ? 0xFFFFFFFF : dir_at);
  le16(o, 0);
}

// Every finished file under dir, folders first walked in name order. False when there are too many.
static bool zip_walk(const std::string &dir, const std::string &prefix, std::vector<ZipEntry> &out, int depth = 0) {
  DIR *d = opendir(dir.c_str());
  if (!d) return true;
  std::vector<std::string> names, control;
  while (dirent *e = readdir(d)) {
    const std::string n = e->d_name;
    if (n.empty() || n[0] == '.') continue;
    if (ends_with(n, ".aria2")) control.push_back(n.substr(0, n.size() - 6));
    else names.push_back(n);
  }
  closedir(d);
  std::sort(names.begin(), names.end(), [](const std::string &a, const std::string &b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
  for (const std::string &n : names) {
    if (std::find(control.begin(), control.end(), n) != control.end()) continue;  // still downloading
    const std::string p = dir + "/" + n;
    struct stat st;
    if (stat(p.c_str(), &st) != 0) continue;
    if (S_ISDIR(st.st_mode)) {
      if (depth < 12 && !zip_walk(p, prefix + n + "/", out, depth + 1)) return false;
      continue;
    }
    if (out.size() >= ZIP_MAX_FILES) return false;
    const int64_t big = a2big_size(p.c_str());
    ZipEntry e;
    e.path = p;
    e.name = prefix + n;
    e.size = big >= 0 ? (uint64_t)big : (uint64_t)(unsigned long)st.st_size;
    e.offset = 0;
    e.crc = 0;
    struct tm t;
    const time_t mt = st.st_mtime;
    localtime_r(&mt, &t);
    const int year = t.tm_year + 1900 < 1980 ? 1980 : t.tm_year + 1900;
    e.dos_time = (t.tm_hour << 11) | (t.tm_min << 5) | (t.tm_sec / 2);
    e.dos_date = ((year - 1980) << 9) | ((t.tm_mon + 1) << 5) | t.tm_mday;
    out.push_back(e);
  }
  return true;
}

struct ZipJob {
  httpd_req_t *req;
  std::string dir, name;
};

static void zip_task(void *arg) {
  ZipJob *j = (ZipJob *)arg;
  std::vector<ZipEntry> files;
  const bool fits = zip_walk(j->dir, j->name + "/", files);
  // Where each file starts, and how long the whole archive is.
  uint64_t at = 0, dir_size = 0;
  std::string h;
  for (ZipEntry &e : files) {
    e.offset = at;
    at += 30 + e.name.size() + (e.big() ? 20 : 0) + e.size + (e.big() ? 24 : 16);
  }
  for (const ZipEntry &e : files) {
    h.clear();
    zip_central(h, e);
    dir_size += h.size();
  }
  h.clear();
  zip_end(h, files.size(), at, dir_size);
  const uint64_t total = at + dir_size + h.size();

  char *buf = (char *)heap_caps_malloc(SEND_CHUNK, MALLOC_CAP_SPIRAM);
  bool sent;
  if (!fits || files.empty() || !buf) {
    const char *why = !fits ? "{\"error\":\"Too many files in that folder for one download.\"}"
                            : "{\"error\":\"Nothing in that folder has finished downloading.\"}";
    char line[160];
    snprintf(line, sizeof line, "HTTP/1.1 %s\r\nContent-Type: application/json\r\nContent-Length: %u\r\n\r\n",
             !fits ? "413 Payload Too Large" : "404 Not Found", (unsigned)strlen(why));
    h = line;
    h += why;
    sent = send_all(j->req, h.data(), h.size());
    files.clear();
  } else {
    char line[96];
    h = "HTTP/1.1 200 OK\r\n";
    snprintf(line, sizeof line, "Content-Length: %llu\r\n", (unsigned long long)total);
    h += line;
    h += "Content-Type: application/zip\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n";
    disposition(h, j->name + ".zip");
    h += "\r\n";
    sent = send_all(j->req, h.data(), h.size());
  }
  bool whole = sent;
  for (ZipEntry &e : files) {
    if (!whole) break;
    h.clear();
    zip_local(h, e);
    whole = send_all(j->req, h.data(), h.size());
    const int f = whole ? a2big_open(e.path.c_str(), O_RDONLY, 0) : -1;
    uint64_t left = e.size;
    uint32_t crc = 0;
    while (whole && f >= 0 && left > 0) {
      const size_t want = left < SEND_CHUNK ? (size_t)left : SEND_CHUNK;
      const ssize_t got = a2big_read(f, buf, want);
      if (got <= 0) break;
      crc = esp_rom_crc32_le(crc, (const uint8_t *)buf, got);
      whole = send_all(j->req, buf, got);
      left -= got;
    }
    if (f >= 0) a2big_close(f);
    if (left > 0) whole = false;  // it changed under us, or could not be read: the lengths no longer hold
    e.crc = crc;
    if (whole) {
      h.clear();
      zip_descriptor(h, e);
      whole = send_all(j->req, h.data(), h.size());
    }
  }
  if (whole && !files.empty()) {
    h.clear();
    for (const ZipEntry &e : files) {
      zip_central(h, e);
      if (h.size() > 8192) {
        whole = whole && send_all(j->req, h.data(), h.size());
        h.clear();
      }
    }
    zip_end(h, files.size(), at, dir_size);
    whole = whole && send_all(j->req, h.data(), h.size());
  }
  heap_caps_free(buf);
  if (!whole) httpd_sess_trigger_close(server, httpd_req_to_sockfd(j->req));
  httpd_req_async_handler_complete(j->req);
  Serial.printf("[web] zip %s: %u files, %llu bytes%s\n", j->name.c_str(), (unsigned)files.size(),
                (unsigned long long)total, whole ? "" : " (cut short)");
  delete j;
  sending--;
  vTaskDelete(nullptr);
}

static esp_err_t api_zip(httpd_req_t *r, const std::string &query) {
  if (!engine::sd_ok()) return fail(r, "503 Service Unavailable", "The board has no SD card.");
  std::string rel;
  field(query, "path", rel);
  const std::string dir = card_path(rel);
  struct stat st;
  if (dir.empty() || (dir != "/sd" && (stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode))))
    return fail(r, "404 Not Found", "That folder is not on the card.");
  if (++sending > MAX_SENDING) {
    sending--;
    return fail(r, "503 Service Unavailable", "Two downloads are running already. Try again when one is done.");
  }
  httpd_req_t *copy = nullptr;
  if (httpd_req_async_handler_begin(r, &copy) != ESP_OK) {
    sending--;
    return fail(r, "500 Internal Server Error", "Could not start the download.");
  }
  ZipJob *j = new ZipJob{copy, dir, dir == "/sd" ? "SD card" : dir.substr(dir.rfind('/') + 1)};
  if (xTaskCreate(zip_task, "web_zip", 8192, j, 4, nullptr) != pdPASS) {
    httpd_req_async_handler_complete(copy);
    delete j;
    sending--;
    return fail(r, "500 Internal Server Error", "Could not start the download.");
  }
  return ESP_OK;
}

static esp_err_t api_act(httpd_req_t *r, const std::string &form) {
  std::string gid, what;
  if (!field(form, "gid", gid) || !field(form, "do", what)) return fail(r, "400 Bad Request", "Missing fields.");
  if (what == "pause") engine::pause(gid);
  else if (what == "resume") engine::resume(gid);
  else if (what == "retry") engine::retry(gid);
  else if (what == "stop") engine::stop_seeding(gid);
  else if (what == "seed") engine::seed(gid);
  else if (what == "noseed") engine::seed_when_done(gid, false);
  else if (what == "seedafter") engine::seed_when_done(gid, true);
  else if (what == "skip") engine::skip_picking(gid);
  else if (what == "remove") engine::remove(gid, false);
  else if (what == "delete") engine::remove(gid, true);
  else return fail(r, "400 Bad Request", "Unknown action.");
  return send_json(r, "{}");
}

static esp_err_t api_select(httpd_req_t *r, const std::string &form) {
  std::string gid, list;
  if (!field(form, "gid", gid) || !field(form, "files", list)) return fail(r, "400 Bad Request", "Missing fields.");
  std::vector<int> picked;
  for (const char *p = list.c_str(); *p;) {
    char *end;
    const long n = strtol(p, &end, 10);
    if (end == p) break;
    if (n > 0) picked.push_back((int)n);
    p = *end == ',' ? end + 1 : end;
  }
  if (picked.empty()) return fail(r, "400 Bad Request", "Pick at least one file.");
  engine::select(gid, picked, field_int(form, "start", 0) != 0);
  return send_json(r, "{}");
}

static esp_err_t api_magnet(httpd_req_t *r, const std::string &form) {
  std::string m;
  field(form, "uri", m);
  while (!m.empty() && isspace((unsigned char)m.back())) m.pop_back();
  while (!m.empty() && isspace((unsigned char)m.front())) m.erase(m.begin());
  if (m.rfind("magnet:?", 0) != 0) return fail(r, "400 Bad Request", "That is not a magnet link.");
  if (!engine::sd_ok()) return fail(r, "503 Service Unavailable", "The board has no SD card.");
  engine::add_magnet(m, true, true);
  return send_json(r, "{}");
}

static std::string safe_name(const std::string &n) {
  std::string out;
  for (char c : n) {
    if (c == '/' || c == '\\') {
      out.clear();
      continue;
    }
    out += (isalnum((unsigned char)c) || strchr(" ._-()[]", c)) ? c : '_';
  }
  if (out.empty() || out[0] == '.') out = "upload" + out;
  if (out.size() < 8 || out.compare(out.size() - 8, 8, ".torrent")) out += ".torrent";
  return out;
}

static esp_err_t api_upload(httpd_req_t *r, const std::string &query) {
  if (!engine::sd_ok()) return fail(r, "503 Service Unavailable", "The board has no SD card.");
  std::string name = "upload.torrent";
  field(query, "name", name);
  std::string body;
  if (!read_body(r, body, MAX_TORRENT)) return body_fail(r, MAX_TORRENT, "That file is over 4 MB.");
  if (body.empty() || body[0] != 'd') return fail(r, "400 Bad Request", "That is not a .torrent file.");
  const std::string path = std::string(engine::torrent_dir()) + "/" + safe_name(name);
  FILE *f = fopen(path.c_str(), "wb");
  if (!f) return fail(r, "500 Internal Server Error", "Could not save it on the card.");
  const bool ok = fwrite(body.data(), 1, body.size(), f) == body.size();
  fclose(f);
  if (!ok) return fail(r, "500 Internal Server Error", "Could not save it on the card.");
  engine::add_torrent(path, true);
  return send_json(r, "{}");
}

static esp_err_t api_settings(httpd_req_t *r, const std::string &form) {
  settings::Values v;
  {
    std::lock_guard<std::mutex> g(lock);
    v = settings_waiting ? settings_new : settings::v;
  }
  auto pick = [&](const char *key, uint8_t &dst, int most = 3) {
    const int n = field_int(form, key, -1);
    if (n >= 0 && n <= most) dst = n;
  };
  pick("down", v.down);
  pick("up", v.up);
  pick("seed", v.seed, settings::SEEDS - 1);
  pick("running", v.running);
  pick("sleep", v.sleep);
  const int bright = field_int(form, "brightness", -1);
  if (bright >= 5 && bright <= 100) v.brightness = bright / 5 * 5;
  const int night = field_int(form, "night", -1);
  if (night >= 0) v.night = night != 0;
  {
    std::lock_guard<std::mutex> g(lock);
    settings_new = v;
    settings_waiting = true;
  }
  return send_json(r, "{}");
}

// Every download at once (bulk.h): do=pause or do=resume.
static esp_err_t api_all(httpd_req_t *r, const std::string &form) {
  std::string what;
  field(form, "do", what);
  engine::Snapshot s;
  engine::snapshot(s);
  if (what == "pause") bulk::pause_all(s);
  else if (what == "resume") bulk::resume_all(s);
  else return fail(r, "400 Bad Request", "Pause or resume?");
  return send_json(r, "{}");
}

// The watch folder and RSS feeds (autoadd.h): GET reads them, POST changes the
// fields it has. "feeds" is one feed a line, "url<TAB>include<TAB>exclude".
static esp_err_t api_autoadd(httpd_req_t *r, const std::string &form, bool post) {
  if (post) {
    autoadd::Config c = autoadd::config();
    std::string v, err;
    if (field(form, "watch", v)) c.watch = v == "1";
    if (field(form, "dir", v)) c.dir = v;
    if (field(form, "rss", v)) c.rss = v == "1";
    const int every = field_int(form, "every", -1);
    if (every >= 0) c.every = every;
    if (field(form, "feeds", v) && !autoadd::parse_feeds(v, c.feeds, err)) return fail(r, "400 Bad Request", err.c_str());
    if (!autoadd::set(c, err)) return fail(r, "400 Bad Request", err.c_str());
    if (field_int(form, "now", 0)) autoadd::check_now();
  }
  std::string o;
  autoadd::json(o);
  return send_json(r, o);
}

// Lockdown (ui.h). Anyone signed in can turn it on; turning it off takes the
// password again, typed now: a phone left signed in is not enough.
static esp_err_t api_lock(httpd_req_t *r, const std::string &form) {
  const int on = field_int(form, "on", -1);
  if (on != 0 && on != 1) return fail(r, "400 Bad Request", "Lock or unlock?");
  if (!on) {
    std::string pw;
    field(form, "password", pw);
    switch (auth::check(pw)) {
      case auth::Result::Ok: break;
      case auth::Result::Locked: return fail(r, "429 Too Many Requests", "Too many wrong passwords. Try again later.");
      default: return fail(r, "403 Forbidden", "The password is wrong.");
    }
  }
  settings::set_lockdown(on);  // at once: the next /api/state says so, and a restart keeps it
  lock_wanted = on;
  return send_json(r, "{}");
}

static esp_err_t api_password(httpd_req_t *r, const std::string &form, const std::string &sid) {
  std::string now, next;
  field(form, "current", now);
  field(form, "new", next);
  uint32_t wait = 0;
  switch (auth::check(now, &wait)) {
    case auth::Result::Ok: break;
    case auth::Result::Locked: return fail(r, "429 Too Many Requests", "Too many wrong passwords. Try again later.");
    default: return fail(r, "403 Forbidden", "The current password is wrong.");
  }
  if (next.size() < 6 || next.size() > 64) return fail(r, "400 Bad Request", "Use 6 to 64 characters.");
  auth::set_password(next, sid);
  return send_json(r, "{}");
}

static esp_err_t api_login(httpd_req_t *r, const std::string &form) {
  std::string pw, key;
  bool ok = false;
  if (field(form, "key", key)) {
    ok = auth::use_key(key);
    if (!ok) return fail(r, "403 Forbidden", "That sign-in code has been used or is too old. Scan the board again.");
  } else {
    field(form, "password", pw);
    uint32_t wait = 0;
    switch (auth::check(pw, &wait)) {
      case auth::Result::Ok: ok = true; break;
      case auth::Result::Locked: {
        char m[96];
        snprintf(m, sizeof m, "Too many wrong passwords. Try again in %lu s.", (unsigned long)wait);
        return fail(r, "429 Too Many Requests", m);
      }
      default: return fail(r, "403 Forbidden", "That password is wrong.");
    }
  }
  set_cookie(r, auth::new_session());
  return send_json(r, "{}");
}

// Tailscale (tailnet.h). Turning it off takes nothing more; turning it on,
// a new auth key or name, or forgetting the node take the password again:
// they decide whose tailnet can reach the board.
static esp_err_t api_tailnet(httpd_req_t *r, const std::string &form) {
  const int on = field_int(form, "on", -1);
  std::string key, name, pw;
  const bool has_key = field(form, "key", key), has_name = field(form, "name", name);
  const bool forget = field_int(form, "forget", 0) == 1;
  if (on == 1 || has_key || has_name || forget) {
    field(form, "password", pw);
    switch (auth::check(pw)) {
      case auth::Result::Ok: break;
      case auth::Result::Locked: return fail(r, "429 Too Many Requests", "Too many wrong passwords. Try again later.");
      default: return fail(r, "403 Forbidden", "The password is wrong.");
    }
  }
  if (has_key && !key.empty() && (key.size() > 200 || key.rfind("tskey-", 0) != 0))
    return fail(r, "400 Bad Request", "That isn't a Tailscale auth key (tskey-...).");
  if (has_name && (name.empty() || name.size() > 40 || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != std::string::npos))
    return fail(r, "400 Bad Request", "Use lowercase letters, digits and '-' for the name.");
  tailnet::configure(on, has_key ? &key : nullptr, has_name ? &name : nullptr, forget);
  std::string o;
  tailnet::status_json(o);
  return send_json(r, o);
}

// ---- The Wi-Fi setup page, on the hotspot ---------------------------------------
// Only this answers there: the hotspot's password is on the screen, and the
// page there is for picking a network, nothing else. Any other address gets the
// page too, which is what makes phones open it by themselves.

static esp_err_t on_setup(httpd_req_t *r) {
  const char *q = strchr(r->uri, '?');
  const std::string path(r->uri, q ? q - r->uri : strlen(r->uri));
  std::string o;
  if (path == "/scan" && r->method == HTTP_GET) {
    if (!net::scan_json(o)) o = "{\"busy\":true}";
    return send_json(r, o);
  }
  if (path == "/status" && r->method == HTTP_GET) {
    net::status_json(o);
    return send_json(r, o);
  }
  if (path == "/connect" && r->method == HTTP_POST) {
    std::string form, ssid, pass;
    if (!read_body(r, form, 512)) return body_fail(r, 512, "Too long.");
    field(form, "ssid", ssid);
    field(form, "pass", pass);
    if (ssid.empty() || ssid.size() > 32 || (!pass.empty() && (pass.size() < 8 || pass.size() > 63)))
      return fail(r, "400 Bad Request", "That network name or password can't be right.");
    net::pick(ssid, pass);
    return send_json(r, "{}");
  }
  if (r->method != HTTP_GET) return fail(r, "404 Not Found", "No such thing.");
  httpd_resp_set_type(r, "text/html; charset=utf-8");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_send(r, SETUP_PAGE, sizeof SETUP_PAGE - 1);
}

static bool hotspot(httpd_req_t *r) { return net::on_hotspot(httpd_req_to_sockfd(r)); }

static esp_err_t on_api(httpd_req_t *r) {
  if (hotspot(r)) return on_setup(r);
  const char *u = r->uri;
  const char *q = strchr(u, '?');
  const std::string path(u, q ? q - u : strlen(u)), query = q ? q + 1 : "";
  const bool post = r->method == HTTP_POST;

  char hdr[8] = "";
  if (post && (httpd_req_get_hdr_value_str(r, "X-ESPT", hdr, sizeof hdr) != ESP_OK || strcmp(hdr, "1") != 0))
    return fail(r, "403 Forbidden", "Missing X-ESPT header.");

  std::string form;
  if (post && path != "/api/upload" && !read_body(r, form, 16384))
    return body_fail(r, 16384, "Too long.");

  if (path == "/api/login" && post) return api_login(r, form);

  const std::string sid = cookie(r);
  if (!auth::session_ok(sid)) return fail(r, "401 Unauthorized", "Sign in first.");

  if (path == "/api/state" && !post) return api_state(r);
  if (path == "/api/files" && !post) return api_files(r, query);
  if (path == "/api/browse" && !post) return api_browse(r, query);
  if (path == "/api/dl" && !post) return api_download(r, query);
  if (path == "/api/zip" && !post) return api_zip(r, query);
  if (path == "/api/tailnet" && !post) {
    std::string o;
    tailnet::status_json(o);
    return send_json(r, o);
  }
  if (path == "/api/autoadd") return api_autoadd(r, form, post);
  if (!post) return fail(r, "404 Not Found", "No such thing.");
  if (path == "/api/act") return api_act(r, form);
  if (path == "/api/select") return api_select(r, form);
  if (path == "/api/magnet") return api_magnet(r, form);
  if (path == "/api/upload") return api_upload(r, query);
  if (path == "/api/settings") return api_settings(r, form);
  if (path == "/api/all") return api_all(r, form);
  if (path == "/api/password") return api_password(r, form, sid);
  if (path == "/api/lock") return api_lock(r, form);
  if (path == "/api/tailnet") return api_tailnet(r, form);
  if (path == "/api/logout") {
    auth::end_session(sid);
    set_cookie(r, "");
    return send_json(r, "{}");
  }
  return fail(r, "404 Not Found", "No such thing.");
}

static esp_err_t on_page(httpd_req_t *r) {
  if (hotspot(r)) return on_setup(r);
  httpd_resp_set_type(r, "text/html; charset=utf-8");
  httpd_resp_set_hdr(r, "Cache-Control", "no-cache");
  httpd_resp_set_hdr(r, "X-Frame-Options", "DENY");
  // embed_txtfiles adds a 0 at the end, which is not part of the page.
  return httpd_resp_send(r, page_start, page_end - page_start - 1);
}

static esp_err_t on_other(httpd_req_t *r) {
  if (hotspot(r)) return on_setup(r);
  httpd_resp_set_status(r, "404 Not Found");
  return httpd_resp_send(r, nullptr, 0);
}

static void start_server() {
  if (server) return;
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.stack_size = 10240;
  cfg.lru_purge_enable = true;
  cfg.uri_match_fn = httpd_uri_match_wildcard;
  if (httpd_start(&server, &cfg) != ESP_OK) {
    server = nullptr;
    return;
  }
  static const httpd_uri_t uris[] = {
      {"/", HTTP_GET, on_page, nullptr},
      {"/api/*", HTTP_GET, on_api, nullptr},
      {"/api/*", HTTP_POST, on_api, nullptr},
      {"/*", HTTP_GET, on_other, nullptr},
      {"/*", HTTP_POST, on_other, nullptr},
  };
  for (const auto &u : uris) httpd_register_uri_handler(server, &u);
  MDNS.begin(TORRENT_HOST);
  MDNS.addService("http", "tcp", 80);
  Serial.println("[web] server up");
}

void begin() {
  auth::begin();
  sntp_set_time_sync_notification_cb([](timeval *) { ntp_synced = true; });
  net::begin();
  configTzTime(getenv("TZ") ? getenv("TZ") : "WET0WEST,M3.5.0/1,M10.5.0", "pool.ntp.org", "time.google.com");
}

static bool was_up = false;

void tick() {
  net::tick();
  const bool up = connected();
  if ((up || net::setup() != net::Setup::Off) && !server) start_server();
  if (up && !was_up && server) Serial.printf("[web] http://%s/ and http://" TORRENT_HOST ".local/\n", WiFi.localIP().toString().c_str());
  was_up = up;
  if (ntp_synced) {
    ntp_synced = false;
    rtc::save();
    rtc::print_now("NTP");
  }
  const int want = lock_wanted.exchange(-1);
  if (want >= 0) tui::lockdown(want);
  bool apply = false;
  settings::Values v;
  {
    std::lock_guard<std::mutex> g(lock);
    if (settings_waiting) {
      settings_waiting = false;
      v = settings_new;
      apply = true;
    }
  }
  if (apply) {
    settings::v = v;
    settings::changed();
    using tui::Screen;
    const Screen s = tui::current();
    if (s == Screen::Settings || s == Screen::Torrents || s == Screen::Limits || s == Screen::Seeding ||
        s == Screen::Running || s == Screen::Display)
      tui::rebuild();
  }
}

bool connected() { return net::connected(); }
const char *ssid() { return net::ssid(); }

void url(char *buf, size_t n) {
  if (connected())
    snprintf(buf, n, "http://%s/", WiFi.localIP().toString().c_str());
  else if (n)
    buf[0] = 0;
}

void sign_in_url(char *buf, size_t n) {
  const std::string key = auth::new_key();  // none in lockdown: the plain address
  if (connected())
    snprintf(buf, n, key.empty() ? "http://%s/" : "http://%s/#k=%s", WiFi.localIP().toString().c_str(), key.c_str());
  else if (n)
    buf[0] = 0;
}

}  // namespace web
