# aria2 on the ESP32-S3 (feasibility spike)

A BitTorrent-only build of libaria2 (aria2 1.37.0+, pinned in `tools/fetch_aria2.sh`)
for the Waveshare ESP32-S3 Touch AMOLED 1.8. It is a separate PlatformIO project,
so the AC firmware in the repository root is not affected.

```sh
sh tools/fetch_aria2.sh          # aria2 into lib/aria2/upstream (git-ignored) + patches
pio run -t upload -t monitor
```

The harness (`src/main.cpp`) mounts the SD card at `/sd` (or, with no card, a
3 MB RAM disk in PSRAM at `/ram`, `src/ramfs.cpp`), joins Wi-Fi from the main
project's `include/secrets.h`, adds `/sd/test.torrent` (or a magnet link / path
typed over serial) and prints progress and heap use every 2 s. Type `q` to
stop aria2, `s` to send the screen over USB, `f` to run the FAT test (below),
`w <hex>` to watch for memory corruption (below).

The AMOLED shows the same numbers (`src/screen.cpp`: torrent, state, progress,
speeds, peers, storage, internal RAM and PSRAM with their minimums). It reuses
the main firmware's `board.cpp`, `display.cpp` and Inter fonts, with 16-line
render buffers (`DISPLAY_BUF_LINES`) instead of 112 to keep internal RAM.

`tools/screenshot.py` runs a test and saves the screen as PNGs (PlatformIO's
Python has pyserial):

```sh
~/.platformio/penv/bin/python -I tools/screenshot.py /dev/cu.usbmodem101 out "magnet:?..." 10 30 60
```

## What it took

- `lib/aria2/port/config.h`: a hand-written `config.h` (TLS, metalink, XML-RPC,
  WebSocket, zlib, SQLite, SFTP, async DNS, mmap and fallocate off; aria2's own
  SHA-1, ARC4 and bignum code on).
- `lib/aria2/port/esp_port.h` + `stubs.cc`: `getnameinfo` (numeric only),
  `gai_strerror`, `writev`, and failing stubs for `signal`, `execlp`, `daemon`.
- `lib/aria2/patches/0001-*.patch`: three upstream bugs that only show in a
  build without TLS or epoll, or where `int32_t` is `long`.
- `lib/aria2/patches/0002-*.patch`: DHT's 64 KB receive buffer off the stack
  (below).
- `lib/aria2/patches/0003-*.patch`, switched on in `port/config.h`: the SD
  card's FAT filesystem. Its `rename()` will not replace an existing file, and
  aria2 saves the session, the `.aria2` progress files and `dht.dat` by
  renaming a temporary file over the last one: each would be saved once and
  never again. `File::renameTo` now removes the old file first, as aria2's
  MinGW build does (not atomic: a reset in between leaves only the temporary
  file). And `" * : < > ? \ |`, which FAT refuses in names, are escaped as
  `%XX`, as aria2 does on Windows: "Film: Part 1" is written as
  "Film%3A Part 1".
- `lib/aria2/patches/0004-*.patch`: `run(RUN_ONCE)` returns after every
  pass. It kept looping while a command asked to run again at once, so a
  re-seed's integrity check (one piece per pass) held the caller's task for the
  whole check: no snapshots, no commands, for minutes.
- `lib/aria2/patches/0005-*.patch` + `port/big_file.cc`, switched on in
  `port/config.h` (`A2_BIG_FILES`): files up to 4 GiB - 1 on FAT32 (its own
  limit), and any size on exFAT with `lib/fatfs_exfat`.
  ESP-IDF's `off_t` is 32 bits, so its VFS (`open`, `lseek`, `stat`) stops a
  file at 2 GiB. The disk writer now opens, seeks, reads, writes, truncates and
  syncs downloads through FatFs directly (`f_open`, `f_lseek`, ... with 64-bit
  offsets), for paths under the prefix the app gives `a2big_mount()` ("/sd" on
  drive "0:"); everything else, and the RAM-disk build, opens files as before.
  `File::size()` asks FatFs too, and the "Too large file size" checks compare
  with `a2big_size_max()` (4 GiB - 1 on FAT32, none on exFAT) instead of `off_t`'s maximum.
  `addTorrent` also prints why aria2 refused a torrent on the serial port.
