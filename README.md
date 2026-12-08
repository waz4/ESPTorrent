<div align="center">

# ESPTorrent

**A real BitTorrent client on a microcontroller.**<br>
aria2, ported to the ESP32-S3, with a 1.8" AMOLED touch screen, a web page for your phone, and downloads straight to an SD card.

[![Platform](https://img.shields.io/badge/ESP32--S3-PlatformIO-c8f135?style=flat-square&labelColor=000)](#build-and-flash)
[![Engine](https://img.shields.io/badge/engine-aria2--embedded-c8f135?style=flat-square&labelColor=000)](https://github.com/<you>/aria2-embedded)
[![UI](https://img.shields.io/badge/UI-LVGL_9.6-c8f135?style=flat-square&labelColor=000)](src/ui)
[![License](https://img.shields.io/badge/license-GPL--3.0-c8f135?style=flat-square&labelColor=000)](LICENSE)

<img src="docs/media/board.png" alt="ESPTorrent's screens on the board: home with the speed graph, the torrent list, one torrent, choosing files, settings and standby" width="820">

</div>

No Raspberry Pi, no Linux, no NAS. One ESP32-S3 with 8 MB of PSRAM runs the
full aria2 BitTorrent engine (DHT, magnet links, trackers, seeding) and draws its
own UI at the same time. Paste a magnet link on your phone, pick the files you
want, and walk away. It keeps going on battery, comes back after a power cut,
and hands the finished files back to you over Wi-Fi.

> [!NOTE]
> Please use it for things you have the right to download and share: Linux ISOs,
> Creative Commons films, public datasets, Internet Archive torrents.

## Features

| On the board | On your phone or computer |
|---|---|
| Home screen with live download speed over a 46-second graph | Web page served by the board at `http://esptorrent.local` |
| Torrent list where each row *is* its progress bar | Paste a magnet anywhere, or drop a `.torrent` on the page |
| File picker: choose files and folders before downloading | Same list, details, file picker and actions as the board |
| Per-torrent pause, resume, seed, stop seeding, remove (with or without files) | Browse the SD card and download any file (with resume), or a whole folder as a streamed ZIP |
| Filters: Ongoing, Done, Stopped, New | Password sign-in; scan a QR code on the board to sign a phone in |
| Quick settings (swipe up): Wi-Fi, pause all, Night, Lock, brightness, speed limit | **Lockdown**: disable the touch screen, keys and power button until the password is typed again |
| Standby clock that dims and shifts against burn-in | Works offline on your LAN, no cloud, no account |

**Engine and storage**

- **aria2 1.37**, BitTorrent only: DHT, magnet links, trackers, seeding to a ratio, speed limits, queueing ("running at once").
- **Big files**: up to 4 GiB − 1 on FAT32 and **no limit on exFAT**. aria2's disk writer talks to FatFs directly with 64-bit offsets, past ESP-IDF's 32-bit `off_t`.
- **Survives restarts and power cuts**: the torrent list, aria2's session and `.aria2` progress files are saved; unfinished torrents come back at the same progress.
- **Battery aware** (AXP2101): level in the header, clean power-off at low battery with the engine saved first.
- **Wi-Fi setup hotspot**: with no network configured the board opens `ESPTorrent-XXXX` and a setup page; no reflashing to change networks.

## Screenshots

<table>
<tr>
<td width="68%"><img src="docs/media/web-desktop.png" alt="The web page on a computer"></td>
<td width="32%"><img src="docs/media/web-phone.png" alt="The web page on a phone"></td>
</tr>
<tr>
<td align="center"><sub>The web page on a computer: list on the left, add or details on the right</sub></td>
<td align="center"><sub>…and on a phone</sub></td>
</tr>
</table>

<!-- TODO before publishing: replace board.png (design mockups) with a photo of the
     real board and screen captures from it (serial "s", tools/screenshot.py), and
     add a 10-20 s GIF: paste magnet on phone -> board picks it up -> row fills lime. -->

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

All of it now lives in its own library, **[aria2-embedded](https://github.com/<you>/aria2-embedded)**:
the aria2 port (five small patches on a pinned upstream commit), the exFAT FatFs
and the torrent engine. This repository is the board: screens, web page, Wi-Fi,
power and the glue.

## How fast?

Measured on the board with a 758 MB Debian ISO, a 64 GB exFAT card and home
Wi-Fi ([all the numbers and how](docs/measurements.md)):

| | |
|---|---|
| Torrent download, 6 peers | **170–300 KB/s** sustained, about 45–75 min for the ISO |
| File from the board to a phone or computer | **~360–400 KB/s** over Wi-Fi, with resume |
| Power cut at 73 % | back downloading in ~2 min at the same progress |
| Screen | 12–23 fps for full redraws; normal updates redraw only what changed |
| Memory while downloading | ~100 KB internal RAM and ~6 MB of PSRAM free |
| Firmware | 3.8 MB of the 6.25 MB app partition |

It is not a seedbox. The ESP32's network stack, as built in the Arduino
libraries, has 16 sockets and a small TCP window, so speed comes from the number
of peers and tops out at a few hundred KB/s. It is for leaving a download
running on a shelf, or on battery, without a computer on.

## Hardware

| | |
|---|---|
| **Board** | [Waveshare ESP32-S3-Touch-AMOLED-1.8](https://www.waveshare.com/esp32-s3-touch-amoled-1.8.htm): ESP32-S3, 16 MB flash, 8 MB PSRAM, 368×448 AMOLED, touch, AXP2101, RTC, microSD slot |
| **Card** | Any microSD; exFAT recommended for files over 4 GB |
| **Battery** | Optional LiPo on the board's connector |
| **Also runs on** | Waveshare ESP32-S3-Touch-LCD-3.49 (172×640 IPS), build env `torrent_lcd349` |

## Build and flash

You need [PlatformIO](https://platformio.org/install) (CLI or the VS Code extension).

Clone this repository and the engine library side by side:

```bash
git clone https://github.com/<you>/ESPTorrent.git
```

```bash
git clone https://github.com/<you>/aria2-embedded.git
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
| `torrent_lcd349` | The ESP32-S3-Touch-LCD-3.49 |
| `torrent_ramdisk` | Testing with no SD card: a 3 MB RAM disk, small torrents only |

## First run

1. Insert a microSD card and power the board.
2. If it has no Wi-Fi yet, join the `ESPTorrent-XXXX` network shown on the screen and pick your network.
3. Open **Settings › Web page** on the board and scan the QR code, or go to `http://esptorrent.local`.
4. Paste a magnet link, choose the files, press **Start**.

Downloads go to `/downloads` on the card; `.torrent` files placed in `/torrents` show up under **Add › SD card**.

## Project layout

```
platformio.ini      the three builds
src/storage.*       mounts the SD card on this board's pins, starts the engine (aria2-embedded)
src/web.*           HTTP API and the web page's server
src/ui/             LVGL screens
src/hal/            board drivers: display, touch, keys, RTC (AMOLED 1.8 and LCD 3.49)
src/power*.cpp      battery, power-off, screen off, SD eject
web/index.html      the web page, embedded in the firmware
tools/              font/icon generators, mock_board.py, screenshot.py
design/             the screen designs (HTML mockups)
docs/               SD card test checklist, media
```

Working on the web page without a board:

```bash
python3 tools/mock_board.py web/index.html   # http://127.0.0.1:8378
```

## Roadmap

- [ ] Prebuilt firmware in Releases, flashable from the browser (ESP Web Tools)
- [ ] RSS / watch-folder auto-add
- [ ] Share the card over SMB or WebDAV
- [ ] More boards (generic ESP32-S3 + SPI display, headless build)
- [ ] 3D-printable case

Ideas and pull requests are welcome; see [CONTRIBUTING.md](CONTRIBUTING.md).

## Credits

- [aria2](https://github.com/aria2/aria2) by Tatsuhiro Tsujikawa and contributors, the engine that does the real work
- [LVGL](https://lvgl.io), [Arduino_GFX](https://github.com/moononournation/Arduino_GFX), [SensorLib](https://github.com/lewisxhe/SensorLib), FatFs by ChaN
- Fonts: [Inter](https://rsms.me/inter/), [JetBrains Mono](https://www.jetbrains.com/lp/mono/), [Doto](https://fonts.google.com/specimen/Doto); icons: [Lucide](https://lucide.dev)

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). The engine, aria2-embedded, is
GPL-2.0-or-later; the bundled libraries in `lib/` keep their own licenses.
