// See big_file.h.
#include "big_file.h"

#include <errno.h>
#include <stdint.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <mutex>
#include <string>

#include "esp_heap_caps.h"
#include "../../fatfs_exfat/ff.h"  // our build, with exFAT

namespace {

constexpr int SLOTS = 16;  // aria2 keeps bt-max-open-files open (the engine: 4)
FIL *slots[SLOTS];
std::mutex slots_lock;  // open and close; FatFs locks the volume for the rest
std::string prefix, drive;

// "/sd/downloads/a.iso" -> "0:/downloads/a.iso", or "" when not on the card.
std::string fat_path(const char *path) {
  if (prefix.empty() || !path) return "";
  const size_t n = prefix.size();
  if (strncmp(path, prefix.c_str(), n) != 0 || (path[n] != '/' && path[n] != 0)) return "";
  return drive + (path[n] ? path + n : "/");
}

int error_of(FRESULT r) {
  switch (r) {
    case FR_NO_FILE:
    case FR_NO_PATH: return ENOENT;
    case FR_EXIST: return EEXIST;
    case FR_DENIED:
    case FR_WRITE_PROTECTED: return EACCES;
    case FR_INVALID_NAME: return EINVAL;
    case FR_TOO_MANY_OPEN_FILES: return ENFILE;
    case FR_NOT_ENOUGH_CORE: return ENOMEM;
    default: return EIO;
  }
}

FIL *slot(int fd) {
  const int i = fd - A2BIG_FD0;
  if (i < 0 || i >= SLOTS || !slots[i]) {
    errno = EBADF;
    return nullptr;
  }
  return slots[i];
}

bool ours(int fd) { return fd >= A2BIG_FD0 && fd < A2BIG_FD0 + SLOTS; }

}  // namespace

static bool exfat = false;  // the card is exFAT: no 4 GiB limit

bool a2big_mount(const char *p, const char *d) {
  FF_DIR dir;  // ESP-IDF's name for FatFs' DIR
  const std::string root = std::string(d) + "/";
  if (f_opendir(&dir, root.c_str()) != FR_OK) return false;  // not that drive
#if FF_FS_EXFAT
  exfat = dir.obj.fs->fs_type == FS_EXFAT;
#endif
  f_closedir(&dir);
  prefix = p;
  drive = d;
  return true;
}

int64_t a2big_size_max() {
  if (prefix.empty()) return 0x7FFFFFFF;
  return exfat ? INT64_MAX : 0xFFFFFFFFLL;  // exFAT, or FAT32's 4 GiB - 1
}

int a2big_open(const char *path, int flags, int mode) {
  const std::string fp = fat_path(path);
  if (fp.empty()) return open(path, flags, mode);
  BYTE m = 0;
  switch (flags & O_ACCMODE) {
    case O_RDONLY: m = FA_READ; break;
    case O_WRONLY: m = FA_WRITE; break;
    default: m = FA_READ | FA_WRITE;
  }
  if ((flags & O_CREAT) && (flags & O_EXCL)) m |= FA_CREATE_NEW;
  else if ((flags & O_CREAT) && (flags & O_TRUNC)) m |= FA_CREATE_ALWAYS;
  else if (flags & O_CREAT) m |= FA_OPEN_ALWAYS;
  else m |= FA_OPEN_EXISTING;
  // Like the VFS's: in PSRAM (CONFIG_FATFS_ALLOC_PREFER_EXTRAM); the SD driver
  // copies through a DMA buffer.
  FIL *f = (FIL *)heap_caps_calloc(1, sizeof(FIL), MALLOC_CAP_SPIRAM);
  if (!f) f = (FIL *)calloc(1, sizeof(FIL));
  if (!f) {
    errno = ENOMEM;
    return -1;
  }
  FRESULT r = f_open(f, fp.c_str(), m);
  if (r == FR_OK && (flags & O_TRUNC) && !(m & FA_CREATE_ALWAYS)) r = f_truncate(f);
  if (r != FR_OK) {
    free(f);
    errno = error_of(r);
    return -1;
  }
  std::lock_guard<std::mutex> g(slots_lock);
  int i = 0;
  while (i < SLOTS && slots[i]) i++;
  if (i == SLOTS) {
    f_close(f);
    free(f);
    errno = EMFILE;
    return -1;
  }
  slots[i] = f;
  return A2BIG_FD0 + i;
}

