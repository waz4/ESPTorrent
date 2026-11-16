#include "engine.h"

#include <Arduino.h>
#include "card.h"
#include "../../spikes/aria2-esp32/lib/aria2/port/big_file.h"
#ifdef RAM_DISK
#include "../../spikes/aria2-esp32/src/ramfs.h"
#else
namespace ramfs {
inline size_t bytes_used() { return 0; }
inline size_t bytes_cap() { return 0; }
}  // namespace ramfs
#endif
#include <dirent.h>
#include <esp_heap_caps.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <aria2/aria2.h>

#include <deque>
#include <memory>
#include <mutex>

#include "pin_config.h"

namespace engine {

static constexpr const char *DL = "/sd/downloads", *TORRENTS = "/sd/torrents", *HOME = "/sd/.esptorrent";
static constexpr const char *LIST = "/sd/.esptorrent/list.txt", *SESSION = "/sd/.esptorrent/session.txt";
static constexpr uint32_t ARIA2_STACK = 24 * 1024;  // the spike's peak was ~7 KB
static constexpr const char *SEED_FOREVER = "5256000";  // minutes (10 years): seed-time "unset"

// ---- The list (aria2 task only) --------------------------------------------

struct Entry {
  std::string gid, source, name, path;  // path: the file or folder on the card, once known
  int64_t total = 0;
  bool done = false;        // finished: no longer in aria2
  uint32_t finished = 0;
  bool meta = false;        // gid is a magnet link's file-list download
  bool pick = false;        // show the picker once the file list comes
  bool choosing = false;    // paused, waiting for the picker
  bool told = false;        // the Finished note went out
  bool from_phone = false;
  int files = -1, picked = -1;  // cached counts, -1 to read again
  int fail = 0;             // set: failed for good, shown as this error (TOO_BIG)
  bool checking = false;    // seeded again: until aria2 has checked the files
  bool no_seed = false;     // stop it as Done once downloaded, whatever the seeding setting
};

static aria2::Session *session = nullptr;
static std::vector<Entry> entries;  // newest first
static bool sd = false, ram = false;  // ram: the RAM_DISK test build, no card
static uint64_t sd_total = 0, sd_free = 0;

static Entry *entry(const std::string &gid) {
  for (auto &e : entries)
    if (e.gid == gid) return &e;
  return nullptr;
}

static std::string clean(std::string s) {
  for (char &c : s)
    if (c == '\t' || c == '\n' || c == '\r') c = ' ';
  return s;
}

static void save_list() {
  if (!sd) return;
  FILE *f = fopen(LIST, "w");
  if (!f) return;
  // Oldest first, so a reload can push each to the front.
  for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
    const Entry &e = *it;
    fprintf(f, "%s\t%d\t%lu\t%lld\t%s\t%s\t%s\n", e.gid.c_str(), (e.done ? 1 : 0) | (e.meta ? 2 : 0) | (e.fail == TOO_BIG ? 4 : 0) | (e.checking ? 8 : 0) | (e.no_seed ? 16 : 0),
            (unsigned long)e.finished, (long long)e.total, clean(e.name).c_str(), clean(e.path).c_str(),
            clean(e.source).c_str());
  }
  fclose(f);
}

static void load_list() {
  FILE *f = fopen(LIST, "r");
  if (!f) return;
  char line[2048];
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\r\n")] = 0;
    std::vector<std::string> p;
    char *s = line;
    for (int i = 0; i < 6; i++) {
      char *t = strchr(s, '\t');
      if (!t) break;
      *t = 0;
      p.push_back(s);
      s = t + 1;
    }
    p.push_back(s);
    if (p.size() != 7) continue;
    Entry e;
    e.gid = p[0];
    const int flags = atoi(p[1].c_str());
    e.done = flags & 1;
    e.meta = flags & 2;
    if (flags & 4) e.fail = TOO_BIG;
    e.checking = flags & 8;
    e.no_seed = flags & 16;
    e.finished = strtoul(p[2].c_str(), nullptr, 10);
    e.told = e.done || e.finished;  // finished once: seeding it again is no news
    e.total = atoll(p[3].c_str());
    e.name = p[4];
    e.path = p[5];
    e.source = p[6];
    entries.insert(entries.begin(), e);
  }
  fclose(f);
}

// ---- What the other tasks see -----------------------------------------------

static std::mutex lock;
static Snapshot shared;
static std::deque<Note> notes;
static std::vector<std::string> sources;

