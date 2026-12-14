<div align="center">

# ESPTorrent

**A real BitTorrent client on a microcontroller.**<br>
aria2, ported to the ESP32-S3, with a 1.8" AMOLED touch screen, a web page for your phone, and downloads straight to an SD card.

[![Platform](https://img.shields.io/badge/ESP32--S3-PlatformIO-c8f135?style=flat-square&labelColor=000)](#build-and-flash)
[![Engine](https://img.shields.io/badge/engine-aria2--embedded-c8f135?style=flat-square&labelColor=000)](https://github.com/waz4/aria2-embedded)
[![UI](https://img.shields.io/badge/UI-LVGL_9.6-c8f135?style=flat-square&labelColor=000)](src/ui)
[![License](https://img.shields.io/badge/license-GPL--3.0-c8f135?style=flat-square&labelColor=000)](LICENSE)

<img src="docs/media/screens.png" alt="Six screens captured from the board: home with the torrent list, Settings › Torrents, seeding with the no-limit choice, auto-add, the standby clock, and the Power screen" width="820">

<sub>Captured from the board over USB, not mockups.</sub>

</div>

No Raspberry Pi, no Linux, no NAS. One ESP32-S3 with 8 MB of PSRAM runs the
full aria2 BitTorrent engine (DHT, magnet links, trackers, seeding) and draws its
own UI at the same time. Paste a magnet link on your phone, pick the files you
want, and walk away. It keeps going on battery, comes back after a power cut,
and hands the finished files back to you over Wi-Fi.

## Features

| On the board | On your phone or computer |
|---|---|
| Home screen with live download speed over a 46-second graph | Web page served by the board at `http://esptorrent.local` |
| Torrent list where each row *is* its progress bar | Paste a magnet anywhere, or drop a `.torrent` on the page |
| File picker: choose files and folders before downloading | Same list, details, file picker and actions as the board |
| Per-torrent pause, resume, seed, stop seeding, remove (with or without files) | Browse the SD card and download any file (with resume), or a whole folder as a streamed ZIP |
| Filters: Ongoing, Done, Stopped, New | Password sign-in; scan a QR code on the board to sign a phone in |
| **Settings › Torrents**: pause or resume all, speed limits and night mode, seeding, running at once, auto-add | The same settings, grouped the same way: Torrents, Board screen, Network, Security |
| Seeding to a ratio, or **with no limit** until you stop it | **Lockdown**: disable the touch screen, keys and power button until the password is typed again |
| **Settings › Web page**: sign-in QR code, address and password on one screen, no scrolling | While locked the board can't show, reset or hand out the password, or open its Wi-Fi setup |
| **Settings › Wi-Fi**: network, address, Tailscale, and changing networks | Works offline on your LAN, no cloud, no account |
| Standby clock that dims and shifts against burn-in; Lock and Power at the top of Settings | Optional **Tailscale**: the page from anywhere, torrents stay on the Wi-Fi |

**Engine and storage**

- **aria2 1.37**, BitTorrent only: DHT, magnet links, trackers, seeding to a ratio or with no limit, speed limits, queueing ("running at once").
- **Big files**: up to 4 GiB − 1 on FAT32 and **no limit on exFAT**. aria2's disk writer talks to FatFs directly with 64-bit offsets, past ESP-IDF's 32-bit `off_t`.
- **Survives restarts and power cuts**: the torrent list, aria2's session and `.aria2` progress files are saved; unfinished torrents come back at the same progress.
- **Battery aware** (AXP2101): level in the header, clean power-off at low battery with the engine saved first.
- **Wi-Fi setup hotspot**: **Settings › Wi-Fi › Change Wi-Fi** on the board opens `ESPTorrent-XXXX` and a setup page; no reflashing to change networks.
- **Auto-add**: a watch folder on the card, and RSS/Atom feeds with include/exclude filters ([below](#auto-add-watch-folder-and-rss)).

## Screenshots

<table>
<tr>
<td width="68%"><img src="docs/media/web-desktop.png" alt="The web page on a computer: the torrent list beside Settings, with Pause all and the speed limits"></td>
<td width="32%"><img src="docs/media/web-phone.png" alt="Settings on a phone: SD card space, Pause all, speed limits, slower at night and seeding with No limit"></td>
</tr>
<tr>
<td align="center"><sub>The web page on a computer: the list on the left; add, details or Settings on the right</sub></td>
<td align="center"><sub>Settings on a phone: pause all, limits, seeding</sub></td>
</tr>
</table>

<!-- TODO before publishing: a photo of the board, and a 10-20 s GIF:
     paste magnet on phone -> board picks it up -> row fills lime. -->

## How it fits

```
 phone / computer ──HTTP──▶ web.cpp ──commands──▶ engine.cpp ──▶ aria2 (own task, PSRAM)
                                ▲                     │                 │
 touch + keys ──▶ LVGL screens ─┘◀──── snapshot ──────┘                 ▼
                    (ui/)          (published 1×/s)            FatFs (FAT32 / exFAT) ▶ SD card
```

aria2 is only ever called from its own FreeRTOS task. The screens and the web
page send it commands and read a snapshot it publishes every second, so the UI
never waits on the network or the card.

### What it took to run aria2 on an ESP32

aria2 is a desktop C++ program of about 350 source files. Getting it onto a chip
with 512 KB of internal RAM meant:

- A hand-written `config.h`: no TLS, XML-RPC, WebSocket, zlib, SQLite or mmap; aria2's own SHA-1 and bignum code.
- **Every C++ `new` goes to PSRAM.** Without it aria2's many small objects drained internal RAM to 328 bytes free and the Wi-Fi driver crashed once peers connected.
- DHT's 64 KB receive buffer moved off the stack.
- FAT's `rename()` won't replace a file, so aria2's save-by-rename only ever saved once; names with `: ? * |` are escaped as on Windows.
- `run(RUN_ONCE)` really returns once, so a re-seed's integrity check no longer freezes the UI for minutes.
- A 64-bit file path through FatFs for files over 2 GiB, and FatFs rebuilt with exFAT on.

All of it now lives in its own library, **[aria2-embedded](https://github.com/waz4/aria2-embedded)**:
the aria2 port (five small patches on a pinned upstream commit), the exFAT FatFs
and the torrent engine. This repository is the board: screens, web page, Wi-Fi,
power and the glue.

## Hardware

| | |
|---|---|
| **Board** | [Waveshare ESP32-S3-Touch-AMOLED-1.8](https://www.waveshare.com/esp32-s3-touch-amoled-1.8.htm): ESP32-S3, 16 MB flash, 8 MB PSRAM, 368×448 AMOLED, touch, AXP2101, RTC, microSD slot |
| **Card** | Any microSD; exFAT recommended for files over 4 GB |
| **Battery** | Optional LiPo on the board's connector |
| **Also runs on** | Waveshare ESP32-S3-Touch-LCD-3.49 (172×640 IPS), build env `torrent_lcd349` |

## Flash from the browser

No toolchain needed: open **[waz4.github.io/ESPTorrent](https://waz4.github.io/ESPTorrent/)** in Chrome, Edge or Opera on a computer,
plug the board in over USB-C, pick your board and press **Connect & install**. It flashes the latest
[release](https://github.com/waz4/ESPTorrent/releases/latest) (built from a `v*` tag by
[`release.yml`](.github/workflows/release.yml)). Updating keeps the board's Wi-Fi and settings unless you choose to erase.
If no port shows up, hold **BOOT** while plugging the board in.

After flashing, set up Wi-Fi from the board itself (release builds have no `secrets.h`):

1. Put in a microSD card and reset the board. It starts on the home screen, not on any network yet.
2. Tap **+** › **Set up Wi-Fi** (or **Settings › Wi-Fi › Set up Wi-Fi**). The board opens its own network, `ESPTorrent-XXXX`, and shows a QR code to join it and its password.
3. Join it from your phone; the setup page opens on its own (or go to `http://192.168.4.1`). Pick your network and type its password: the board saves it and closes its own network.
4. Open **Settings › Web page** for the address, QR code and the web page's password (a new one after a clean flash), as in [First run](#first-run).

Each release also has the firmware as files: `esptorrent-<board>-<version>.bin`, one image to write at `0x0`
(`esptool --chip esp32s3 write-flash 0x0 esptorrent-amoled18-v….bin`), and a `-parts.zip` with the bootloader,
partition table, `boot_app0` and app at their own offsets (`0x0`, `0x8000`, `0xe000`, `0x10000`). The single image fills
`0x9000`–`0xe000` with blanks, so it also clears the saved Wi-Fi and settings; the parts and the web flasher don't.

## Build and flash

You need [PlatformIO](https://platformio.org/install) (CLI or the VS Code extension).

Clone this repository and the engine library side by side:

```bash
git clone https://github.com/waz4/ESPTorrent.git
```

```bash
git clone https://github.com/waz4/aria2-embedded.git
```

```bash
cd ESPTorrent
```

The first build fetches aria2 at its pinned commit and patches it, on its own.

Optional: put your Wi-Fi in `include/secrets.h` (otherwise set it up from the board's hotspot):

```bash
cp include/secrets.example.h include/secrets.h
```

Build, flash and open the serial monitor:

```bash
pio run -t upload -t monitor
```

| Environment | For |
|---|---|
| `torrent` | The AMOLED 1.8 board (default) |
| `torrent_fast` | The AMOLED 1.8 with ESP-IDF built from source: a 64 KB TCP window and 32 connections, about 2.5× the download speed. What the release ships for this board. Its first build compiles all of ESP-IDF, several minutes |
| `torrent_lcd349` | The ESP32-S3-Touch-LCD-3.49 |
| `torrent_ramdisk` | Testing with no SD card: a 3 MB RAM disk, small torrents only |

## First run

1. Insert a microSD card and power the board.
2. If it has no Wi-Fi yet, join the `ESPTorrent-XXXX` network shown on the screen and pick your network.
3. Open **Settings › Web page** on the board and scan the QR code, or go to `http://esptorrent.local`.
4. Paste a magnet link, choose the files, press **Start**.

Downloads go to `/downloads` on the card; `.torrent` files placed in `/torrents` show up under **Add › SD card**.

## Reaching it from anywhere: Tailscale

The board can join your [Tailscale](https://tailscale.com) tailnet, so its page
is reachable from your phone or laptop wherever the board is plugged in, behind
any router, with no port forwarding. It uses
[MicroLink](https://github.com/CamM2325/microlink), an unofficial
Tailscale-compatible client for the ESP32 (there is no official one), fetched
at a pinned release when you build.

**Only the page goes over the tailnet.** Torrents (peers, trackers, DHT) keep
using the Wi-Fi: aria2's sockets are bound to the Wi-Fi interface, the tunnel is
never the default route, and the tunnel only carries the web page (TCP port 80)
and ping between the board and other `100.64.0.0/10` addresses. The page asks
for the password over the tailnet too.

Setting it up:

1. In the [Tailscale admin console](https://login.tailscale.com/admin/settings/keys),
   **Settings › Keys › Generate auth key**. Make it **reusable** (not
   ephemeral), and give it a tag such as `tag:esptorrent` (define the tag in the
   policy first, see below). A tagged device's key does not expire.
2. On the board's page: **Settings › Tailscale**, paste the key, keep or change
   the name (`esptorrent`), type the page's password, **Save and turn on**.
   With no key, the page shows a login link instead: open it signed in to your
   tailnet (then turn off key expiry for the board in the admin console).
3. A few seconds later the page shows **Connected** and the board's address,
   `http://100.x.y.z/`. It is also on the board's **Settings › Wi-Fi**
   screen. Open it from any device on your tailnet. (MagicDNS names work too,
   e.g. `http://esptorrent/`, if MagicDNS is on.)

A policy that lets only you reach the board, and the board reach nothing
(Access controls in the admin console):

```jsonc
{
  "tagOwners": { "tag:esptorrent": ["autogroup:admin"] },
  "grants": [
    { "src": ["autogroup:admin"], "dst": ["tag:esptorrent"], "ip": ["tcp:80", "icmp:*"] }
  ]
}
```

The board enforces the policy it is sent as well. Turning Tailscale off on the
page stops it at once; a new key makes the board join again as a new device.
The key is kept on the board like the Wi-Fi password and is never shown or
logged. Builds pick the Madrid relay (DERP region 19) as home until a direct
path is found; another region is `-DTAILNET_DERP_REGION=<id>` in `platformio.ini`.

While it is on it takes the ESP32's internal RAM for one task's 12 KB stack
(its other three task stacks and its TLS sessions are in PSRAM), on top
of ~190 KB of flash. A key Tailscale
refuses is tried once: the page says so and the board waits for a new key.

## Auto-add: watch folder and RSS

Both are off until turned on, on the board in **Settings › Torrents › Auto-add** or in the web page's
**Settings › Auto-add**. The board turns each on and off and checks now; the folder's name and the feeds are
typed on the web page. What they add starts at once with
every file (no file picker), and the board's screen is left alone.

**Watch folder.** Every 20 s the board looks in `/watch` on the card (the name can be changed). Put in:

- a `.torrent` file: it is copied to `/torrents` and added;
- a `.magnet` or `.txt` file holding a magnet link: the link is added.

Each file is then renamed `<name>.added`, or `<name>.bad` if it could not be added (not a torrent, no magnet
link in it, already on the list). A file is only taken once its size has stayed the same between two looks,
so one still being copied is left alone.

**RSS feeds.** Up to 8 feeds, RSS 2.0 or Atom, over HTTP or HTTPS (checked against the usual root
certificates), read every 5 min, 15 min, 1 h or 6 h. An item is added when it has a magnet link (in the
link, the enclosure, torznab's `magneturl` or `magnetURI`) or a `.torrent` enclosure or link, which is
downloaded to `/torrents` first. Each feed can have filters on the item's title, case-insensitive:

| Filter | Matches |
|---|---|
| `bunny` | any title with "bunny" in it |
| `dune\|foundation` | either word (`\|` separates alternatives) |
| `show*1080p` | "show", then anything, then "1080p" (`?` is any one character) |

An empty include takes everything; an empty exclude drops nothing. Items added are remembered on the card
(`/.esptorrent/autoadd-seen.txt`, the last 1000), so each is added once. At most 5 come from one feed each
time, so adding a feed with a long backlog brings it in over a few reads. The page shows how each feed's last
read went and the last few things added; **Check now** reads everything at once.

The feed is read as it arrives, one item at a time, and never held whole; TLS keeps its buffers in PSRAM
(for everything on the board, set at boot), so the internal RAM stays for aria2. The reader and the filters have a test that runs on a computer:

```bash
c++ -std=c++17 -I src tools/test/feed_test.cpp src/feed.cpp -o /tmp/feed_test && /tmp/feed_test
```

## Project layout

```
platformio.ini      the three builds
src/storage.*       mounts the SD card on this board's pins, starts the engine (aria2-embedded)
src/web.*           HTTP API and the web page's server
src/tailnet.*       Tailscale (MicroLink, lib/microlink) and the guard that keeps torrents off it
src/autoadd.*       the watch folder and RSS feeds; src/feed.* reads the feeds
src/ui/             LVGL screens
src/hal/            board drivers: display, touch, keys, RTC (AMOLED 1.8 and LCD 3.49)
src/power*.cpp      battery, power-off, screen off, SD eject
web/index.html      the web page, embedded in the firmware
flasher/index.html  the browser flasher (ESP Web Tools), published to GitHub Pages with each release
tools/release/      packs a build into release images and builds the flasher site
tools/              font/icon generators, mock_board.py, screenshot.py
design/             the screen designs (HTML mockups)
docs/               measurements, dated benchmarks and test runs, known issues, SD card checklist, media
tools/bench/        scripts that log and summarise a download for the benchmarks
```

Working on the web page without a board:

```bash
python3 tools/mock_board.py web/index.html   # http://127.0.0.1:8378
```

## Benchmarks

How fast it is, measured on the AMOLED 1.8 board with an exFAT microSD card on
home 2.4 GHz Wi-Fi, downloading well-seeded public torrents. All the numbers and how they were taken are in
[docs/measurements.md](docs/measurements.md); the dated
[baseline](docs/benchmarks/2026-12-08-baseline.md) is what changes are compared against.
[v2.0.0 against v2.1.0](docs/benchmarks/2026-12-12-v2.1.0.md) compares the two
releases on a local test swarm, and why v2.1.0 is built with ESP-IDF from source.

| | |
|---|---|
| Download speed, public torrent, about 6 peers | **170–300 KB/s** sustained, roughly 0.6–1 GB an hour (measured 8 Dec 2026) |
| Download speed, 8 peers on the local network | **~1,070 KB/s**, 512 MB in 8 min (v2.0.0: ~410 KB/s, 21 min) |
| File from the board to a phone or computer | **~360–420 KB/s** over Wi-Fi, with resume |
| Seeding a finished torrent again | the files are hash-checked first, at ~1.5 MB/s |
| After a reset or power cut | downloading again in ~2 min, losing at most the last minute of progress |
| Screen | 12–23 fps for full redraws; normal updates redraw only what changed |
| Memory while downloading | ~100 KB internal RAM and ~6 MB of PSRAM free |
| Firmware | 4.0 MB of the 6.25 MB app partition |

It is not a seedbox. The ESP32's network stack, as built in the Arduino
libraries, has 16 sockets and a small TCP window, so speed comes from the number
of peers and tops out at a few hundred KB/s. It is for leaving a download
running on a shelf, or on battery, without a computer on.

## Known issues

What's known to go wrong and isn't fixed yet, with workarounds and fix ideas, is
tracked in [docs/known-issues.md](docs/known-issues.md). Add to it when you find
something.

## Credits

- [aria2](https://github.com/aria2/aria2) by Tatsuhiro Tsujikawa and contributors, the engine that does the real work
- [LVGL](https://lvgl.io), [Arduino_GFX](https://github.com/moononournation/Arduino_GFX), [SensorLib](https://github.com/lewisxhe/SensorLib), FatFs by ChaN
- Fonts: [Inter](https://rsms.me/inter/), [JetBrains Mono](https://www.jetbrains.com/lp/mono/), [Doto](https://fonts.google.com/specimen/Doto); icons: [Lucide](https://lucide.dev)

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). The engine, aria2-embedded, is
GPL-2.0-or-later; the bundled libraries in `lib/` keep their own licenses.