- `tools/gen_library_json.py`: the 354-file source list from upstream's
  `src/Makefile.am`.
- `src/psram_new.cpp`: every C++ `new` goes to PSRAM. Without it aria2's many
  small objects used up internal RAM (minimum free fell to 328 B) and the Wi-Fi
  driver crashed on failed allocations once peers connected.

## Measured on the board (no peers yet)

| | internal RAM | PSRAM |
|---|---|---|
| `libraryInit` + 32 KB task stack | ~34 KB | 0 |
| `sessionNew` (DHT on) | ~10 KB | ~32 KB |
| one magnet download waiting for metadata | ~4 KB | ~20 KB |

Flash: 2.18 MB of the 6.25 MB app partition. aria2 task stack peak: ~7 KB of 32 KB.

## With real peers (RAM disk, Debian 13.7 netinst magnet, 756 MB)

- Metadata in ~10 s from 6 peers, then pieces at 70–215 KB/s until the 3 MB
  RAM disk filled (aria2 then stops the download with "not enough disk space",
  error 9, as expected).
- Internal RAM stays at ~155 KB free with the display running; PSRAM at
  ~4–7 MB. Flash with the display: 3.19 MB.

**Fixed: DHT crashed the board within seconds of the first peers.**
`DHTInteractionCommand::execute()` keeps a 64 KB receive buffer on the stack,
and the aria2 task has 24 KB. The frame landed far below the stack, past
FreeRTOS's end-of-stack watchpoint (which only covers the stack's last bytes),
in the internal heap, and every DHT packet `recvfrom()` wrote, plus the call
frames after it, overwrote whatever lived there: lwIP's global mutex, the
Wi-Fi driver's callbacks. The stack's high-water mark never showed it, because
the frame skips the stack instead of filling it. `patches/0002` moves the
buffer to the heap (PSRAM). No other aria2 function keeps more than 4 KB on
the stack. With the fix: 90 s and 4 min runs with DHT on, no corruption.

`src/memwatch.cpp` is what found it: serial `w <hex>` with the address of
lwIP's `g_lwip_protect_mutex` (from `nm .pio/build/spike/firmware.elf`) puts a
hardware watchpoint on that mutex on both cores and checks the internal heap's
canaries every 5 ms. `tools/screenshot.py` types it before the magnet with
`BEFORE="w 3fca1b20"`.

## On FAT (serial `f`, `src/fat_test.cpp`)

With no SD card, the test mounts the flash's data partition as FAT at `/fat`
(ESP-IDF FatFs, the same driver as the SD card; `partitions.csv` is
`default_16MB.csv` with that partition marked `fat`), makes test torrents on
the board and checks, all passing:

- FatFs `rename()` over an existing file fails (`EEXIST`); with patch 0003 the
  session file is replaced on every save and no temporary file is left.
- A torrent named `a:b?c` holding `x*y|z.txt` is written as
  `a%3Ab%3Fc/x%2Ay%7Cz.txt`.
- **Limit: one file can be 2 GiB - 1 at most** through ESP-IDF's VFS,
  because `off_t` is 32 bits (FAT32's own limit is 4 GiB - 1). aria2 checks
  this itself when a torrent is added: a 2.5 GiB single-file torrent is
  refused ("Too large file size", `addTorrent` returns -1; for a magnet, the
  follow-up download after the file list fails the same way), while a 3 GiB
  torrent of two 1.5 GiB files is taken. Patch 0005 lifts it to 4 GiB - 1 on
  the SD card by bypassing the VFS (above); the ESPTorrent app's serial `G`
  test writes and reads back 4 KB at 2 GiB + 123 and at 3.5 GiB, and sees a
  3 GiB file taken and a 5 GiB one refused. Past 4 GiB needs exFAT, which the
  framework's prebuilt FatFs has switched off (`FF_FS_EXFAT 0`), so
  `lib/fatfs_exfat` rebuilds ESP-IDF v5.5.5's FatFs with it on (see its
  README); the ESPTorrent app mounts the card with it (`torrent/src/card.cpp`).
  On an exFAT card `G` also writes and reads back at 5 GiB, and a 5 GiB
  torrent is taken.

UTF-8 names and 255-character long names work (the core is built with FatFs
LFN and the UTF-8 API).
