#include "feed.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

namespace feed {

static constexpr size_t TAG_CAP = 8192;  // a start tag with its attributes (long magnet links)

static bool starts_i(const std::string &s, const char *p) {
  for (size_t i = 0; p[i]; i++)
    if (i >= s.size() || tolower((unsigned char)s[i]) != tolower((unsigned char)p[i])) return false;
  return true;
}

static bool has_i(const std::string &s, const char *p) {
  const size_t n = strlen(p);
  for (size_t i = 0; i + n <= s.size(); i++)
    if (strncasecmp(s.c_str() + i, p, n) == 0) return true;
  return false;
}

static void trim(std::string &s) {
  size_t a = 0, b = s.size();
  while (a < b && isspace((unsigned char)s[a])) a++;
  while (b > a && isspace((unsigned char)s[b - 1])) b--;
  if (a || b != s.size()) s = s.substr(a, b - a);
}

static void put_utf8(std::string &o, unsigned long c) {
  if (c < 0x80) o += (char)c;
  else if (c < 0x800) {
    o += (char)(0xC0 | (c >> 6));
    o += (char)(0x80 | (c & 0x3F));
  } else if (c < 0x10000) {
    o += (char)(0xE0 | (c >> 12));
    o += (char)(0x80 | ((c >> 6) & 0x3F));
    o += (char)(0x80 | (c & 0x3F));
  } else if (c < 0x110000) {
    o += (char)(0xF0 | (c >> 18));
    o += (char)(0x80 | ((c >> 12) & 0x3F));
    o += (char)(0x80 | ((c >> 6) & 0x3F));
    o += (char)(0x80 | (c & 0x3F));
  }
}

// "amp", "#38", "#x26": false if it is not one we know.
static bool entity(const std::string &e, std::string &o) {
  if (e == "amp") o += '&';
  else if (e == "lt") o += '<';
  else if (e == "gt") o += '>';
  else if (e == "quot") o += '"';
  else if (e == "apos") o += '\'';
  else if (e.size() > 1 && e[0] == '#') {
    char *end;
    const bool hex = e[1] == 'x' || e[1] == 'X';
    const unsigned long c = strtoul(e.c_str() + (hex ? 2 : 1), &end, hex ? 16 : 10);
    if (*end || !c) return false;
    put_utf8(o, c);
  } else return false;
  return true;
}

static std::string decode(const std::string &s) {
  std::string o;
  o.reserve(s.size());
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '&') {
      const size_t semi = s.find(';', i + 1);
      if (semi != std::string::npos && semi - i <= 10 && entity(s.substr(i + 1, semi - i - 1), o)) {
        i = semi;
        continue;
      }
    }
    o += s[i];
  }
  return o;
}

// "dc:title" -> "title", lower case.
static std::string local(const std::string &name) {
  const size_t c = name.rfind(':');
  std::string o = c == std::string::npos ? name : name.substr(c + 1);
  for (char &ch : o) ch = tolower((unsigned char)ch);
  return o;
}

// ---- The reader ----------------------------------------------------------------

