#include "dav.h"

#include <Arduino.h>
#include <Preferences.h>
#include <dirent.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <fcntl.h>
#include <lwip/sockets.h>
#include <mbedtls/base64.h>
#include <mbedtls/sha256.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "port/big_file.h"  // aria2-embedded's aria2: 64-bit offsets on the card
#include "auth.h"
#include "engine.h"
#include "net.h"

// esp_http_server's own reader: what it has buffered first, then the socket.
// Not in its public header, but exported; for request bodies it cannot frame
// itself (chunked), where httpd_req_recv() sees no body at all.
extern "C" int httpd_recv(httpd_req_t *r, char *buf, size_t buf_len);

namespace dav {

static Preferences prefs;
static std::atomic<uint8_t> current{(uint8_t)Mode::ReadOnly};

static constexpr size_t CHUNK = 16 * 1024;  // file buffers, in PSRAM
static constexpr int MAX_SENDING = 2;       // GETs in tasks of their own; more are served in line
static constexpr long long ASYNC_OVER = 256 * 1024;
static std::atomic<int> sending{0};

static const char *const PRIVATE[] = {".esptorrent", ".aria2e", "System Volume Information"};

// ---- The setting ------------------------------------------------------------------

void begin() {
  prefs.begin("dav", false);
  const uint8_t m = prefs.getUChar("mode", (uint8_t)Mode::ReadOnly);
  current = m <= 2 ? m : (uint8_t)Mode::ReadOnly;
}

Mode mode() { return (Mode)current.load(); }

void set_mode(Mode m) {
  static std::mutex lock;
  std::lock_guard<std::mutex> g(lock);
  current = (uint8_t)m;
  prefs.putUChar("mode", (uint8_t)m);
  Serial.printf("[dav] sharing %s\n", m == Mode::Off ? "off" : m == Mode::ReadOnly ? "read-only" : "read and write");
}

// ---- Chunked request bodies -----------------------------------------------------
//
// esp_http_server cannot read a chunked body (macOS Finder sends every PUT that
// way): it parses the chunk framing as if it were the next request. So every
// byte the server reads goes through recv_hook first, which follows HTTP's
// framing on its own. In a request's headers it renames "Transfer-Encoding" to
// "Transfer-Encodinx", so the server takes the request as one with no body and
// leaves the body to us; Body below then reads and unchunks it.

struct Framing {
  enum Phase : uint8_t { Head, Fixed, Size, SizeEnd, Data, DataEnd, Trailer } phase = Head;
  uint16_t col = 0;     // characters on this line so far
  uint16_t lines = 0;   // lines of this request so far
  char name[16];        // the line's start, lowercased
  bool te = false, cl = false, chunked = false;
  uint8_t chunked_at = 0;  // matching "chunked" in a Transfer-Encoding value
  uint64_t length = 0, left = 0;

  void next_request() {
    phase = Head;
    col = lines = 0;
    te = cl = chunked = false;
    chunked_at = 0;
    length = 0;
  }

  void feed(char *p, size_t n) {
    for (size_t i = 0; i < n; i++) {
      char &c = p[i];
      switch (phase) {
        case Head:
          if (c == '\r') break;
          if (c == '\n') {
            if (col == 0 && lines > 0) {  // the blank line: the body, if any, starts
              if (chunked) phase = Size, left = 0;
              else if (length > 0) phase = Fixed, left = length;
              else next_request();
              if (phase != Head) col = 0;
              break;
            }
            if (col) lines++;
            col = 0;
            te = cl = false;
            break;
          }
          if (col < sizeof name) name[col] = tolower((unsigned char)c);
          if (lines > 0) {
            if (col == 16 && (c == 'g' || c == 'G') && memcmp(name, "transfer-encodin", 16) == 0) {
              c = 'x';
              te = true;
              chunked_at = 0;
            } else if (col == 14 && c == ':' && memcmp(name, "content-length", 14) == 0) {
              cl = true;
              length = 0;
            } else if (cl && c >= '0' && c <= '9') {
              length = length * 10 + (c - '0');
            } else if (te && col > 17) {
              static const char word[] = "chunked";
              chunked_at = tolower((unsigned char)c) == word[chunked_at] ? chunked_at + 1 : (tolower((unsigned char)c) == 'c');
              if (chunked_at == 7) chunked = true, chunked_at = 0;
            }
          }
          if (col < 0xFFFF) col++;
          break;
        case Fixed: {
          const size_t k = (uint64_t)(n - i) < left ? n - i : (size_t)left;
          left -= k;
          i += k - 1;
          if (!left) next_request();
          break;
        }
        case Size:
          if (isxdigit((unsigned char)c)) {
            left = left * 16 + (isdigit((unsigned char)c) ? c - '0' : (tolower((unsigned char)c) - 'a' + 10));
            break;
          }
          phase = SizeEnd;
          // fall through
        case SizeEnd:
          if (c == '\n') {
            phase = left ? Data : Trailer;
            col = 0;
          }
          break;
        case Data: {
          const size_t k = (uint64_t)(n - i) < left ? n - i : (size_t)left;
          left -= k;
          i += k - 1;
          if (!left) phase = DataEnd;
          break;
        }
        case DataEnd:
          if (c == '\n') phase = Size, left = 0;
          break;
        case Trailer:
          if (c == '\r') break;
          if (c == '\n') {
            if (col == 0) next_request();
            col = 0;
          } else {
            col = 1;
          }
          break;
      }
    }
  }
};

static Framing framing[CONFIG_LWIP_MAX_SOCKETS];

static Framing *framing_of(int fd) {
  const int i = fd - LWIP_SOCKET_OFFSET;
  return i >= 0 && i < CONFIG_LWIP_MAX_SOCKETS ? &framing[i] : nullptr;
}

static int recv_hook(httpd_handle_t hd, int fd, char *buf, size_t len, int flags) {
  (void)hd;
  const int n = recv(fd, buf, len, flags);
  if (n < 0) {
    if (errno == EAGAIN || errno == EINTR) return HTTPD_SOCK_ERR_TIMEOUT;
    if (errno == EBADF || errno == EINVAL || errno == EFAULT || errno == ENOTSOCK) return HTTPD_SOCK_ERR_INVALID;
    return HTTPD_SOCK_ERR_FAIL;
  }
  Framing *f = framing_of(fd);
  if (f && n > 0 && !(flags & MSG_PEEK)) f->feed(buf, n);
  return n;
}

esp_err_t on_open(httpd_handle_t hd, int fd) {
  if (Framing *f = framing_of(fd)) {
    f->next_request();
    httpd_sess_set_recv_override(hd, fd, recv_hook);
  }
  return ESP_OK;
}

// A request body, plain or chunked.
struct Body {
  httpd_req_t *r;
  bool chunked;
  bool done = false;
  uint64_t left;  // plain: what is left; chunked: of this chunk
  bool failed = false;

