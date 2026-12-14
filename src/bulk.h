// Every torrent at once: pausing what is running, resuming what is paused.
// Settings > Torrents on the board and the web page's Pause all use it.
#pragma once

#include "engine.h"

namespace bulk {

// Downloading, queued or fetching its file list. Seeding ones are left alone:
// Pause all is about downloads.
inline bool running(const engine::Torrent &t) {
  using engine::State;
  return t.state == State::Downloading || t.state == State::Waiting || t.state == State::Metadata;
}
// Paused by someone, not waiting for its files to be picked.
inline bool paused(const engine::Torrent &t) { return t.state == engine::State::Paused && !t.choosing; }

inline int count_running(const engine::Snapshot &s) {
  int n = 0;
  for (const engine::Torrent &t : s.list) n += running(t);
  return n;
}
inline int count_paused(const engine::Snapshot &s) {
  int n = 0;
  for (const engine::Torrent &t : s.list) n += paused(t);
  return n;
}

inline void pause_all(const engine::Snapshot &s) {
  for (const engine::Torrent &t : s.list)
    if (running(t)) engine::pause(t.gid);
}
inline void resume_all(const engine::Snapshot &s) {
  for (const engine::Torrent &t : s.list)
    if (paused(t)) engine::resume(t.gid);
}

}  // namespace bulk