int64_t a2big_lseek(int fd, int64_t offset, int whence) {
  if (!ours(fd)) {
    if (offset > 0x7FFFFFFF || offset < -0x7FFFFFFF) {
      errno = EOVERFLOW;
      return -1;
    }
    return lseek(fd, (off_t)offset, whence);
  }
  FIL *f = slot(fd);
  if (!f) return -1;
  int64_t pos = offset;
  if (whence == SEEK_CUR) pos += f_tell(f);
  else if (whence == SEEK_END) pos += f_size(f);
  else if (whence != SEEK_SET) {
    errno = EINVAL;
    return -1;
  }
  if (pos < 0) {
    errno = EINVAL;
    return -1;
  }
  if (pos > a2big_size_max()) {
    errno = EFBIG;
    return -1;
  }
  // Past the end of a writable file this grows it, as the VFS's lseek did.
  const FRESULT r = f_lseek(f, (FSIZE_t)pos);
  if (r != FR_OK) {
    errno = error_of(r);
    return -1;
  }
  if ((int64_t)f_tell(f) != pos) {  // could not grow it: the card is full
    errno = ENOSPC;
    return -1;
  }
  return pos;
}

ssize_t a2big_read(int fd, void *buf, size_t count) {
  if (!ours(fd)) return read(fd, buf, count);
  FIL *f = slot(fd);
  if (!f) return -1;
  UINT n = 0;
  const FRESULT r = f_read(f, buf, count, &n);
  if (r != FR_OK) {
    errno = error_of(r);
    return -1;
  }
  return n;
}

ssize_t a2big_write(int fd, const void *buf, size_t count) {
  if (!ours(fd)) return write(fd, buf, count);
  FIL *f = slot(fd);
  if (!f) return -1;
  UINT n = 0;
  const FRESULT r = f_write(f, buf, count, &n);
  if (r != FR_OK) {
    errno = error_of(r);
    return -1;
  }
  if (n == 0 && count > 0) {  // the card is full, or the file is at 4 GiB - 1
    errno = (int64_t)f_tell(f) >= a2big_size_max() ? EFBIG : ENOSPC;
    return -1;
  }
  return n;
}

int a2big_ftruncate(int fd, int64_t length) {
  if (!ours(fd)) {
    if (length > 0x7FFFFFFF) {
      errno = EOVERFLOW;
      return -1;
    }
    return ftruncate(fd, (off_t)length);
  }
  FIL *f = slot(fd);
  if (!f) return -1;
  if (length < 0 || length > a2big_size_max()) {
    errno = EINVAL;
    return -1;
  }
  const FSIZE_t keep = f_tell(f);
  FRESULT r;
  if ((FSIZE_t)length >= f_size(f)) {
    r = f_lseek(f, (FSIZE_t)length);  // grows it
    if (r == FR_OK && f_tell(f) != (FSIZE_t)length) {
      errno = ENOSPC;
      return -1;
    }
  } else {
    r = f_lseek(f, (FSIZE_t)length);
    if (r == FR_OK) r = f_truncate(f);
  }
  if (r == FR_OK) r = f_lseek(f, keep < f_size(f) ? keep : f_size(f));
  if (r != FR_OK) {
    errno = error_of(r);
    return -1;
  }
  return 0;
}

int a2big_close(int fd) {
  if (!ours(fd)) return close(fd);
  FIL *f = slot(fd);
  if (!f) return -1;
  const FRESULT r = f_close(f);
  free(f);
  {
    std::lock_guard<std::mutex> g(slots_lock);
    slots[fd - A2BIG_FD0] = nullptr;
  }
  if (r != FR_OK) {
    errno = error_of(r);
    return -1;
  }
  return 0;
}

int a2big_fsync(int fd) {
  if (!ours(fd)) return fsync(fd);
  FIL *f = slot(fd);
  if (!f) return -1;
  const FRESULT r = f_sync(f);
  if (r != FR_OK) {
    errno = error_of(r);
    return -1;
  }
  return 0;
}

int64_t a2big_size(const char *path) {
  const std::string fp = fat_path(path);
  if (fp.empty()) return -1;
  FILINFO fi;
  if (f_stat(fp.c_str(), &fi) != FR_OK || (fi.fattrib & AM_DIR)) return -1;
  return fi.fsize;
}