  explicit Body(httpd_req_t *req) : r(req) {
    chunked = httpd_req_get_hdr_value_len(r, "Transfer-Encodinx") > 0;
    left = chunked ? 0 : r->content_len;
    done = !chunked && !left;
  }

  int raw(char *p, size_t n) {
    for (int tries = 0; tries < 6; tries++) {  // 30 s with no data and it is given up
      const int k = chunked ? httpd_recv(r, p, n) : httpd_req_recv(r, p, n);
      if (k == HTTPD_SOCK_ERR_TIMEOUT) continue;
      if (k <= 0) break;
      return k;
    }
    failed = true;
    return -1;
  }

  bool line(char *out, size_t n) {  // a short line, without its CRLF
    size_t i = 0;
    for (;;) {
      char c;
      if (raw(&c, 1) != 1) return false;
      if (c == '\n') break;
      if (c != '\r' && i + 1 < n) out[i++] = c;
    }
    out[i] = 0;
    return true;
  }

  // Up to n bytes; 0 at the end, -1 on a failure.
  int read(char *p, size_t n) {
    if (done) return 0;
    if (chunked && !left) {
      char l[40];
      if (!line(l, sizeof l)) return -1;
      left = strtoull(l, nullptr, 16);
      if (!left) {  // the last chunk, then any trailer lines up to a blank one
        do {
          if (!line(l, sizeof l)) return -1;
        } while (l[0]);
        done = true;
        return 0;
      }
    }
    const size_t want = left < n ? (size_t)left : n;
    const int k = raw(p, want);
    if (k <= 0) return -1;
    left -= k;
    if (chunked && !left) {
      char l[4];
      if (!line(l, sizeof l)) return -1;
    } else if (!chunked && !left) {
      done = true;
    }
    return k;
  }