static void note(Event ev, const std::string &gid, const std::string &old_gid = "", bool phone = false,
                 bool magnet = false) {
  std::lock_guard<std::mutex> g(lock);
  notes.push_back({ev, gid, old_gid, phone, magnet});
}

bool poll(Note &out) {
  std::lock_guard<std::mutex> g(lock);
  if (notes.empty()) return false;
  out = notes.front();
  notes.pop_front();
  return true;
}

void snapshot(Snapshot &out) {
  std::lock_guard<std::mutex> g(lock);
  out = shared;
}

bool find(const Snapshot &s, const std::string &gid, Torrent &out) {
  for (const auto &t : s.list)
    if (t.gid == gid) {
      out = t;
      return true;
    }
  return false;
}

bool added(const std::string &source) {
  std::lock_guard<std::mutex> g(lock);
  for (const auto &s : sources)
    if (s == source) return true;
  return false;
}

bool sd_ok() { return sd; }
const char *download_dir() { return DL; }
const char *torrent_dir() { return TORRENTS; }

// ---- Commands ---------------------------------------------------------------

struct FilesReq {
  std::vector<File> files;
  bool ok = false;
  SemaphoreHandle_t done = xSemaphoreCreateBinary();
  ~FilesReq() { vSemaphoreDelete(done); }
};

enum class Kind : uint8_t {
  Magnet, Torrent, Pause, Resume, Retry, StopSeeding, Remove, Select, Skip, Files, Limits, Seeding, Running, Seed, SeedAfter
};

struct Cmd {
  Kind kind;
  std::string gid, arg;
  std::vector<int> ints;
  bool flag = false, flag2 = false;
  int a = 0, b = 0;
  float f = 0;
  std::shared_ptr<FilesReq> req;
};

static std::deque<Cmd> cmds;
static volatile bool stop_wanted = false, halted = false, running = false;

void stop() { stop_wanted = true; }
bool stopped() { return !running || halted; }

void card_out() {
  std::lock_guard<std::mutex> g(lock);
  sd = false;
  shared.sd = false;
  shared.list.clear();
  shared.down = shared.up = 0;
  shared.sd_total = shared.sd_free = shared.downloads = 0;
  shared.seq++;
}

static void post(Cmd c) {
  std::lock_guard<std::mutex> g(lock);
  cmds.push_back(std::move(c));
}

void add_magnet(const std::string &uri, bool pick, bool phone) {
  Cmd c{Kind::Magnet};
  c.arg = uri;
  c.flag = pick;
  c.flag2 = phone;
  post(c);
}
void add_torrent(const std::string &path, bool phone) {
  Cmd c{Kind::Torrent};
  c.arg = path;
  c.flag2 = phone;
  post(c);
}
void pause(const std::string &gid) { Cmd c{Kind::Pause}; c.gid = gid; post(c); }
void resume(const std::string &gid) { Cmd c{Kind::Resume}; c.gid = gid; post(c); }
void retry(const std::string &gid) { Cmd c{Kind::Retry}; c.gid = gid; post(c); }
void stop_seeding(const std::string &gid) { Cmd c{Kind::StopSeeding}; c.gid = gid; post(c); }
void seed_when_done(const std::string &gid, bool on) { Cmd c{Kind::SeedAfter}; c.gid = gid; c.flag = on; post(c); }
void seed(const std::string &gid) { Cmd c{Kind::Seed}; c.gid = gid; post(c); }
void remove(const std::string &gid, bool del) {
  Cmd c{Kind::Remove};
  c.gid = gid;
  c.flag = del;
  post(c);
}
void select(const std::string &gid, const std::vector<int> &picked, bool start) {
  Cmd c{Kind::Select};
  c.gid = gid;
  c.ints = picked;
  c.flag = start;
  post(c);
}
void skip_picking(const std::string &gid) { Cmd c{Kind::Skip}; c.gid = gid; post(c); }
void set_limits(int down, int up) { Cmd c{Kind::Limits}; c.a = down; c.b = up; post(c); }
void set_seeding(float ratio) { Cmd c{Kind::Seeding}; c.f = ratio; post(c); }
void set_running(int n) { Cmd c{Kind::Running}; c.a = n; post(c); }

bool files(const std::string &gid, std::vector<File> &out) {
  auto req = std::make_shared<FilesReq>();
  Cmd c{Kind::Files};
  c.gid = gid;
  c.req = req;
  post(c);
  if (xSemaphoreTake(req->done, pdMS_TO_TICKS(1500)) != pdTRUE) return false;
  out = std::move(req->files);
  return req->ok;
}