void Parser::feed(const char *p, size_t n) {
  for (size_t i = 0; i < n; i++) {
    const char c = p[i];
    switch (st_) {
      case St::Text:
        if (c == '<') st_ = St::Lt;
        else if (c == '&' && field_) {
          ent_.clear();
          st_ = St::Entity;
        } else text_char(c);
        break;
      case St::Entity:
        if (c == ';') {
          std::string o;
          if (!entity(ent_, o)) o = "&" + ent_ + ";";
          for (char ch : o) text_char(ch);
          st_ = St::Text;
        } else if (ent_.size() < 10 && (isalnum((unsigned char)c) || c == '#')) {
          ent_ += c;
        } else {  // a lone '&': keep it as it was, and read c again as text
          text_char('&');
          for (char ch : ent_) text_char(ch);
          st_ = St::Text;
          i--;
        }
        break;
      case St::Lt:
        if (c == '!') {
          bang_.clear();
          st_ = St::Bang;
        } else if (c == '?') {
          end_match_ = 0;
          st_ = St::Pi;
        } else {
          tag_.assign(1, c);
          quote_ = 0;
          st_ = St::Tag;
          if (c == '>') {  // "<>": nothing
            tag_.clear();
            st_ = St::Text;
          }
        }
        break;
      case St::Tag:
        if (quote_) {
          if (c == quote_) quote_ = 0;
        } else if (c == '"' || c == '\'') {
          quote_ = c;
        } else if (c == '>') {
          tag_done();
          st_ = St::Text;
          break;
        }
        if (tag_.size() < TAG_CAP) tag_ += c;
        break;
      case St::Bang:
        bang_ += c;
        if (bang_ == "--") {
          end_match_ = 0;
          st_ = St::Comment;
        } else if (bang_ == "[CDATA[") {
          end_match_ = 0;
          st_ = St::Cdata;
        } else if (c == '>') {
          st_ = St::Text;
        } else if (strncmp("--", bang_.c_str(), bang_.size()) && strncmp("[CDATA[", bang_.c_str(), bang_.size())) {
          st_ = St::Decl;  // <!DOCTYPE ...>
        }
        break;
      case St::Comment:
        if (c == '-') {
          if (end_match_ < 2) end_match_++;
        } else if (c == '>' && end_match_ == 2) {
          st_ = St::Text;
        } else end_match_ = 0;
        break;
      case St::Cdata:
        if (c == ']') {
          if (end_match_ < 2) end_match_++;
          else text_char(']');  // "]]]": the first is text
        } else if (c == '>' && end_match_ == 2) {
          st_ = St::Text;
        } else {
          for (; end_match_; end_match_--) text_char(']');
          text_char(c);
        }
        break;
      case St::Pi:
        if (c == '?') end_match_ = 1;
        else if (c == '>' && end_match_) st_ = St::Text;
        else end_match_ = 0;
        break;
      case St::Decl:
        if (c == '>') st_ = St::Text;
        break;
    }
  }
}

void Parser::text_char(char c) {
  if (field_ && field_->size() < field_cap_) *field_ += c;
}

std::string Parser::attr(const char *key) const {
  // tag_ is "name a='1' b=\"2\" /"
  const size_t kl = strlen(key);
  size_t i = 0;
  while (i < tag_.size() && !isspace((unsigned char)tag_[i]) && tag_[i] != '/') i++;
  while (i < tag_.size()) {
    while (i < tag_.size() && (isspace((unsigned char)tag_[i]) || tag_[i] == '/')) i++;
    const size_t ns = i;
    while (i < tag_.size() && tag_[i] != '=' && !isspace((unsigned char)tag_[i]) && tag_[i] != '/') i++;
    const size_t ne = i;
    while (i < tag_.size() && isspace((unsigned char)tag_[i])) i++;
    if (i >= tag_.size() || tag_[i] != '=') continue;
    i++;
    while (i < tag_.size() && isspace((unsigned char)tag_[i])) i++;
    std::string v;
    if (i < tag_.size() && (tag_[i] == '"' || tag_[i] == '\'')) {
      const char q = tag_[i++];
      const size_t e = tag_.find(q, i);
      v = tag_.substr(i, e == std::string::npos ? std::string::npos : e - i);
      i = e == std::string::npos ? tag_.size() : e + 1;
    } else {
      const size_t vs = i;
      while (i < tag_.size() && !isspace((unsigned char)tag_[i])) i++;
      v = tag_.substr(vs, i - vs);
    }
    if (ne - ns == kl && strncasecmp(tag_.c_str() + ns, key, kl) == 0) return decode(v);
  }
  return "";
}

void Parser::tag_done() {
  if (tag_.empty()) return;
  if (tag_[0] == '/') {
    size_t e = 1;
    while (e < tag_.size() && !isspace((unsigned char)tag_[e])) e++;
    close(local(tag_.substr(1, e - 1)));
    return;
  }
  const bool self = tag_.back() == '/';
  size_t e = 0;
  while (e < tag_.size() && !isspace((unsigned char)tag_[e]) && tag_[e] != '/') e++;
  const std::string name = local(tag_.substr(0, e));
  open(name, self);
  if (self) close(name);
}

