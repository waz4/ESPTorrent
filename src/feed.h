// RSS 2.0 and Atom feeds, read as they arrive: a small streaming XML reader
// that keeps one item at a time (each field capped), never the whole feed.
// Plain C++, no Arduino: tools/test/feed_test.cpp runs it on a computer.
//
// What an item gives: its title, an id (guid / Atom id), its link, its
// enclosure URL, and a magnet link where the feed has one (an enclosure or link
// that is a magnet, torznab's magneturl, EZTV's magnetURI).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <string>

namespace feed {

struct Item {
  std::string title, guid, link, enclosure, magnet;
  bool enclosure_torrent = false;  // the enclosure says application/x-bittorrent
  bool enclosure_other = false;    // it says some other type (audio/mpeg...)
};

class Parser {
 public:
  explicit Parser(std::function<void(const Item &)> on_item) : on_item_(std::move(on_item)) {}
  void feed(const char *p, size_t n);  // any size of piece, in order
  int items() const { return count_; }

 private:
  enum class St : uint8_t { Text, Lt, Tag, Bang, Comment, Cdata, Pi, Decl, Entity };
  void tag_done();
  void text_char(char c);
  void open(const std::string &name, bool self_closing);
  void close(const std::string &name);
  std::string attr(const char *key) const;

  std::function<void(const Item &)> on_item_;
  St st_ = St::Text;
  std::string tag_;     // a start or end tag's inside, "<" and ">" left out
  char quote_ = 0;      // inside an attribute value in tag_
  std::string bang_;    // after "<!": tells a comment from CDATA from a DOCTYPE
  int end_match_ = 0;   // how much of "-->", "]]>" or "?>" has been seen
  std::string ent_;     // an entity being read, after '&'
  Item cur_;
  bool in_item_ = false;
  std::string *field_ = nullptr;  // where the text goes
  std::string field_tag_;
  size_t field_cap_ = 0;
  int count_ = 0;
};

// The torrent an item points to: a magnet link, or the URL of a .torrent file.
// Empty if it has neither.
std::string target(const Item &it, bool &magnet);
// What marks an item as seen: its guid, else its link, else the torrent, else the title.
std::string id(const Item &it);

// Filters on the title, case-insensitive. A pattern is alternatives split by
// '|'; each matches anywhere in the title, '*' standing for any run of
// characters and '?' for one. "dune|foundation", "show*1080p".
bool match(const std::string &text, const std::string &pattern);
// Wanted: include empty or matching, and exclude empty or not matching.
bool wanted(const std::string &title, const std::string &include, const std::string &exclude);

uint64_t hash(const std::string &s);  // FNV-1a, for the list of items seen

}  // namespace feed
