// A sparse RAM disk in PSRAM at /ram, for running aria2 on a board with no
// SD card. Files are kept in 16 KB chunks that are allocated on first write
// (reads of holes give zeros), up to a fixed total; past that, writes fail
// with ENOSPC. Nothing survives a reset.
#include "ramfs.h"

#include <errno.h>
#include <esp_heap_caps.h>
#include <esp_vfs.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>

#include <dirent.h>

#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace ramfs {

static constexpr size_t CHUNK = 16 * 1024;
static constexpr int RAM_FDS = 16;

struct File {
  std::map<uint32_t, uint8_t *> chunks;
  off_t size = 0;
};
struct Fd {
  File *f = nullptr;
  off_t pos = 0;
  int flags = 0;
};

static std::map<std::string, File *> files;
static std::set<std::string> dirs = {"/"};
static Fd fds[RAM_FDS];
static size_t cap = 0, used = 0;
static portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;  // for stats()
// aria2 is one task, but the web server reads (and lists) files from others.
static std::recursive_mutex mu;
#define LOCKED std::lock_guard<std::recursive_mutex> locked_(mu)

static std::string norm(const char *p) {
  std::string s = p && *p ? p : "/";
  while (s.size() > 1 && s.back() == '/') s.pop_back();
  return s;
}

static void free_file(File *f) {
  for (auto &c : f->chunks) heap_caps_free(c.second);
  used -= f->chunks.size() * CHUNK;
  delete f;
}

static void truncate_to(File *f, off_t len) {
  for (auto it = f->chunks.begin(); it != f->chunks.end();) {
    if ((off_t)it->first * (off_t)CHUNK >= len) {
      heap_caps_free(it->second);
      used -= CHUNK;
      it = f->chunks.erase(it);
    } else {
      ++it;
    }
  }
  // A kept chunk that straddles len: zero its tail so a later extend reads zeros.
  if (len % CHUNK) {
    auto it = f->chunks.find(len / CHUNK);
    if (it != f->chunks.end()) memset(it->second + len % CHUNK, 0, CHUNK - len % CHUNK);
  }
  f->size = len;
}

static int r_open(const char *path, int flags, int) {
  LOCKED;
  std::string p = norm(path);
  if (dirs.count(p)) return errno = EISDIR, -1;
  auto it = files.find(p);
  File *f;
  if (it == files.end()) {
    if (!(flags & O_CREAT)) return errno = ENOENT, -1;
    f = new File;
    files[p] = f;
  } else {
    if ((flags & O_CREAT) && (flags & O_EXCL)) return errno = EEXIST, -1;
    f = it->second;
    if (flags & O_TRUNC) truncate_to(f, 0);
  }
  for (int i = 0; i < RAM_FDS; i++) {
    if (!fds[i].f) {
      fds[i] = {f, 0, flags};
      return i;
    }
  }
  return errno = EMFILE, -1;
}

static Fd *get(int fd) {
  if (fd < 0 || fd >= RAM_FDS || !fds[fd].f) return errno = EBADF, nullptr;
  return &fds[fd];
}

static int r_close(int fd) {
  LOCKED;
  Fd *d = get(fd);
  if (!d) return -1;
  d->f = nullptr;
  return 0;
}

static ssize_t do_read(File *f, void *dst, size_t n, off_t off) {
  if (off >= f->size) return 0;
  if ((off_t)n > f->size - off) n = f->size - off;
  uint8_t *out = (uint8_t *)dst;
  size_t left = n;
  while (left) {
    uint32_t ci = off / CHUNK;
    size_t in = off % CHUNK, k = CHUNK - in < left ? CHUNK - in : left;
    auto it = f->chunks.find(ci);
    if (it == f->chunks.end()) memset(out, 0, k);
    else memcpy(out, it->second + in, k);
    out += k, off += k, left -= k;
  }
  return n;
}