void Parser::open(const std::string &name, bool self) {
  if (name == "item" || name == "entry") {
    cur_ = Item();
    in_item_ = true;
    field_ = nullptr;
    return;
  }
  if (!in_item_ || field_) return;  // text of an element we keep: nothing nested in it counts
  auto take = [&](std::string &dst, size_t cap) {
    if (!dst.empty()) return;  // the first one counts
    field_ = &dst;
    field_tag_ = name;
    field_cap_ = cap;
  };
  if (name == "title") take(cur_.title, 300);
  else if (name == "guid" || name == "id") take(cur_.guid, 600);
  else if (name == "magneturi") take(cur_.magnet, 4096);
  else if (name == "link") {
    const std::string href = attr("href");
    if (href.empty()) {
      if (!self) take(cur_.link, 4096);
      return;
    }
    // Atom: <link rel="enclosure" type="application/x-bittorrent" href="..."/>
    if (starts_i(href, "magnet:")) {
      if (cur_.magnet.empty()) cur_.magnet = href;
    } else if (attr("rel") == "enclosure") {
      const std::string type = attr("type");
      const bool tor = has_i(type, "bittorrent");
      if (cur_.enclosure.empty() || (tor && !cur_.enclosure_torrent)) {
        cur_.enclosure = href;
        cur_.enclosure_torrent = tor;
        cur_.enclosure_other = !tor && !type.empty();
      }
    } else if (cur_.link.empty()) {
      cur_.link = href;
    }
  } else if (name == "enclosure") {
    const std::string url = attr("url"), type = attr("type");
    const bool tor = has_i(type, "bittorrent");
    if (starts_i(url, "magnet:")) {
      if (cur_.magnet.empty()) cur_.magnet = url;
    } else if (!url.empty() && (cur_.enclosure.empty() || (tor && !cur_.enclosure_torrent))) {
      cur_.enclosure = url;
      cur_.enclosure_torrent = tor;
      cur_.enclosure_other = !tor && !type.empty();
    }
  } else if (name == "attr") {  // torznab:attr name="magneturl" value="magnet:?..."
    if (attr("name") == "magneturl" && cur_.magnet.empty()) cur_.magnet = attr("value");
  }
}

void Parser::close(const std::string &name) {
  if (field_ && name == field_tag_) {
    trim(*field_);
    field_ = nullptr;
    return;
  }
  if ((name == "item" || name == "entry") && in_item_) {
    field_ = nullptr;
    in_item_ = false;
    trim(cur_.link);
    trim(cur_.magnet);
    count_++;
    if (on_item_) on_item_(cur_);
  }
}

// ---- What an item is for --------------------------------------------------------

std::string target(const Item &it, bool &magnet) {
  magnet = true;
  for (const std::string *s : {&it.magnet, &it.enclosure, &it.link, &it.guid})
    if (starts_i(*s, "magnet:?")) return *s;
  magnet = false;
  auto web = [](const std::string &s) { return starts_i(s, "http://") || starts_i(s, "https://"); };
  if (web(it.enclosure) && (it.enclosure_torrent || !it.enclosure_other || has_i(it.enclosure, ".torrent")))
    return it.enclosure;
  if (web(it.link) && has_i(it.link, ".torrent")) return it.link;
  return "";
}

std::string id(const Item &it) {
  if (!it.guid.empty()) return it.guid;
  if (!it.link.empty()) return it.link;
  bool m;
  const std::string t = target(it, m);
  return t.empty() ? it.title : t;
}

// ---- Filters ----------------------------------------------------------------------

// The whole of s against p, '*' and '?' wild, case-insensitive.
static bool glob(const char *s, const char *p) {
  const char *star = nullptr, *back = nullptr;
  while (*s) {
    if (*p == '*') {
      star = p++;
      back = s;
    } else if (*p == '?' || (*p && tolower((unsigned char)*p) == tolower((unsigned char)*s))) {
      p++;
      s++;
    } else if (star) {
      p = star + 1;
      s = ++back;
    } else return false;
  }
  while (*p == '*') p++;
  return !*p;
}

bool match(const std::string &text, const std::string &pattern) {
  size_t p = 0;
  while (p <= pattern.size()) {
    size_t bar = pattern.find('|', p);
    if (bar == std::string::npos) bar = pattern.size();
    std::string alt = pattern.substr(p, bar - p);
    trim(alt);
    if (!alt.empty() && glob(text.c_str(), ("*" + alt + "*").c_str())) return true;
    p = bar + 1;
  }
  return false;
}

static bool blank(const std::string &pattern) {
  for (char c : pattern)
    if (!isspace((unsigned char)c) && c != '|') return false;
  return true;
}

bool wanted(const std::string &title, const std::string &include, const std::string &exclude) {
  if (!blank(include) && !match(title, include)) return false;
  return blank(exclude) || !match(title, exclude);
}

uint64_t hash(const std::string &s) {
  uint64_t h = 0xcbf29ce484222325ULL;
  for (unsigned char c : s) {
    h ^= c;
    h *= 0x100000001b3ULL;
  }
  return h;
}

}  // namespace feed
