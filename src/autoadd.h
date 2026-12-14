// Torrents that add themselves: a watch folder on the card, and RSS feeds.
//
// Watch folder: every 20 s the folder (/sd/watch by default) is looked at.
// A .torrent there moves to the torrents folder and is added; a .magnet or
// .txt file holding a magnet link is added. Either way the file is then
// renamed <name>.added, or <name>.bad if it could not be added. A file is
// taken once its size has stayed the same for one look, so one still being
// copied in is left alone.
//
// RSS: up to 8 feeds (RSS 2.0 or Atom, over HTTP or HTTPS), each with an
// optional include and exclude filter on the title (feed.h), are read every
// few minutes. A new item that passes, with a magnet link or a .torrent URL,
// is added once: the items added are remembered on the card
// (/sd/.esptorrent/autoadd-seen.txt, the last 1000). At most 5 a feed each
// time, so a new feed's backlog comes in a few at a time.
//
// Added torrents start at once with every file: no picker, and the screen is
// left as it is. The work runs in its own short-lived task (8 KB of stack),
// started when something is due; TLS keeps its buffers in PSRAM.
//
// The settings live in NVS (Preferences, namespace "autoadd") and are edited on
// the web page (/api/autoadd).
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "engine.h"

namespace autoadd {

struct Feed {
  std::string url, include, exclude;
};

constexpr uint16_t EVERY[] = {5, 15, 60, 360};  // minutes between feed reads
constexpr int MAX_FEEDS = 8;

struct Config {
  bool watch = false;
  std::string dir = "watch";  // under the card's root
  bool rss = false;
  uint8_t every = 1;          // EVERY: 15 min
  std::vector<Feed> feeds;
};

void begin();  // after storage::begin()
void tick();   // from loop(): starts the work when it is due

Config config();
// From the web page: checks, saves and applies. false with a reason if not.
bool set(const Config &c, std::string &err);
// "url\tinclude\texclude" lines into feeds; false with a reason if one is wrong.
bool parse_feeds(const std::string &text, std::vector<Feed> &out, std::string &err);
void check_now();
bool busy_now();          // a look is under way, or asked for
std::string last_line();  // the log's newest line ("" if none), for the board
// {"watch":..,"dir":..,"rss":..,"every":..,"feeds":[{"url","inc","exc","note"}],"busy":..,"log":[..]}
void json(std::string &out);

// From the screens' note handler (ui/nav.cpp), before it acts on a note: true
// if the note is about a torrent added here, which the screens then leave alone.
bool claim(const engine::Note &n);

}  // namespace autoadd