  void drain() {
    char b[64];
    while (read(b, sizeof b) > 0) {
    }
  }
};

// ---- Signing in --------------------------------------------------------------------
//
// Every request carries the password (HTTP Basic), and checking it takes ~40 ms
// (PBKDF2), so a few recent good ones are remembered, by their SHA-256, until the
// password changes. A wrong one sent again at once (clients retry) is not counted
// twice against the lockout.

struct Seen {
  uint8_t hash[32];
  uint32_t gen, at;
  bool good;
};
static std::mutex seen_lock;
static Seen seen[4];

enum class Who { Ok, No, Locked };

static Who signed_in(httpd_req_t *r, uint32_t *wait_s) {
  char h[200];
  if (httpd_req_get_hdr_value_str(r, "Authorization", h, sizeof h) != ESP_OK || strncasecmp(h, "Basic ", 6) != 0)
    return Who::No;
  const char *b64 = h + 6;
  while (*b64 == ' ') b64++;
  uint8_t hash[32];
  mbedtls_sha256((const unsigned char *)b64, strlen(b64), hash, 0);
  const uint32_t now = millis(), gen = auth::generation();
  {
    std::lock_guard<std::mutex> g(seen_lock);
    for (Seen &s : seen) {
      if (s.at && s.gen == gen && memcmp(s.hash, hash, 32) == 0) {
        if (s.good && now - s.at < 30 * 60 * 1000) {
          s.at = now | 1;
          return Who::Ok;
        }
        if (!s.good && now - s.at < 10 * 1000) return Who::No;
      }
    }
  }
  unsigned char plain[160];
  size_t n = 0;
  if (mbedtls_base64_decode(plain, sizeof plain - 1, &n, (const unsigned char *)b64, strlen(b64)) != 0) return Who::No;
  plain[n] = 0;
  const char *colon = strchr((const char *)plain, ':');
  if (!colon) return Who::No;
  const auth::Result res = auth::check(std::string(colon + 1), wait_s);
  if (res == auth::Result::Locked) return Who::Locked;
  const bool good = res == auth::Result::Ok;
  std::lock_guard<std::mutex> g(seen_lock);
  Seen *slot = &seen[0];
  for (Seen &s : seen)
    if (!s.at || (int32_t)(s.at - slot->at) < 0) slot = &s;  // a free one, or the oldest
  memcpy(slot->hash, hash, 32);
  slot->gen = gen;
  slot->at = now | 1;
  slot->good = good;
  return good ? Who::Ok : Who::No;
}

// ---- Paths --------------------------------------------------------------------------

static bool starts_with(const std::string &s, const std::string &p) { return s.compare(0, p.size(), p) == 0; }
static bool ends_with(const std::string &s, const char *e) {
  const size_t n = strlen(e);
  return s.size() >= n && s.compare(s.size() - n, n, e) == 0;
}

// "/dav/Films/a%20b.mkv" (or a full "http://host/dav/..." Destination) -> "/sd/Films/a b.mkv".
// "" when it is not under /dav, or not a name the card can have.
static std::string card_path(const char *uri, bool *slash = nullptr) {
  const char *p = uri;
  if (strncasecmp(p, "http://", 7) == 0 || strncasecmp(p, "https://", 8) == 0) {
    p = strchr(strstr(p, "//") + 2, '/');
    if (!p) return "";
  }
  if (strncmp(p, "/dav", 4) != 0 || (p[4] && p[4] != '/' && p[4] != '?')) return "";
  p += 4;
  std::string raw;
  for (; *p && *p != '?' && *p != '#'; p++) {
    if (*p == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) {
      const char h[3] = {p[1], p[2], 0};
      raw += (char)strtol(h, nullptr, 16);
      p += 2;
    } else {
      raw += *p;
    }
  }
  if (slash) *slash = !raw.empty() && raw.back() == '/';
  std::string out = "/sd";
  size_t i = 0;
  while (i < raw.size()) {
    size_t j = raw.find('/', i);
    if (j == std::string::npos) j = raw.size();
    const std::string part = raw.substr(i, j - i);
    i = j + 1;
    if (part.empty()) continue;
    if (part == "." || part == ".." || part.size() > 255) return "";
    for (unsigned char c : part)
      if (c < 0x20 || strchr("\\:*?\"<>|", c)) return "";
    if (out == "/sd")
      for (const char *x : PRIVATE)
        if (strcasecmp(part.c_str(), x) == 0) return "";
    out += '/';
    out += part;
  }
  return out;
}

static bool is_root(const std::string &p) { return p == "/sd"; }

static void href(std::string &o, const std::string &path, bool dir) {
  static const char hex[] = "0123456789ABCDEF";
  o += "/dav";
  for (size_t i = 3; i < path.size(); i++) {
    const unsigned char c = path[i];
    if (isalnum(c) || strchr("/-._~", c)) {
      o += (char)c;
    } else {
      o += '%';
      o += hex[c >> 4];
      o += hex[c & 15];
    }
  }
  if (dir) o += '/';
}

static void xml_text(std::string &o, const std::string &s) {
  for (char c : s) {
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else o += c;
  }
}

struct Info {
  bool exists = false, dir = false;
  long long size = 0;
  time_t mtime = 0;
};

static Info info(const std::string &path) {
  Info i;
  struct stat st;
  if (is_root(path)) {
    i.exists = i.dir = true;
    return i;
  }
  if (stat(path.c_str(), &st) != 0) return i;
  i.exists = true;
  i.dir = S_ISDIR(st.st_mode);
  i.mtime = st.st_mtime;
  if (!i.dir) {  // off_t is 32 bits: FatFs has the true size (exFAT goes past 4 GB)
    const int64_t big = a2big_size(path.c_str());
    i.size = big >= 0 ? big : (long long)(unsigned long)st.st_size;
  }
  return i;
}

static std::string parent(const std::string &p) { return p.substr(0, p.rfind('/')); }

// ---- What aria2 has: never deleted, moved or overwritten from here ---------------

// aria2 writes " * : < > ? \ |" in a torrent's name as %XX on the card.
static std::string on_card(const std::string &name) {
  std::string o;
  for (char c : name) {
    if (strchr("\"*:<>?\\|", c) && c) {
      char h[4];
      snprintf(h, sizeof h, "%%%02X", (unsigned char)c);
      o += h;
    } else {
      o += c;
    }
  }
  return o;
}

struct InUse {
  std::vector<std::string> roots;  // each torrent's file or folder that aria2 may be using
  InUse() {
    engine::Snapshot s;
    engine::snapshot(s);
    const std::string dl = engine::download_dir();
    for (const auto &t : s.list) {
      if (t.state == engine::State::Done || t.state == engine::State::Error || t.name.empty()) continue;
      roots.push_back(dl + "/" + t.name);
      if (on_card(t.name) != t.name) roots.push_back(dl + "/" + on_card(t.name));
    }
  }
  // The path is one of those, inside one, or holds one.
  bool hit(const std::string &p) const {
    for (const auto &r : roots)
      if (p == r || starts_with(p, r + "/") || starts_with(r, p + "/")) return true;
    return false;
  }
};

// The engine's own folders, and anything aria2 is using: the path itself, what is
// under it (a "<name>.aria2" beside a file means aria2 is still writing it), and
// (for a folder) everything under it.
static bool busy(const std::string &p, const InUse &use, int depth = 0) {
  if (is_root(p) || p == engine::download_dir() || p == engine::torrent_dir()) return true;
  if (depth == 0 && use.hit(p)) return true;
  if (ends_with(p, ".aria2")) return true;
  struct stat st;
  if (stat((p + ".aria2").c_str(), &st) == 0) return true;
  if (stat(p.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return false;
  if (depth > 16) return true;
  DIR *d = opendir(p.c_str());
  if (!d) return false;
  bool b = false;
  while (dirent *e = readdir(d)) {
    const std::string n = e->d_name;
    if (n == "." || n == "..") continue;
    if (ends_with(n, ".aria2") || busy(p + "/" + n, use, depth + 1)) {
      b = true;
      break;
    }
  }
  closedir(d);
  return b;
}

// ---- Answers --------------------------------------------------------------------------

static esp_err_t answer(httpd_req_t *r, const char *status, const char *text = nullptr) {
  httpd_resp_set_status(r, status);
  if (text) httpd_resp_set_type(r, "text/plain; charset=utf-8");
  return httpd_resp_send(r, text, text ? HTTPD_RESP_USE_STRLEN : 0);
}

static void dav_headers(httpd_req_t *r) {
  const bool rw = mode() == Mode::ReadWrite;
  httpd_resp_set_hdr(r, "DAV", rw ? "1, 2" : "1");
  httpd_resp_set_hdr(r, "MS-Author-Via", "DAV");
  httpd_resp_set_hdr(r, "Allow", rw ? "OPTIONS, PROPFIND, PROPPATCH, GET, HEAD, PUT, DELETE, MKCOL, MOVE, COPY, LOCK, UNLOCK"
                                    : "OPTIONS, PROPFIND, GET, HEAD");
}

// A client that keeps the connection open but stops reading (macOS does, for a whole-file
// fetch Finder started and dropped) would hold the sender here for good: two of them take
// both sending tasks, and the next big GET, sent in line, the server itself. So give up
// once nothing has gone out for this long.
static constexpr uint32_t STALL_MS = 30 * 1000;

static bool send_all(httpd_req_t *r, const char *p, size_t n) {
  uint32_t moved = millis();
  while (n) {
    const int k = httpd_send(r, p, n);
    if (k == HTTPD_SOCK_ERR_TIMEOUT) {
      if (millis() - moved < STALL_MS) continue;
      Serial.printf("[dav] %s: the client stopped reading, giving up\n", r->uri);
      return false;
    }
    if (k <= 0) return false;
    p += k, n -= k;
    moved = millis();
  }
  return true;
}

static void http_date(char *b, size_t n, time_t t) {
  struct tm g;
  gmtime_r(&t, &g);
  strftime(b, n, "%a, %d %b %Y %H:%M:%S GMT", &g);
}

static char *buffer() {
  char *b = (char *)heap_caps_malloc(CHUNK, MALLOC_CAP_SPIRAM);
  return b ? b : (char *)malloc(4096);
}
static size_t buffer_size(char *b) { return heap_caps_get_allocated_size(b) >= CHUNK ? CHUNK : 4096; }

// ---- PROPFIND ------------------------------------------------------------------------

static void prop_entry(std::string &o, const std::string &path, const Info &i, bool quota) {
  char b[160];
  o += "<D:response><D:href>";
  href(o, path, i.dir);
  o += "</D:href><D:propstat><D:prop><D:displayname>";
  xml_text(o, is_root(path) ? std::string("SD card") : path.substr(path.rfind('/') + 1));
  o += "</D:displayname>";
  if (i.dir) {
    o += "<D:resourcetype><D:collection/></D:resourcetype>";
  } else {
    snprintf(b, sizeof b, "<D:resourcetype/><D:getcontentlength>%lld</D:getcontentlength>"
                          "<D:getcontenttype>application/octet-stream</D:getcontenttype>", i.size);
    o += b;
  }
  if (i.mtime) {
    char d[40];
    http_date(d, sizeof d, i.mtime);
    snprintf(b, sizeof b, "<D:getlastmodified>%s</D:getlastmodified>", d);
    o += b;
    struct tm g;
    gmtime_r(&i.mtime, &g);
    strftime(d, sizeof d, "%Y-%m-%dT%H:%M:%SZ", &g);
    snprintf(b, sizeof b, "<D:creationdate>%s</D:creationdate>", d);
    o += b;
  }
  snprintf(b, sizeof b, "<D:getetag>\"%llx-%lx\"</D:getetag>", (unsigned long long)i.size, (long)i.mtime);
  o += b;
  if (mode() == Mode::ReadWrite)
    o += "<D:supportedlock><D:lockentry><D:lockscope><D:exclusive/></D:lockscope><D:locktype><D:write/></D:locktype>"
         "</D:lockentry></D:supportedlock><D:lockdiscovery/>";
  if (quota) {
    engine::Snapshot s;
    engine::snapshot(s);
    snprintf(b, sizeof b, "<D:quota-available-bytes>%llu</D:quota-available-bytes><D:quota-used-bytes>%llu</D:quota-used-bytes>",
             (unsigned long long)s.sd_free, (unsigned long long)(s.sd_total - s.sd_free));
    o += b;
  }
  o += "</D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>\n";
}

static esp_err_t propfind(httpd_req_t *r, const std::string &path) {
  char depth[16] = "1";  // none means infinity, which no client here sends on purpose: one level
  httpd_req_get_hdr_value_str(r, "Depth", depth, sizeof depth);
  if (strcmp(depth, "0") != 0 && strcmp(depth, "1") != 0) {
    httpd_resp_set_type(r, "application/xml; charset=utf-8");
    httpd_resp_set_status(r, "403 Forbidden");
    return httpd_resp_sendstr(r, "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
                                 "<D:error xmlns:D=\"DAV:\"><D:propfind-finite-depth/></D:error>");
  }
  const Info self = info(path);
  if (!self.exists) return answer(r, "404 Not Found");
  httpd_resp_set_status(r, "207 Multi-Status");
  httpd_resp_set_type(r, "application/xml; charset=utf-8");
  std::string o = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<D:multistatus xmlns:D=\"DAV:\">\n";
  prop_entry(o, path, self, self.dir);
  if (self.dir && depth[0] == '1') {
    DIR *d = opendir(path.c_str());
    while (d) {
      dirent *e = readdir(d);
      if (!e) break;
      const std::string n = e->d_name;
      if (n == "." || n == ".." || ends_with(n, ".aria2")) continue;
      bool hidden = false;
      if (is_root(path))
        for (const char *x : PRIVATE) hidden |= strcasecmp(n.c_str(), x) == 0;
      if (hidden) continue;
      const Info i = info(path + "/" + n);
      if (!i.exists) continue;
      prop_entry(o, path + "/" + n, i, false);
      if (o.size() > 2048) {
        if (httpd_resp_send_chunk(r, o.data(), o.size()) != ESP_OK) {
          closedir(d);
          return ESP_FAIL;
        }
        o.clear();
      }
    }
    if (d) closedir(d);
  }
  o += "</D:multistatus>\n";
  if (httpd_resp_send_chunk(r, o.data(), o.size()) != ESP_OK) return ESP_FAIL;
  return httpd_resp_send_chunk(r, nullptr, 0);
}

// ---- GET and HEAD ---------------------------------------------------------------------

struct Send {
  httpd_req_t *req;
  std::string path;
  long long from, to, size;
  time_t mtime;
  bool partial, head;
};

// Straight onto the socket (the status line and headers too), as web.cpp's downloads.
static void send_file(Send *s) {
  const int f = s->head ? -1 : a2big_open(s->path.c_str(), O_RDONLY, 0);
  char *buf = s->head ? nullptr : buffer();
  const bool ok = s->head || (f >= 0 && buf && (s->from == 0 || a2big_lseek(f, s->from, SEEK_SET) == s->from));
  std::string h;
  char line[160];
  if (ok) {
    h = s->partial ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
    snprintf(line, sizeof line, "Content-Length: %lld\r\n", s->size ? s->to - s->from + 1 : 0);
    h += line;
    if (s->partial) {
      snprintf(line, sizeof line, "Content-Range: bytes %lld-%lld/%lld\r\n", s->from, s->to, s->size);
      h += line;
    }
    char d[40];
    http_date(d, sizeof d, s->mtime);
    snprintf(line, sizeof line, "Last-Modified: %s\r\nETag: \"%llx-%lx\"\r\n", d, (unsigned long long)s->size, (long)s->mtime);
    h += line;
    h += "Content-Type: application/octet-stream\r\nAccept-Ranges: bytes\r\n\r\n";
  } else {
    h = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\n\r\n";
  }
  bool sent = send_all(s->req, h.data(), h.size());
  long long left = s->head || !s->size ? 0 : s->to - s->from + 1;
  const size_t cap = buf ? buffer_size(buf) : 0;
  while (ok && sent && left > 0) {
    const size_t want = left < (long long)cap ? (size_t)left : cap;
    const ssize_t got = a2big_read(f, buf, want);
    if (got <= 0) break;
    sent = send_all(s->req, buf, got);
    left -= got;
  }
  if (f >= 0) a2big_close(f);
  free(buf);
  // Cut short: the length already sent no longer holds.
  if (!ok || !sent || left > 0) httpd_sess_trigger_close(s->req->handle, httpd_req_to_sockfd(s->req));
}

static void send_task(void *arg) {
  Send *s = (Send *)arg;
  send_file(s);
  httpd_req_async_handler_complete(s->req);
  delete s;
  sending--;
  vTaskDelete(nullptr);
}

static esp_err_t get(httpd_req_t *r, const std::string &path, bool head) {
  const Info i = info(path);
  if (!i.exists) return answer(r, "404 Not Found");
  if (i.dir) {
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    return httpd_resp_sendstr(r, "This is the board's SD card, shared over WebDAV. Connect to this address from "
                                 "Finder (Go > Connect to Server), Windows Explorer (Map network drive) or a file manager.\n");
  }
  Send s{r, path, 0, i.size - 1, i.size, i.mtime, false, head};
  char range[64];
  if (i.size > 0 && httpd_req_get_hdr_value_str(r, "Range", range, sizeof range) == ESP_OK) {
    long long a = -1, b = -1;
    if (sscanf(range, "bytes=-%lld", &b) == 1 && b > 0) {  // the last b bytes
      s.from = b >= i.size ? 0 : i.size - b;
      s.partial = true;
    } else if (sscanf(range, "bytes=%lld-%lld", &a, &b) >= 1 && a >= 0) {
      if (a >= i.size) {
        char cr[48];
        snprintf(cr, sizeof cr, "bytes */%lld", i.size);
        httpd_resp_set_hdr(r, "Content-Range", cr);
        return answer(r, "416 Range Not Satisfiable");
      }
      s.from = a;
      if (b >= a && b < i.size) s.to = b;
      s.partial = true;
    }
  }
  if (!head && s.to - s.from + 1 > ASYNC_OVER) {
    if (++sending <= MAX_SENDING) {
      httpd_req_t *copy = nullptr;
      if (httpd_req_async_handler_begin(r, &copy) == ESP_OK) {
        Send *a = new Send(s);
        a->req = copy;
        if (xTaskCreate(send_task, "dav_send", 4096, a, 4, nullptr) == pdPASS) return ESP_OK;
        delete a;
        httpd_req_async_handler_complete(copy);
      }
    }
    sending--;
  }
  send_file(&s);  // small, or every task busy: here, holding up the server meanwhile
  return ESP_OK;
}

// ---- Writing ------------------------------------------------------------------------

static esp_err_t put(httpd_req_t *r, const std::string &path, const InUse &use) {
  Body body(r);
  const Info i = info(path);
  // A refusal leaves the body unread: the connection closes after it (ESP_FAIL),
  // or the server would read all of it first.
  auto refuse = [&](const char *status, const char *why) -> esp_err_t {
    if (body.done) return answer(r, status, why);
    httpd_resp_set_hdr(r, "Connection", "close");
    answer(r, status, why);
    return ESP_FAIL;
  };
  if (i.dir) return refuse("405 Method Not Allowed", "That is a folder.");
  if (!info(parent(path)).dir) return refuse("409 Conflict", "Its folder is not on the card.");
  if (busy(path, use)) return refuse("423 Locked", "The board is downloading or seeding that file.");
  // How big it will be, when the client says (Finder: X-Expected-Entity-Length).
  long long expect = body.chunked ? -1 : (long long)r->content_len;
  char v[24];
  if (expect < 0 && httpd_req_get_hdr_value_str(r, "X-Expected-Entity-Length", v, sizeof v) == ESP_OK) expect = atoll(v);
  if (expect > a2big_size_max()) return refuse("413 Payload Too Large", "Too big for the card's format (FAT32 stops at 4 GB).");
  if (expect > 0) {
    engine::Snapshot s;
    engine::snapshot(s);
    if (s.sd_free && (unsigned long long)expect > s.sd_free + (unsigned long long)i.size)
      return refuse("507 Insufficient Storage", "Not enough room on the card.");
  }
  if (httpd_req_get_hdr_value_str(r, "Expect", v, sizeof v) == ESP_OK && strcasecmp(v, "100-continue") == 0) {
    static const char go[] = "HTTP/1.1 100 Continue\r\n\r\n";
    send_all(r, go, sizeof go - 1);
  }
  const int f = a2big_open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  char *buf = buffer();
  if (f < 0 || !buf) {
    if (f >= 0) a2big_close(f);
    free(buf);
    return refuse("500 Internal Server Error", "Could not write it on the card.");
  }
  const size_t cap = buffer_size(buf);
  long long total = 0;
  bool ok = true;
  for (;;) {
    size_t have = 0;  // fill the buffer: the card writes big blocks faster
    int k = 0;
    while (have < cap && (k = body.read(buf + have, cap - have)) > 0) have += k;
    if (have && a2big_write(f, buf, have) != (ssize_t)have) {
      ok = false;
      break;
    }
    total += have;
    if (k < 0) ok = false;
    if (k <= 0) break;
  }
  a2big_close(f);
  free(buf);
  if (!ok) {
    unlink(path.c_str());
    Serial.printf("[dav] PUT %s failed after %lld bytes\n", path.c_str(), total);
    return refuse(body.failed ? "400 Bad Request" : "507 Insufficient Storage", "The file did not arrive whole.");
  }
  Serial.printf("[dav] PUT %s: %lld bytes\n", path.c_str(), total);
  return answer(r, i.exists ? "204 No Content" : "201 Created");
}

// Everything under path, then path.
static bool remove_all(const std::string &path, int depth = 0) {
  struct stat st;
  if (stat(path.c_str(), &st) != 0) return true;
  if (!S_ISDIR(st.st_mode)) return unlink(path.c_str()) == 0;
  if (depth > 16) return false;
  DIR *d = opendir(path.c_str());
  if (!d) return false;
  std::vector<std::string> names;
  while (dirent *e = readdir(d)) {
    const std::string n = e->d_name;
    if (n != "." && n != "..") names.push_back(n);
  }
  closedir(d);
  bool ok = true;
  for (const auto &n : names) ok &= remove_all(path + "/" + n, depth + 1);
  return ok && rmdir(path.c_str()) == 0;
}

static bool copy_file(const std::string &from, const std::string &to, char *buf, size_t cap) {
  const int a = a2big_open(from.c_str(), O_RDONLY, 0);
  if (a < 0) return false;
  const int b = a2big_open(to.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  bool ok = b >= 0;
  while (ok) {
    const ssize_t n = a2big_read(a, buf, cap);
    if (n < 0) ok = false;
    if (n <= 0) break;
    ok = a2big_write(b, buf, n) == n;
  }
  a2big_close(a);
  if (b >= 0) a2big_close(b);
  if (!ok) unlink(to.c_str());
  return ok;
}

static bool copy_all(const std::string &from, const std::string &to, char *buf, size_t cap, int depth = 0) {
  struct stat st;
  if (stat(from.c_str(), &st) != 0) return false;
  if (!S_ISDIR(st.st_mode)) return copy_file(from, to, buf, cap);
  if (depth > 16 || (mkdir(to.c_str(), 0755) != 0 && errno != EEXIST)) return false;
  DIR *d = opendir(from.c_str());
  if (!d) return false;
  std::vector<std::string> names;
  while (dirent *e = readdir(d)) {
    const std::string n = e->d_name;
    if (n != "." && n != ".." && !ends_with(n, ".aria2")) names.push_back(n);
  }
  closedir(d);
  bool ok = true;
  for (const auto &n : names) ok &= copy_all(from + "/" + n, to + "/" + n, buf, cap, depth + 1);
  return ok;
}

static esp_err_t move_copy(httpd_req_t *r, const std::string &path, bool move, const InUse &use) {
  char dest_uri[600];
  if (httpd_req_get_hdr_value_str(r, "Destination", dest_uri, sizeof dest_uri) != ESP_OK)
    return answer(r, "400 Bad Request", "No Destination.");
  const std::string dest = card_path(dest_uri);
  if (dest.empty()) return answer(r, "502 Bad Gateway", "The destination is not on this card.");
  const Info src = info(path);
  if (!src.exists) return answer(r, "404 Not Found");
  if (dest == path || starts_with(dest, path + "/")) return answer(r, "403 Forbidden", "It cannot go inside itself.");
  if (move && busy(path, use)) return answer(r, "423 Locked", "The board is downloading or seeding that.");
  if (busy(dest, use)) return answer(r, "423 Locked", "The board is downloading or seeding what is there.");
  if (!info(parent(dest)).dir) return answer(r, "409 Conflict", "The destination's folder is not on the card.");
  const Info there = info(dest);
  char ow[4] = "T";
  httpd_req_get_hdr_value_str(r, "Overwrite", ow, sizeof ow);
  if (there.exists) {
    if (toupper((unsigned char)ow[0]) == 'F') return answer(r, "412 Precondition Failed", "Something is there already.");
    if (!remove_all(dest)) return answer(r, "500 Internal Server Error", "Could not replace what is there.");
  }
  bool ok;
  if (move) {
    ok = rename(path.c_str(), dest.c_str()) == 0;
  } else {
    char *buf = buffer();
    ok = buf && copy_all(path, dest, buf, buffer_size(buf));
    free(buf);
  }
  Serial.printf("[dav] %s %s -> %s%s\n", move ? "MOVE" : "COPY", path.c_str(), dest.c_str(), ok ? "" : " failed");
  if (!ok) return answer(r, "500 Internal Server Error", "The card said no.");
  return answer(r, there.exists ? "204 No Content" : "201 Created");
}

static esp_err_t lock(httpd_req_t *r, const std::string &path, const InUse &use) {
  int status = 200;
  if (!info(path).exists) {  // locking a name that is not there yet makes it, empty
    if (!info(parent(path)).dir) return answer(r, "409 Conflict");
    if (busy(path, use)) return answer(r, "423 Locked");
    const int f = a2big_open(path.c_str(), O_WRONLY | O_CREAT, 0644);
    if (f < 0) return answer(r, "500 Internal Server Error");
    a2big_close(f);
    status = 201;
  }
  // Nothing is really locked: the point is that Finder mounts read and write only
  // where it can lock. The token is all a client keeps.
  char token[64], hdr[72];
  snprintf(token, sizeof token, "opaquelocktoken:%08lx-%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
  snprintf(hdr, sizeof hdr, "<%s>", token);
  httpd_resp_set_hdr(r, "Lock-Token", hdr);
  httpd_resp_set_status(r, status == 201 ? "201 Created" : "200 OK");
  httpd_resp_set_type(r, "application/xml; charset=utf-8");
  std::string o = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<D:prop xmlns:D=\"DAV:\"><D:lockdiscovery><D:activelock>"
                  "<D:locktype><D:write/></D:locktype><D:lockscope><D:exclusive/></D:lockscope><D:depth>0</D:depth>"
                  "<D:timeout>Second-3600</D:timeout><D:locktoken><D:href>";
  o += token;
  o += "</D:href></D:locktoken><D:lockroot><D:href>";
  href(o, path, false);
  o += "</D:href></D:lockroot></D:activelock></D:lockdiscovery></D:prop>\n";
  return httpd_resp_send(r, o.data(), o.size());
}

// ---- The handler ------------------------------------------------------------------------

static esp_err_t on_dav(httpd_req_t *r) {
  if (net::on_hotspot(httpd_req_to_sockfd(r))) return answer(r, "404 Not Found");
  const Mode m = mode();
  if (m == Mode::Off) return answer(r, "403 Forbidden", "Sharing the card is turned off (the web page's Settings).");
  const int method = r->method;
  if (method == HTTP_OPTIONS) {
    dav_headers(r);
    return answer(r, "200 OK");
  }
  uint32_t wait = 0;
  switch (signed_in(r, &wait)) {
    case Who::Ok: break;
    case Who::Locked: {
      char s[12];
      snprintf(s, sizeof s, "%lu", (unsigned long)wait);
      httpd_resp_set_hdr(r, "Retry-After", s);
      return answer(r, "429 Too Many Requests", "Too many wrong passwords. Try again later.");
    }
    default:
      httpd_resp_set_hdr(r, "WWW-Authenticate", "Basic realm=\"ESPTorrent\", charset=\"UTF-8\"");
      return answer(r, "401 Unauthorized", "The web page's password, with any user name.");
  }
  if (!engine::sd_ok()) return answer(r, "503 Service Unavailable", "The board has no SD card.");
  const std::string path = card_path(r->uri);
  if (path.empty()) return answer(r, "404 Not Found");

  if (method == HTTP_PUT) {
    if (m != Mode::ReadWrite) {
      httpd_resp_set_hdr(r, "Connection", "close");  // its body stays unread
      answer(r, "403 Forbidden", "The card is shared read-only.");
      return ESP_FAIL;
    }
    return put(r, path, InUse());
  }
  // No other method here takes a body: read past one (a chunked one too) and go on.
  Body(r).drain();

  switch (method) {
    case HTTP_PROPFIND: return propfind(r, path);
    case HTTP_GET: return get(r, path, false);
    case HTTP_HEAD: return get(r, path, true);
    case HTTP_UNLOCK: return answer(r, "204 No Content");
    default: break;
  }
  const bool writes = method == HTTP_DELETE || method == HTTP_MKCOL || method == HTTP_MOVE || method == HTTP_COPY ||
                      method == HTTP_PROPPATCH || method == HTTP_LOCK;
  if (!writes) {
    dav_headers(r);
    return answer(r, "405 Method Not Allowed");
  }
  if (m != Mode::ReadWrite) return answer(r, "403 Forbidden", "The card is shared read-only.");
  const InUse use;
  switch (method) {
    case HTTP_DELETE: {
      if (!info(path).exists) return answer(r, "404 Not Found");
      if (busy(path, use)) return answer(r, "423 Locked", "The board is downloading or seeding that.");
      const bool ok = remove_all(path);
      Serial.printf("[dav] DELETE %s%s\n", path.c_str(), ok ? "" : " failed");
      return ok ? answer(r, "204 No Content") : answer(r, "500 Internal Server Error", "Could not delete all of it.");
    }
    case HTTP_MKCOL:
      if (r->content_len) return answer(r, "415 Unsupported Media Type");
      if (info(path).exists) return answer(r, "405 Method Not Allowed", "Something is there already.");
      if (!info(parent(path)).dir) return answer(r, "409 Conflict", "Its folder is not on the card.");
      return mkdir(path.c_str(), 0755) == 0 ? answer(r, "201 Created") : answer(r, "500 Internal Server Error");
    case HTTP_MOVE: return move_copy(r, path, true, use);
    case HTTP_COPY: return move_copy(r, path, false, use);
    case HTTP_LOCK: return lock(r, path, use);
    case HTTP_PROPPATCH: {
      // Windows sets its file times this way after a copy. Nothing is kept, but saying
      // so makes it give up the copy: every property is taken.
      if (!info(path).exists) return answer(r, "404 Not Found");
      std::string o = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<D:multistatus xmlns:D=\"DAV:\"><D:response><D:href>";
      href(o, path, info(path).dir);
      o += "</D:href><D:propstat><D:prop/><D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response></D:multistatus>\n";
      httpd_resp_set_status(r, "207 Multi-Status");
      httpd_resp_set_type(r, "application/xml; charset=utf-8");
      return httpd_resp_send(r, o.data(), o.size());
    }
  }
  return answer(r, "405 Method Not Allowed");
}

void attach(httpd_handle_t server) {
  static const httpd_uri_t u = {"/dav*", (httpd_method_t)HTTP_ANY, on_dav, nullptr};
  httpd_register_uri_handler(server, &u);
}

}  // namespace dav
