// A sparse RAM disk in PSRAM, so aria2 can run with no SD card (see ramfs.cpp).
#pragma once

#include <stddef.h>

namespace ramfs {

bool begin(const char *mount, size_t max_bytes);  // paths under mount, e.g. "/ram/dl/x"
size_t bytes_used();
size_t bytes_cap();

}  // namespace ramfs
