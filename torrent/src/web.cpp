#include "web.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <dirent.h>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <esp_sntp.h>

#include <fcntl.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "../../spikes/aria2-esp32/lib/aria2/port/big_file.h"
#include "auth.h"
#include "engine.h"
#include "hal/rtc.h"
#include "net.h"
#include "settings.h"
#include "setup_page.h"
#include "ui/ui.h"

// ESP-IDF's HTTP server, not Arduino's WebServer: aria2's source folder has its
// own base64.h, which WebServer would include in place of Arduino's. The server
// runs in its own task. The engine's calls are safe from it; settings and the
// screens are not, so a settings change waits for tick() on the loop task.

extern const char page_start[] asm("_binary_web_index_html_start");
extern const char page_end[] asm("_binary_web_index_html_end");

namespace web {

static httpd_handle_t server = nullptr;
static volatile bool ntp_synced = false;
static constexpr size_t MAX_TORRENT = 4 * 1024 * 1024;

static std::mutex lock;
static bool settings_waiting = false;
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

static bool read_body(httpd_req_t *r, std::string &out, size_t max) {
  if (r->content_len > max) return false;
  out.resize(r->content_len);
  size_t got = 0;
  while (got < r->content_len) {
    const int n = httpd_req_recv(r, &out[got], r->content_len - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
    if (n <= 0) return false;
    got += n;
  }
  return true;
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
             t.files, t.picked, t.error, (unsigned long)t.finished, t.seed_ratio, t.choosing ? "true" : "false",
             t.checking ? "true" : "false", t.no_seed ? "true" : "false");
    o += b;
  }
  const settings::Values &v = settings::v;
  snprintf(b, sizeof b, "],\"settings\":{\"down\":%d,\"up\":%d,\"night\":%s,\"seed\":%d,\"running\":%d}}", v.down, v.up,
           v.night ? "true" : "false", v.seed, v.running);
  o += b;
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

static bool send_all(httpd_req_t *r, const char *p, size_t n) {
  while (n) {
    const int k = httpd_send(r, p, n);
    if (k == HTTPD_SOCK_ERR_TIMEOUT) continue;
    if (k <= 0) return false;
    p += k, n -= k;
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
  if (!read_body(r, body, MAX_TORRENT)) return fail(r, "413 Payload Too Large", "That file is over 4 MB.");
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
  auto pick = [&](const char *key, uint8_t &dst) {
    const int n = field_int(form, key, -1);
    if (n >= 0 && n <= 3) dst = n;
  };
  pick("down", v.down);
  pick("up", v.up);
  pick("seed", v.seed);
  pick("running", v.running);
  const int night = field_int(form, "night", -1);
  if (night >= 0) v.night = night != 0;
  {
    std::lock_guard<std::mutex> g(lock);
    settings_new = v;
    settings_waiting = true;
  }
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
    if (!read_body(r, form, 512)) return fail(r, "413 Payload Too Large", "Too long.");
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
    return fail(r, "413 Payload Too Large", "Too long.");

  if (path == "/api/login" && post) return api_login(r, form);

  const std::string sid = cookie(r);
  if (!auth::session_ok(sid)) return fail(r, "401 Unauthorized", "Sign in first.");

  if (path == "/api/state" && !post) return api_state(r);
  if (path == "/api/files" && !post) return api_files(r, query);
  if (path == "/api/browse" && !post) return api_browse(r, query);
  if (path == "/api/dl" && !post) return api_download(r, query);
  if (!post) return fail(r, "404 Not Found", "No such thing.");
  if (path == "/api/act") return api_act(r, form);
  if (path == "/api/select") return api_select(r, form);
  if (path == "/api/magnet") return api_magnet(r, form);
  if (path == "/api/upload") return api_upload(r, query);
  if (path == "/api/settings") return api_settings(r, form);
  if (path == "/api/password") return api_password(r, form, sid);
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
  MDNS.begin("esptorrent");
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
  if (up && !was_up && server) Serial.printf("[web] http://%s/ and http://esptorrent.local/\n", WiFi.localIP().toString().c_str());
  was_up = up;
  if (ntp_synced) {
    ntp_synced = false;
    rtc::save();
    rtc::print_now("NTP");
  }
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
    // Only what the page sets; the screen's own (brightness, standby) stay.
    settings::v.down = v.down;
    settings::v.up = v.up;
    settings::v.night = v.night;
    settings::v.seed = v.seed;
    settings::v.running = v.running;
    settings::changed();
    using tui::Screen;
    const Screen s = tui::current();
    if (s == Screen::Settings || s == Screen::Limits || s == Screen::Seeding || s == Screen::Running) tui::rebuild();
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
  if (connected())
    snprintf(buf, n, "http://%s/#k=%s", WiFi.localIP().toString().c_str(), auth::new_key().c_str());
  else if (n)
    buf[0] = 0;
}

}  // namespace web