// ---- Work that waits on aria2 (aria2 task) -----------------------------------

struct Later {
  enum { Reselect, DeleteWhenGone, SeedWhenGone } what;
  std::string gid, arg;
  bool start = false;
  uint32_t since = millis();
};
static std::vector<Later> later;

static void remove_tree(const std::string &p) {
  struct stat st;
  if (stat(p.c_str(), &st) != 0) return;
  if (S_ISDIR(st.st_mode)) {
    if (DIR *d = opendir(p.c_str())) {
      std::vector<std::string> kids;
      while (dirent *de = readdir(d))
        if (strcmp(de->d_name, ".") && strcmp(de->d_name, "..")) kids.push_back(p + "/" + de->d_name);
      closedir(d);
      for (auto &k : kids) remove_tree(k);
    }
    rmdir(p.c_str());
  } else {
    unlink(p.c_str());
  }
}

static void delete_files(const std::string &path) {
  if (path.empty() || path.rfind(std::string(DL) + "/", 0) != 0) return;  // only ever inside downloads
  Serial.printf("[engine] deleting %s\n", path.c_str());
  remove_tree(path);
  unlink((path + ".aria2").c_str());
}

static aria2::A2Gid gid_of(const std::string &hex) { return aria2::hexToGid(hex); }

static aria2::DownloadStatus status_of(const std::string &gid, bool &found) {
  aria2::DownloadHandle *dh = aria2::getDownloadHandle(session, gid_of(gid));
  found = dh != nullptr;
  if (!dh) return aria2::DOWNLOAD_REMOVED;
  auto s = dh->getStatus();
  aria2::deleteDownloadHandle(dh);
  return s;
}

static std::string csv(const std::vector<int> &v) {
  std::string s;
  for (int i : v) {
    if (!s.empty()) s += ',';
    s += std::to_string(i);
  }
  return s;
}

static void seed_again(Entry &e);

static void run_later() {
  for (size_t i = 0; i < later.size();) {
    Later &l = later[i];
    bool found;
    auto s = status_of(l.gid, found);
    bool finished = false;
    if (l.what == Later::Reselect) {
      if (!found || s == aria2::DOWNLOAD_REMOVED || s == aria2::DOWNLOAD_ERROR || s == aria2::DOWNLOAD_COMPLETE) {
        finished = true;
      } else if (s == aria2::DOWNLOAD_PAUSED || s == aria2::DOWNLOAD_WAITING) {
        aria2::changeOption(session, gid_of(l.gid), {{"select-file", l.arg}});
        if (l.start) aria2::unpauseDownload(session, gid_of(l.gid));
        finished = true;
      }
    } else if (!found || s == aria2::DOWNLOAD_REMOVED || s == aria2::DOWNLOAD_COMPLETE || s == aria2::DOWNLOAD_ERROR ||
               millis() - l.since > 15000) {
      if (l.what == Later::SeedWhenGone) {
        const std::string g = l.gid;
        later.erase(later.begin() + i);  // before seed_again, which can't add to it but may save
        if (Entry *e = entry(g))
          if (e->done) seed_again(*e);
        continue;
      }
      delete_files(l.arg);
      finished = true;
    }
    if (finished)
      later.erase(later.begin() + i);
    else
      i++;
  }
}

// The file or folder a download writes on the card. Not getDir() + the name:
// aria2 escapes characters FAT refuses ("Film: 1" is written "Film%3A 1"), so
// it comes from the files' real paths.
static std::string top_path(aria2::DownloadHandle *dh, const aria2::BtMetaInfoData &bt) {
  const std::string dir = dh->getDir() + "/";
  const auto files = dh->getFiles();
  if (files.empty() || files[0].path.rfind(dir, 0) != 0) return dir + bt.name;
  std::string rest = files[0].path.substr(dir.size());
  if (bt.mode == aria2::BT_FILE_MODE_MULTI) rest = rest.substr(0, rest.find('/'));
  return dir + rest;
}

// The file or folder a download writes, and its name.
static void learn_path(Entry &e, aria2::DownloadHandle *dh) {
  aria2::BtMetaInfoData bt = dh->getBtMetaInfo();
  if (bt.name.empty()) return;
  if (e.name != bt.name) {
    e.name = bt.name;
    e.path.clear();
  }
  if (e.path.empty()) {
    e.path = top_path(dh, bt);
    save_list();
  }
}