static ssize_t do_write(File *f, const void *src, size_t n, off_t off) {
  const uint8_t *in = (const uint8_t *)src;
  size_t left = n;
  while (left) {
    uint32_t ci = off / CHUNK;
    size_t o = off % CHUNK, k = CHUNK - o < left ? CHUNK - o : left;
    auto it = f->chunks.find(ci);
    uint8_t *c;
    if (it == f->chunks.end()) {
      if (used + CHUNK > cap) break;
      c = (uint8_t *)heap_caps_calloc(1, CHUNK, MALLOC_CAP_SPIRAM);
      if (!c) break;
      portENTER_CRITICAL(&lock_);
      used += CHUNK;
      portEXIT_CRITICAL(&lock_);
      f->chunks[ci] = c;
    } else {
      c = it->second;
    }
    memcpy(c + o, in, k);
    in += k, off += k, left -= k;
  }
  if (off > f->size) f->size = off;
  if (left == n && n) return errno = ENOSPC, -1;
  return n - left;
}

static ssize_t r_read(int fd, void *dst, size_t n) {
  LOCKED;
  Fd *d = get(fd);
  if (!d) return -1;
  ssize_t r = do_read(d->f, dst, n, d->pos);
  if (r > 0) d->pos += r;
  return r;
}

static ssize_t r_write(int fd, const void *src, size_t n) {
  LOCKED;
  Fd *d = get(fd);
  if (!d) return -1;
  if (d->flags & O_APPEND) d->pos = d->f->size;
  ssize_t r = do_write(d->f, src, n, d->pos);
  if (r > 0) d->pos += r;
  return r;
}

static ssize_t r_pread(int fd, void *dst, size_t n, off_t off) {
  LOCKED;
  Fd *d = get(fd);
  return d ? do_read(d->f, dst, n, off) : -1;
}

static ssize_t r_pwrite(int fd, const void *src, size_t n, off_t off) {
  LOCKED;
  Fd *d = get(fd);
  return d ? do_write(d->f, src, n, off) : -1;
}

static off_t r_lseek(int fd, off_t off, int whence) {
  LOCKED;
  Fd *d = get(fd);
  if (!d) return -1;
  off_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? d->pos : d->f->size;
  if (base + off < 0) return errno = EINVAL, -1;
  return d->pos = base + off;
}

static void fill_stat(File *f, struct stat *st) {
  memset(st, 0, sizeof(*st));
  st->st_mode = S_IFREG | 0666;
  st->st_size = f->size;
  st->st_blksize = CHUNK;
}

static int r_fstat(int fd, struct stat *st) {
  LOCKED;
  Fd *d = get(fd);
  if (!d) return -1;
  fill_stat(d->f, st);
  return 0;
}

static int r_stat(const char *path, struct stat *st) {
  LOCKED;
  std::string p = norm(path);
  if (dirs.count(p)) {
    memset(st, 0, sizeof(*st));
    st->st_mode = S_IFDIR | 0777;
    return 0;
  }
  auto it = files.find(p);
  if (it == files.end()) return errno = ENOENT, -1;
  fill_stat(it->second, st);
  return 0;
}

static bool busy(File *f) {
  for (auto &d : fds)
    if (d.f == f) return true;
  return false;
}

static int r_unlink(const char *path) {
  LOCKED;
  auto it = files.find(norm(path));
  if (it == files.end()) return errno = ENOENT, -1;
  File *f = it->second;
  files.erase(it);
  if (!busy(f)) free_file(f);  // an open file leaks until reset; aria2 closes before unlinking
  return 0;
}

static int r_rename(const char *from, const char *to) {
  LOCKED;
  auto it = files.find(norm(from));
  if (it == files.end()) return errno = ENOENT, -1;
  File *f = it->second;
  files.erase(it);
  auto old = files.find(norm(to));
  if (old != files.end()) {
    if (!busy(old->second)) free_file(old->second);
    files.erase(old);
  }
  files[norm(to)] = f;
  return 0;
}

