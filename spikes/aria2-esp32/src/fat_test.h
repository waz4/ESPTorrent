// Serial "f": aria2 on FAT (see fat_test.cpp). Both run on the aria2 task.
#pragma once

#include <aria2/aria2.h>

namespace fat_test {
void start(aria2::Session *session);
void tick();
}