static std::string magnet_name(const std::string &uri) {
  size_t p = uri.find("dn=");
  if (p == std::string::npos) return "Magnet link";
  std::string out;
  for (size_t i = p + 3; i < uri.size() && uri[i] != '&'; i++) {
    char c = uri[i];
    if (c == '+') c = ' ';
    else if (c == '%' && i + 2 < uri.size()) {
      c = (char)strtol(uri.substr(i + 1, 2).c_str(), nullptr, 16);
      i += 2;
    }
    out += c;
  }
  return out.empty() ? "Magnet link" : out;
}

static bool add_one(const std::string &source, bool pick, aria2::A2Gid &gid, const std::string &keep_gid = "",
                    const aria2::KeyVals &extra = {}) {
  aria2::KeyVals opts = extra;
  if (!keep_gid.empty()) opts.push_back({"gid", keep_gid});
  int rv;
  if (source.rfind("magnet:", 0) == 0) {
    opts.push_back({"pause-metadata", pick ? "true" : "false"});
    rv = aria2::addUri(session, &gid, {source}, opts);
  } else {
    if (pick) opts.push_back({"pause", "true"});
    rv = aria2::addTorrent(session, &gid, source, opts);
  }
  Serial.printf("[engine] add %s -> %s\n", source.c_str(), rv == 0 ? aria2::gidToHex(gid).c_str() : "failed");
  return rv == 0;
}

// Where to add a torrent back from: for a magnet, the file list aria2 kept as
// <info hash>.torrent (bt-save-metadata), so no waiting for peers to send it.
static std::string add_back_source(const Entry &e) {
  const std::string &src = e.source;
  if (src.rfind("magnet:", 0) != 0) return src;
  const size_t h = src.find("btih:");
  if (h == std::string::npos || src.size() < h + 5 + 40) return src;
  std::string hash = src.substr(h + 5, 40);
  for (char &ch : hash) ch = tolower((unsigned char)ch);
  const std::string saved = std::string(download_dir()) + "/" + hash + ".torrent";
  struct stat st;
  return stat(saved.c_str(), &st) == 0 ? saved : src;
}

// Seeding again: the files are there but aria2 no longer knows how much of them
// it has. Hash them all (bt-seed-unverified, on for everything else, would skip it).
static const aria2::KeyVals CHECK = {{"check-integrity", "true"}, {"bt-seed-unverified", "false"}};

// A Done torrent back into aria2, its files checked before it seeds.
static void seed_again(Entry &e) {
  const std::string src = add_back_source(e);
  aria2::A2Gid gid;
  // Its GID again, if aria2 has forgotten it (after a restart); a new one if not.
  if (!add_one(src, false, gid, e.gid, CHECK) && !add_one(src, false, gid, "", CHECK)) return;
  const std::string old = e.gid;
  e.gid = aria2::gidToHex(gid);
  e.done = false;
  e.told = true;
  e.checking = true;
  e.meta = src.rfind("magnet:", 0) == 0;
  e.pick = false;
  e.files = e.picked = -1;
  save_list();
  if (e.gid != old) note(Event::Moved, e.gid, old);
}

