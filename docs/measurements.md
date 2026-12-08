# Measurements

Measured on a Waveshare ESP32-S3-Touch-AMOLED-1.8 (ESP32-S3R8, 8 MB PSRAM,
16 MB flash), 64 GB exFAT microSD card, 2.4 GHz home Wi-Fi through a range
extender, Lisbon, December 2026. Firmware: ESPTorrent on aria2-embedded 0.1.0,
Arduino-ESP32 on ESP-IDF 5.5.5.

The dated baseline for comparing optimisations, with the raw data and how to
rerun it, is [benchmarks/2026-12-08-baseline.md](benchmarks/2026-12-08-baseline.md).
Every feature checked on the board and over the web, with what was found, is in
[benchmarks/2026-12-08-feature-tests.md](benchmarks/2026-12-08-feature-tests.md).

## Downloads

Test torrent: `debian-13.8.0-amd64-netinst.iso`, 758 MB, added as a magnet with
only the Debian tracker in it.

| | |
|---|---|
| Magnet to file list (metadata) | about 3 min |
| Speed, 6 peers | 170–300 KB/s sustained |
| Speed, 6 different peers after a restart | 65–95 KB/s |
| Speed while another torrent seeds to 7 peers | 45 KB/s, 1 peer (see *Sockets*) |
| Hard reset at 73 %, back downloading after | about 2 min, at the same progress less ≤ 60 s of data |
| SHA-256 of the finished ISO, copied off over Wi-Fi | matches Debian's published sum |

### What limits the speed

**Sockets.** The prebuilt Arduino-ESP32 libraries allow 16 lwIP sockets in
all. aria2 keeps up to 8 peers per torrent, plus its listening socket, DHT and
tracker connections; the web server needs a few more. With Sintel seeding to 7
peers, the Debian download got 1 peer and 45 KB/s. Stopping Sintel's seeding
gave Debian 6 peers and 170 KB/s within a minute. When the sockets run out the
web server's `accept()` fails (`error in accept (23)`, ENFILE) and the page
stops answering for a while.

**TCP window.** The same libraries set a 5,760-byte TCP receive window, so one
peer can send at most about 5.7 KB per round trip: 30–60 KB/s per peer on a
typical internet path. Speed grows with the number of peers, not with the
quality of one peer.

Both are build-time settings of ESP-IDF (`CONFIG_LWIP_MAX_SOCKETS`,
`CONFIG_LWIP_TCP_WND_DEFAULT`); changing them means rebuilding the framework
libraries.

### The library on its own

aria2-embedded's `examples/serial`, `ramdisk` build (no display, no web
server), same board and Wi-Fi, same magnet: file list 27 s after adding, then
138–162 KB/s until the 3 MB RAM disk filled and aria2 stopped with "disk full",
as expected.

## Getting files off the card

Over HTTP from the board to a computer on the same Wi-Fi (`/api/dl`, 30 s
samples of the 123 MB `Sintel.mp4`):

| | |
|---|---|
| With a torrent downloading | 363 KB/s |
| With the torrent paused | 395 KB/s |
| The whole 758 MB ISO, board seeding meanwhile | 384 KB/s average, 34 min |
| Range requests (resume) | yes, `206 Partial Content` |
| Cosmos Laundromat (220 MB), nothing downloading | 418 KB/s; all 843 pieces match the torrent's hashes |

## Other timings

| | |
|---|---|
| Seeding again: integrity check of a finished 123 MB torrent | ~80 s (~1.5 MB/s) |
| Eject SD card: engine stopped, files closed | 0.9 s |
| Quick settings opening | 250–280 ms |
| Wi-Fi lost, then back and downloading | under 30 s |

## Memory

| | internal RAM free | PSRAM free |
|---|---|---|
| Downloading, screen on, web page open | ~100 KB (lowest seen 72 KB) | ~6.0–6.7 MB of 8 MB |

## Screen

Full redraws of the whole 368×448 screen (`f` on the serial port), 10 frames
each. Normal updates redraw only what changed and are much cheaper.

| Screen | ms per full frame | fps |
|---|---|---|
| Home (speed graph, list) | 86 | 12 |
| One torrent | 82 | 12 |
| Meta | 53 | 19 |
| Standby clock | 44 | 23 |

Sending a frame to the display takes about 30–36 ms of that, alongside drawing.

## Firmware size

| | |
|---|---|
| ESPTorrent (`torrent` env) | 3.8 MB |
| aria2-embedded `examples/serial` | 3.0 MB |
