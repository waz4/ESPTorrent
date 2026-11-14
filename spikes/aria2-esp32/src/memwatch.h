// Debug aid for the DHT memory corruption: see memwatch.cpp.
#pragma once

#include <stdint.h>

namespace memwatch {
bool arm(uintptr_t addr_of_g_lwip_protect_mutex);
}