static void carry_out(Cmd &c) {
  Entry *e = c.gid.empty() ? nullptr : entry(c.gid);
  const aria2::A2Gid g = c.gid.empty() ? 0 : gid_of(c.gid);
  switch (c.kind) {
    case Kind::Magnet:
    case Kind::Torrent: {
      const bool magnet = c.kind == Kind::Magnet;
      aria2::A2Gid gid;
      if (!add_one(c.arg, magnet ? c.flag : true, gid)) {
        note(Event::AddFailed, "", "", c.flag2);
        break;
      }
      Entry n;
      n.gid = aria2::gidToHex(gid);
      n.source = c.arg;
      n.meta = magnet;
      n.pick = magnet ? c.flag : true;
      n.choosing = !magnet;
      n.from_phone = c.flag2;
      if (magnet) {
        n.name = magnet_name(c.arg);
      } else if (aria2::DownloadHandle *dh = aria2::getDownloadHandle(session, gid)) {
        learn_path(n, dh);
        n.total = dh->getTotalLength();
        aria2::deleteDownloadHandle(dh);
      }
      if (n.name.empty()) {
        const size_t s = c.arg.rfind('/');
        n.name = c.arg.substr(s == std::string::npos ? 0 : s + 1);
      }
      entries.insert(entries.begin(), n);
      save_list();
      note(Event::Added, n.gid, "", c.flag2, magnet);
      break;
    }
    case Kind::Pause:
      aria2::pauseDownload(session, g);
      break;
    case Kind::Resume:
      if (e) e->choosing = false;
      aria2::unpauseDownload(session, g);
      break;
    case Kind::Retry: {
      if (!e) break;
      aria2::removeDownload(session, g, true);
      aria2::A2Gid gid;
      const std::string src = add_back_source(*e);
      if (add_one(src, false, gid, "", e->checking ? CHECK : aria2::KeyVals{})) {
        const std::string old = e->gid;
        e->gid = aria2::gidToHex(gid);
        e->meta = src.rfind("magnet:", 0) == 0;
        note(Event::Moved, e->gid, old);
        e->pick = false;
        save_list();
      }
      break;
    }
    case Kind::StopSeeding:
      if (!e) break;
      aria2::removeDownload(session, g);
      e->done = true;
      e->told = true;
      if (!e->finished) e->finished = time(nullptr);  // seeded again: it finished back then
      save_list();
      break;
    case Kind::SeedAfter:
      if (!e || e->no_seed == !c.flag) break;
      e->no_seed = !c.flag;
      save_list();
      break;
    case Kind::Seed: {
      if (!e) break;
      if (e->no_seed) {  // asked for now
        e->no_seed = false;
        save_list();
      }
      if (!e->done) {  // paused (or seeding already)
        aria2::unpauseDownload(session, g);
        break;
      }
      bool found;
      const auto st = status_of(e->gid, found);
      if (found && (st == aria2::DOWNLOAD_ACTIVE || st == aria2::DOWNLOAD_WAITING || st == aria2::DOWNLOAD_PAUSED)) {
        // Stop seeding a moment ago: aria2 is still letting it go, and takes no
        // second copy of a torrent meanwhile.
        later.push_back({Later::SeedWhenGone, e->gid});
        break;
      }
      seed_again(*e);
      break;
    }
    case Kind::Remove: {
      Serial.printf("[engine] remove %s%s\n", c.gid.c_str(), e ? "" : " (not on the list)");
      if (!e) break;
      const std::string path = e->path;
      const bool in_aria2 = !e->done;
      entries.erase(entries.begin() + (e - entries.data()));
      save_list();
      if (in_aria2) aria2::removeDownload(session, g, true);
      if (c.flag) {
        if (in_aria2)
          later.push_back({Later::DeleteWhenGone, c.gid, path});
        else
          delete_files(path);
      }
      break;
    }
    case Kind::Select: {
      if (!e || c.ints.empty()) break;
      e->files = e->picked = -1;
      bool found;
      auto s = status_of(c.gid, found);
      if (!found) break;
      if (c.flag) e->choosing = false;
      if (s == aria2::DOWNLOAD_ACTIVE) {
        aria2::pauseDownload(session, g);  // select-file only changes on a paused download
        later.push_back({Later::Reselect, c.gid, csv(c.ints), true});
      } else {
        aria2::changeOption(session, g, {{"select-file", csv(c.ints)}});
        if (c.flag) aria2::unpauseDownload(session, g);
      }
      break;
    }
    case Kind::Skip:
      if (!e) break;
      e->pick = false;
      if (e->choosing) {
        e->choosing = false;
        aria2::unpauseDownload(session, g);
      }
      break;
    case Kind::Files: {
      auto &r = *c.req;
      if (aria2::DownloadHandle *dh = aria2::getDownloadHandle(session, g)) {
        const std::string top = dh->getDir() + "/";
        aria2::BtMetaInfoData bt = dh->getBtMetaInfo();
        const std::string inner = top_path(dh, bt) + "/";
        for (const auto &f : dh->getFiles()) {
          std::string p = f.path;
          if (bt.mode == aria2::BT_FILE_MODE_MULTI && p.rfind(inner, 0) == 0) p = p.substr(inner.size());
          else if (p.rfind(top, 0) == 0) p = p.substr(top.size());
          r.files.push_back({f.index, p, f.length, f.completedLength, f.selected});
        }
        aria2::deleteDownloadHandle(dh);
        r.ok = !r.files.empty();
      }
      xSemaphoreGive(r.done);
      break;
    }
    case Kind::Limits:
      aria2::changeGlobalOption(session, {{"max-overall-download-limit", std::to_string(c.a)},
                                          {"max-overall-upload-limit", std::to_string(c.b)}});
      break;
    case Kind::Seeding: {
      char r[16];
      snprintf(r, sizeof r, "%.1f", c.f);
      aria2::changeGlobalOption(session, {{"seed-time", c.f > 0 ? SEED_FOREVER : "0"}, {"seed-ratio", c.f > 0 ? r : "1.0"}});
      break;
    }
    case Kind::Running:
      aria2::changeGlobalOption(session, {{"max-concurrent-downloads", std::to_string(c.a)}});
      break;
  }
}

