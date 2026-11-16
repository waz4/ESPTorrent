// Files over 2 GiB on ESP-IDF (to 4 GiB - 1 on FAT32, any size on exFAT), for aria2's disk writer (a2io.h maps
// a2diskopen, a2lseek, a2read, a2write, a2ftruncate, a2fsync and a2close
// here; only AbstractDiskWriter uses those).
//
// ESP-IDF's off_t is 32 bits, so open()/lseek() through its VFS stop at 2 GiB,
// though FAT32 itself goes to 4 GiB - 1. Paths under the prefix given to
// a2big_mount() are opened with FatFs directly (64-bit offsets, its own
// descriptors from A2BIG_FD0 up); everything else goes to the plain calls.
// FatFs is thread-safe (FF_FS_REENTRANT), so the VFS can use the same card
// meanwhile, and so can other tasks (the web server's downloads): one
// descriptor is for one task at a time.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define A2BIG_FD0 0x4000

// Paths starting with prefix ("/sd") are on FatFs drive ("0:"). Until this is
// called, nothing goes to FatFs (the RAM-disk test build never calls it).
// False if drive is not a mounted FatFs volume (then nothing changes).
bool a2big_mount(const char *prefix, const char *drive);

int a2big_open(const char *path, int flags, int mode);
int64_t a2big_lseek(int fd, int64_t offset, int whence);
ssize_t a2big_read(int fd, void *buf, size_t count);
ssize_t a2big_write(int fd, const void *buf, size_t count);
int a2big_ftruncate(int fd, int64_t length);
int a2big_close(int fd);
int a2big_fsync(int fd);
// The size of a file under the prefix, or -1 (not under it, or no such file).
int64_t a2big_size(const char *path);
// The biggest file the card takes: none on exFAT, 4 GiB - 1 on FAT32, and
// 2 GiB - 1 before a2big_mount().
int64_t a2big_size_max();