static int r_mkdir(const char *path, mode_t) {
  LOCKED;
  std::string p = norm(path);
  if (dirs.count(p) || files.count(p)) return errno = EEXIST, -1;
  dirs.insert(p);
  return 0;
}

static int r_rmdir(const char *path) {
  LOCKED; return dirs.erase(norm(path)) ? 0 : (errno = ENOENT, -1); }

static int r_ftruncate(int fd, off_t len) {
  LOCKED;
  Fd *d = get(fd);
  if (!d) return -1;
  if (len < d->f->size) truncate_to(d->f, len);
  else d->f->size = len;  // extending makes a hole
  return 0;
}

static int r_truncate(const char *path, off_t len) {
  LOCKED;
  auto it = files.find(norm(path));
  if (it == files.end()) return errno = ENOENT, -1;
  if (len < it->second->size) truncate_to(it->second, len);
  else it->second->size = len;
  return 0;
}

static int r_fsync(int) {
  LOCKED; return 0; }
static int r_access(const char *path, int) {
  LOCKED;
  std::string p = norm(path);
  return dirs.count(p) || files.count(p) ? 0 : (errno = ENOENT, -1);
}
static int r_utime(const char *path, const struct utimbuf *) {
  LOCKED; return r_access(path, 0); }

// ---- Listing a folder (the web page's file browser) ----

struct RDir {
  DIR base;  // first: the VFS fills in its index
  std::vector<std::pair<std::string, bool>> names;  // name, is a folder
  size_t at = 0;
  struct dirent ent;
};

static std::string parent_of(const std::string &p) {
  const size_t s = p.rfind('/');
  return s == 0 || s == std::string::npos ? "/" : p.substr(0, s);
}

static DIR *r_opendir(const char *path) {
  LOCKED;
  const std::string p = norm(path);
  if (!dirs.count(p)) return errno = ENOENT, nullptr;
  RDir *d = new RDir();
  for (const auto &x : dirs)
    if (x != "/" && x != p && parent_of(x) == p) d->names.push_back({x.substr(x.rfind('/') + 1), true});
  for (const auto &x : files)
    if (parent_of(x.first) == p) d->names.push_back({x.first.substr(x.first.rfind('/') + 1), false});
  return &d->base;
}

static struct dirent *r_readdir(DIR *pd) {
  RDir *d = (RDir *)pd;
  if (d->at >= d->names.size()) return nullptr;
  const auto &n = d->names[d->at++];
  memset(&d->ent, 0, sizeof d->ent);
  d->ent.d_type = n.second ? DT_DIR : DT_REG;
  strlcpy(d->ent.d_name, n.first.c_str(), sizeof d->ent.d_name);
  return &d->ent;
}

static int r_closedir(DIR *pd) {
  delete (RDir *)pd;
  return 0;
}

bool begin(const char *mount, size_t max_bytes) {
  cap = max_bytes;
  esp_vfs_t vfs = {};
  vfs.flags = ESP_VFS_FLAG_DEFAULT;
  vfs.open = r_open;
  vfs.close = r_close;
  vfs.read = r_read;
  vfs.write = r_write;
  vfs.pread = r_pread;
  vfs.pwrite = r_pwrite;
  vfs.lseek = r_lseek;
  vfs.fstat = r_fstat;
  vfs.stat = r_stat;
  vfs.unlink = r_unlink;
  vfs.rename = r_rename;
  vfs.mkdir = r_mkdir;
  vfs.rmdir = r_rmdir;
  vfs.ftruncate = r_ftruncate;
  vfs.truncate = r_truncate;
  vfs.fsync = r_fsync;
  vfs.access = r_access;
  vfs.utime = r_utime;
  vfs.opendir = r_opendir;
  vfs.readdir = r_readdir;
  vfs.closedir = r_closedir;
  return esp_vfs_register(mount, &vfs, nullptr) == ESP_OK;
}

size_t bytes_used() { return used; }
size_t bytes_cap() { return cap; }

}  // namespace ramfs