// ---- aria2's events (collected during run(), handled after) ------------------

struct Ev {
  aria2::DownloadEvent ev;
  aria2::A2Gid gid;
};
static std::vector<Ev> events;

static int on_event(aria2::Session *, aria2::DownloadEvent ev, aria2::A2Gid gid, void *) {
  events.push_back({ev, gid});
  return 0;
}

static void handle(const Ev &v) {
  const std::string hex = aria2::gidToHex(v.gid);
  Entry *e = entry(hex);
  Serial.printf("[engine] event %d %s%s\n", (int)v.ev, hex.c_str(), e ? "" : " (not on the list)");
  if (!e) return;
  if (v.ev == aria2::EVENT_ON_DOWNLOAD_COMPLETE && e->meta) {
    aria2::DownloadHandle *dh = aria2::getDownloadHandle(session, v.gid);
    if (!dh) return;
    const auto follow = dh->getFollowedBy();
    aria2::deleteDownloadHandle(dh);
    if (follow.empty()) {
      // The file list came but aria2 would not make the download: on ESP-IDF
      // FAT32 takes no file of 4 GiB or more, so it refuses those.
      e->meta = false;
      e->pick = false;
      e->fail = TOO_BIG;
      note(Event::MetaFailed, e->gid, "", e->from_phone);
      save_list();
      return;
    }
    const std::string old = e->gid;
    e->gid = aria2::gidToHex(follow[0]);
    e->meta = false;
    if (aria2::DownloadHandle *n = aria2::getDownloadHandle(session, follow[0])) {
      learn_path(*e, n);
      e->total = n->getTotalLength();
      aria2::deleteDownloadHandle(n);
    }
    if (e->pick) {
      e->choosing = true;  // added paused (pause-metadata): the picker starts it
      note(Event::FileList, e->gid, old, e->from_phone);
    } else {
      // Skipped while the list was coming: it was still added paused (pause-metadata).
      aria2::unpauseDownload(session, follow[0]);
      note(Event::Moved, e->gid, old);  // a screen showing the magnet follows it
    }
    save_list();
    return;
  }
  if ((v.ev == aria2::EVENT_ON_BT_DOWNLOAD_COMPLETE || v.ev == aria2::EVENT_ON_DOWNLOAD_COMPLETE) && !e->meta) {
    if (e->checking) {  // checked, and seeding
      e->checking = false;
      save_list();
    }
    if (!e->told) {
      e->told = true;
      e->finished = time(nullptr);
      note(Event::Finished, e->gid);
    }
    if (v.ev == aria2::EVENT_ON_DOWNLOAD_COMPLETE) {  // seeding over too
      e->done = true;
      save_list();
    } else if (e->no_seed) {  // downloaded, and not to be seeded
      Serial.printf("[engine] %s: downloaded, not seeding it\n", hex.c_str());
      aria2::removeDownload(session, v.gid);
      e->done = true;
      save_list();
    }
  }
}

// ---- The snapshot (aria2 task) ------------------------------------------------

