// The feed reader and the filters (src/feed.*), on a computer:
//   c++ -std=c++17 -Wall -I src tools/test/feed_test.cpp src/feed.cpp -o /tmp/feed_test && /tmp/feed_test
// Each feed is also fed one byte at a time, as a slow network would.
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "feed.h"

static int failed = 0;
#define CHECK(c)                                                  \
  do {                                                            \
    if (!(c)) {                                                   \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);         \
      failed++;                                                   \
    }                                                             \
  } while (0)

static std::vector<feed::Item> parse(const std::string &xml, size_t piece) {
  std::vector<feed::Item> out;
  feed::Parser p([&](const feed::Item &it) { out.push_back(it); });
  for (size_t i = 0; i < xml.size(); i += piece) p.feed(xml.data() + i, std::min(piece, xml.size() - i));
  return out;
}

static std::vector<feed::Item> both(const std::string &xml) {
  auto a = parse(xml, xml.size()), b = parse(xml, 1), c = parse(xml, 7);
  CHECK(a.size() == b.size() && a.size() == c.size());
  for (size_t i = 0; i < a.size() && i < b.size() && i < c.size(); i++) {
    CHECK(a[i].title == b[i].title && a[i].title == c[i].title);
    CHECK(a[i].guid == b[i].guid && a[i].link == b[i].link && a[i].enclosure == b[i].enclosure);
    CHECK(a[i].magnet == b[i].magnet && a[i].magnet == c[i].magnet);
  }
  return a;
}

int main() {
  // RSS 2.0: an enclosure .torrent, a magnet link, CDATA, entities, a comment, a podcast item.
  const std::string rss = R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE rss>
<rss version="2.0" xmlns:torznab="http://torznab.com/schemas/2015/feed">
<channel><title>Channel title, not an item</title><link>https://example.org/</link>
<!-- a comment with <item> in it -->
<item>
  <title>Big Buck Bunny 1080p &amp; extras</title>
  <guid isPermaLink="false">bbb-1080</guid>
  <link>https://example.org/bbb</link>
  <enclosure url="https://example.org/dl/bbb.torrent?a=1&amp;b=2" length="1234" type="application/x-bittorrent" />
</item>
<item>
  <title><![CDATA[Sintel <4K> ]]]></title>
  <link>
    magnet:?xt=urn:btih:08ada5a7a6183aae1e09d831df6748d566095a10&amp;dn=Sintel
  </link>
</item>
<item><title>Podcast episode</title><enclosure url="https://example.org/ep.mp3" type="audio/mpeg"/></item>
<item><title>Torznab &#233;l&#xE8;ve</title><guid>tz-1</guid><link>https://idx.example/details/1</link>
  <torznab:attr name="seeders" value="3"/>
  <torznab:attr name="magneturl" value="magnet:?xt=urn:btih:abc&amp;tr=udp%3A%2F%2Ft"/>
</item>
<item><title>EZTV style</title><torrent:magnetURI><![CDATA[magnet:?xt=urn:btih:def]]></torrent:magnetURI></item>
</channel></rss>)";
  auto it = both(rss);
  CHECK(it.size() == 5);
  if (it.size() == 5) {
    bool m;
    CHECK(it[0].title == "Big Buck Bunny 1080p & extras");
    CHECK(it[0].guid == "bbb-1080");
    CHECK(feed::target(it[0], m) == "https://example.org/dl/bbb.torrent?a=1&b=2" && !m);
    CHECK(feed::id(it[0]) == "bbb-1080");
    CHECK(it[1].title == "Sintel <4K> ]");
    CHECK(feed::target(it[1], m) == "magnet:?xt=urn:btih:08ada5a7a6183aae1e09d831df6748d566095a10&dn=Sintel" && m);
    CHECK(feed::id(it[1]) == it[1].link);
    CHECK(feed::target(it[2], m).empty());  // an mp3 is not a torrent
    CHECK(it[3].title == "Torznab \xC3\xA9l\xC3\xA8ve");
    CHECK(feed::target(it[3], m) == "magnet:?xt=urn:btih:abc&tr=udp%3A%2F%2Ft" && m);
    CHECK(feed::target(it[4], m) == "magnet:?xt=urn:btih:def" && m);
    CHECK(feed::id(it[4]) == "magnet:?xt=urn:btih:def");
  }

  // Atom: link elements, rel="enclosure", an id.
  const std::string atom = R"(<?xml version="1.0"?><feed xmlns="http://www.w3.org/2005/Atom">
<title>Atom feed</title><link href="https://example.org/"/>
<entry><title type="text">Tears of Steel</title><id>urn:uuid:1</id>
 <link rel="alternate" href="https://example.org/tos"/>
 <link rel="enclosure" type="application/x-bittorrent" href="https://example.org/tos.torrent"/>
</entry>
<entry><title>Elephants Dream</title><id>urn:uuid:2</id><link href='magnet:?xt=urn:btih:ed'/></entry>
</feed>)";
  it = both(atom);
  CHECK(it.size() == 2);
  if (it.size() == 2) {
    bool m;
    CHECK(it[0].link == "https://example.org/tos");
    CHECK(feed::target(it[0], m) == "https://example.org/tos.torrent" && !m);
    CHECK(feed::id(it[0]) == "urn:uuid:1");
    CHECK(feed::target(it[1], m) == "magnet:?xt=urn:btih:ed" && m);
  }

  // A link to a .torrent with no enclosure; a lone '&'; a field longer than its cap.
  it = both("<rss><channel><item><title>A & B</title><link>http://x.org/f.torrent</link></item>"
            "<item><title>" + std::string(1000, 'x') + "</title></item></channel></rss>");
  CHECK(it.size() == 2);
  if (it.size() == 2) {
    bool m;
    CHECK(it[0].title == "A & B");
    CHECK(feed::target(it[0], m) == "http://x.org/f.torrent" && !m);
    CHECK(it[1].title.size() == 300);
  }

  // Filters.
  CHECK(feed::match("Big Buck Bunny 1080p", "bunny"));
  CHECK(feed::match("Big Buck Bunny 1080p", "BUCK*1080P"));
  CHECK(!feed::match("Big Buck Bunny 720p", "buck*1080p"));
  CHECK(feed::match("Big Buck Bunny 720p", "dune | bunny"));
  CHECK(feed::match("S01E02", "s01e0?"));
  CHECK(!feed::match("S01E12", "s01e0?"));
  CHECK(!feed::match("anything", ""));
  CHECK(feed::wanted("Show S01E01 1080p", "", ""));
  CHECK(feed::wanted("Show S01E01 1080p", "show*1080p", "720p|cam"));
  CHECK(!feed::wanted("Show S01E01 720p", "show", "720p|cam"));
  CHECK(!feed::wanted("Other 1080p", "show", ""));
  CHECK(feed::wanted("Other", " | ", ""));
  CHECK(feed::hash("a") != feed::hash("b"));

  if (failed) printf("%d failed\n", failed);
  else printf("all passed\n");
  return failed ? 1 : 0;
}