static void publish() {
  static uint32_t seq = 0, sd_at = 0;
  Snapshot s;
  if (sd && (sd_at == 0 || millis() - sd_at > 30000)) {
    sd_at = millis();
    sd_total = ram ? ramfs::bytes_cap() : card::total();
    sd_free = sd_total - (ram ? ramfs::bytes_used() : card::used());
  }
  s.sd = sd;
  s.ram = ram;
  s.sd_total = sd_total;
  s.sd_free = sd_free;
  aria2::GlobalStat gs = aria2::getGlobalStat(session);
  s.down = gs.downloadSpeed;
  s.up = gs.uploadSpeed;
  bool changed = false;
  for (Entry &e : entries) {
    Torrent t;
    t.gid = e.gid;
    t.name = e.name;
    t.total = e.total;
    t.no_seed = e.no_seed;
    if (e.fail) {
      t.state = State::Error;
      t.error = e.fail;
    } else if (e.done) {
      t.state = State::Done;
      t.done = e.total;
      t.finished = e.finished;
      t.files = e.files;
      t.picked = e.picked;
    } else if (aria2::DownloadHandle *dh = aria2::getDownloadHandle(session, gid_of(e.gid))) {
      if (!e.meta) learn_path(e, dh);
      t.name = e.name;
      t.total = dh->getTotalLength();
      t.done = dh->getCompletedLength();
      t.uploaded = dh->getUploadLength();
      t.down = dh->getDownloadSpeed();
      t.up = dh->getUploadSpeed();
      t.peers = dh->getConnections();
      if (!e.meta && e.files < 0 && t.total > 0) {
        e.files = dh->getNumFiles();
        e.picked = 0;
        for (const auto &f : dh->getFiles()) e.picked += f.selected;
      }
      t.files = e.files;
      t.picked = e.picked;
      t.seed_ratio = dh->getOption("seed-time") == "0" ? 0 : atof(dh->getOption("seed-ratio").c_str());
      if (e.total != t.total && t.total > 0) {
        e.total = t.total;
        changed = true;
      }
      switch (dh->getStatus()) {
        case aria2::DOWNLOAD_ACTIVE:
          t.state = e.meta ? State::Metadata : (t.total > 0 && t.done == t.total ? State::Seeding : State::Downloading);
          if (e.checking && t.state != State::Metadata) {
            // Until aria2 says it is seeding (handle()) or it downloads what the
            // check found missing. Not by the figures: with a .aria2 progress file
            // left by a stop, it counts every piece as there while it checks them.
            if (t.down > 0) {
              e.checking = false;
              changed = true;
            } else {
              t.checking = true;
              t.state = State::Downloading;  // not seeding yet: no uploads until checked
            }
          }
          break;
        case aria2::DOWNLOAD_WAITING: t.state = State::Waiting; break;
        case aria2::DOWNLOAD_PAUSED: t.state = State::Paused; break;
        case aria2::DOWNLOAD_COMPLETE:
          t.state = State::Done;
          t.done = t.total;
          if (!e.meta && !e.done) {
            e.done = true;
            e.told = true;
            if (!e.finished) e.finished = time(nullptr);
            changed = true;
          }
          t.finished = e.finished;
          break;
        case aria2::DOWNLOAD_ERROR:
        case aria2::DOWNLOAD_REMOVED:
          t.state = State::Error;
          t.error = dh->getErrorCode();
          break;
      }
      aria2::deleteDownloadHandle(dh);
    } else {
      t.state = State::Error;
      t.error = -1;  // aria2 no longer knows it
    }
    t.choosing = e.choosing;
    if (e.checking && t.state == State::Done) {
      e.checking = false;
      changed = true;
    }
    s.downloads += t.done;
    s.list.push_back(std::move(t));
  }
  if (changed) save_list();
  std::vector<std::string> src;
  for (auto &e : entries) src.push_back(e.source);
  std::lock_guard<std::mutex> g(lock);
  s.seq = ++seq;
  shared = std::move(s);
  sources = std::move(src);
}

// ---- The task -----------------------------------------------------------------

static void bring_back() {
  // Unfinished torrents aria2's session file did not restore come back from their source.
  bool changed = false;
  for (Entry &e : entries) {
    if (e.done) continue;
    bool found;
    status_of(e.gid, found);
    if (found) continue;
    aria2::A2Gid gid;
    // Seeding again and not checked yet: from the saved file list, checked.
    // From the saved file list when there is one (aria2's session keeps no
    // seeding torrents: they come back this way); checked if seeding again.
    const std::string src = add_back_source(e);
    if (add_one(src, false, gid, e.gid, e.checking ? CHECK : aria2::KeyVals{})) {
      e.gid = aria2::gidToHex(gid);
      e.meta = src.rfind("magnet:", 0) == 0;
      e.pick = false;
      changed = true;
    }
  }
  if (changed) save_list();
}

static void task(void *) {
  aria2::libraryInit();
  aria2::SessionConfig cfg;
  cfg.keepRunning = true;
  cfg.useSignalHandler = false;
  cfg.downloadEventCallback = on_event;
  aria2::KeyVals opts = {
      {"dir", DL},
      {"log", "-"},
      {"log-level", "warn"},
      {"quiet", "true"},
      {"file-allocation", "none"},
      {"disk-cache", "0"},
      {"max-concurrent-downloads", "2"},
      {"bt-max-peers", "8"},
      {"bt-max-open-files", "4"},
      {"enable-dht", "true"},
      {"enable-dht6", "false"},
      {"disable-ipv6", "true"},
      {"dht-file-path", std::string(HOME) + "/dht.dat"},
      {"bt-enable-lpd", "false"},
      {"enable-peer-exchange", "true"},
      {"listen-port", "6881"},
      {"dht-listen-port", "6881"},
      {"seed-time", SEED_FOREVER},
      {"seed-ratio", "1.0"},
      {"bt-seed-unverified", "true"},
      {"bt-save-metadata", "true"},
      {"save-session", SESSION},
      {"save-session-interval", "30"},
      {"auto-save-interval", "60"},
      {"summary-interval", "0"},
  };
  struct stat st;
  if (stat(SESSION, &st) == 0) opts.push_back({"input-file", SESSION});
  session = aria2::sessionNew(opts, cfg);
  if (!session) {
    Serial.println("[engine] aria2 did not start");
    vTaskDelete(nullptr);
  }
  bring_back();
  Serial.printf("[engine] aria2 up, %u torrents on the list\n", (unsigned)entries.size());

  uint32_t last = 0;
  for (;;) {
    if (stop_wanted) {
      // aria2 tells the trackers, writes the .aria2 files and, in sessionFinal,
      // session.txt. A tracker that does not answer gets 3 s, then it is forced.
      Serial.println("[engine] stopping");
      save_list();
      aria2::shutdown(session, false);
      const uint32_t t0 = millis();
      bool forced = false;
      while (aria2::run(session, aria2::RUN_ONCE) == 1) {
        if (!forced && millis() - t0 > 3000) {
          aria2::shutdown(session, true);
          forced = true;
        }
        if (millis() - t0 > 6000) break;
        vTaskDelay(1);
      }
      aria2::sessionFinal(session);
      session = nullptr;
      Serial.printf("[engine] stopped in %u ms\n", (unsigned)(millis() - t0));
      halted = true;
      vTaskDelete(nullptr);
    }
    for (;;) {
      Cmd c;
      {
        std::lock_guard<std::mutex> g(lock);
        if (cmds.empty()) break;
        c = std::move(cmds.front());
        cmds.pop_front();
      }
      carry_out(c);
      last = 0;  // publish at once
    }
    aria2::run(session, aria2::RUN_ONCE);
    if (!events.empty()) {
      auto evs = std::move(events);
      events.clear();
      for (auto &v : evs) handle(v);
      last = 0;
    }
    if (!later.empty()) run_later();
    if (last == 0 || millis() - last >= 1000) {
      last = millis();
      publish();
    }
    vTaskDelay(1);
  }
}

void begin() {
#ifdef RAM_DISK
  if (!card::mount("/sd") && ramfs::begin("/sd", RAM_DISK)) {
    sd = ram = true;
    mkdir("/sd", 0777);
    mkdir(DL, 0777);
    mkdir(TORRENTS, 0777);
    mkdir(HOME, 0777);
    Serial.printf("[engine] no SD card: a %u KB RAM disk instead\n", (unsigned)(RAM_DISK >> 10));
  } else
#endif
  if (sd || card::mount("/sd")) {
    sd = true;
    mkdir(DL, 0777);
    mkdir(TORRENTS, 0777);
    mkdir(HOME, 0777);
    Serial.printf("[engine] SD card: %llu MB, %llu MB free\n", card::total() >> 20,
                  (card::total() - card::used()) >> 20);
    // Downloads through FatFs itself, not the 32-bit VFS (big_file.h): files up
    // to 4 GiB - 1 on FAT32, and any size on exFAT.
    if (!a2big_mount("/sd", card::drive())) Serial.println("[engine] FatFs drive not found: files stop at 2 GB");
    load_list();
  } else {
    Serial.println("[engine] no SD card");
  }
  {
    std::lock_guard<std::mutex> g(lock);
    shared.sd = sd;
  }
  if (!sd) return;  // nowhere to download to
  // Allocations of 4 KB and up go to PSRAM; C++ objects all do (psram_new.cpp).
  heap_caps_malloc_extmem_enable(4096);
  running = true;
  xTaskCreatePinnedToCore(task, "aria2", ARIA2_STACK, nullptr, 2, nullptr, 0);
}

}  // namespace engine
