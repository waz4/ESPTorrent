# Feature tests, 8 December 2026

Run on the board in the [baseline](2026-12-08-baseline.md) setup (same board,
64 GB exFAT card, Wi-Fi), after the baseline download. Board actions were sent
over USB serial (`t`/`d` taps and drags, `P`/`K` keys, the screen numbers) and
checked with a screen capture after each one; web actions went through the API
with `curl`. Firmware: ESPTorrent-board with the fixes listed at the end.

## On the board

| Feature | Result |
|---|---|
| Quick settings, swipe up | Opens in 250–280 ms |
| Night tile | On ("Half, 0–7 h") and off |
| Brightness | Set to 55 % from the slider |
| Download limit pills | 3 MB picked on the board, seen by `/api/state` (`down: 1`) |
| Pause all / Resume all | Pauses and resumes the running download |
| Lock tile, then BOOT | Locked (touch off), BOOT turned the screen on and went to the list |
| PWR key | Screen off, then on |
| List filters | Done shows 2, Stopped shows "Nothing stopped" |
| Add › From the SD card | Lists `/sd/torrents`, marks one already on the list, opens the picker for another |
| File picker | Unticking a file is kept (`/api/files`: `sel: false`) |
| Wi-Fi dropped (`w`) | Back on its own within 30 s; the download carried on, 15 peers |
| Power › Restart | Asks first; back up in seconds, download resumed |
| Power › Eject SD card | Asks first; engine stopped in 929 ms, "Card ejected"; uploads refused with 503; card back after Restart |
| Power › Power off | Asks first; switched off on USB power too (USB port and web page gone) |
| Wi-Fi setup hotspot | `ESPTorrent-XXXX` up at 192.168.4.1 with QR code and password, while still downloading on the home network; closed on Back |
| Settings, Running at once | Shows the settings in force |
| Serial `G`: files past 2 GiB | Wrote and read back at 2 GiB, 3.5 GiB and 5 GiB (750 ms); aria2 took 1, 3 and 5 GiB torrents on exFAT; all cleaned up |

The serial tap is a second, test-only pointer, so it still works while the
screen is locked; the lock itself turns the touch controller off.

## Over the web API

| Feature | Result |
|---|---|
| Settings (`/api/settings`) | Limits, seeding and Night changed and applied |
| Seed again (`do=seed`) | 123 MB re-checked in ~80 s, then seeding to 8 peers at ratio 0.5 |
| Stop seeding (`do=stop`) | Back to Done, 0 peers |
| `.torrent` upload | Added, picker shown on the board; a non-torrent body refused (400) |
| Same `.torrent` again | Added and failed with aria2's error 12 (same torrent); closing its picker removed it, files kept |
| A `.torrent` whose files are already on the card | Seeded at once without hashing (the engine sets `bt-seed-unverified`) |
| Select files (`/api/select`) | Applied; `picked` correct after the fix below |
| Download a finished torrent's files (`/api/dl`) | Cosmos Laundromat, 220 MB at 418 KB/s; **all 843 pieces match the torrent's SHA-1 hashes** |
| Log out | Old cookie refused (401) |
| Wrong password / used sign-in code / no `X-ESPT` header | 403 each; a sign-in code works once |
| Web session across a restart | Kept |

## Library builds

All environments build: ESPTorrent `torrent`, `torrent_ramdisk`,
`torrent_lcd349`; aria2-embedded `examples/serial` `esp32s3_devkit`,
`waveshare_amoled_18`, `ramdisk`. Only the AMOLED 1.8 board was flashed: no
LCD 3.49 board or plain DevKit was at hand.

## Found and fixed

- **File count after picking** (aria2-embedded engine): `picked` kept the count
  from before the choice, because aria2 applies `select-file` only when the
  download restarts. The count is now taken again on every start event.
- **Quick settings out of date** (ESPTorrent): with the panel open, a limit or
  Night changed from the web page did not show until the panel was reopened.
  It now redraws when either changes.
- **Ghost of a magnet after a clean stop** (aria2-embedded, found earlier the
  same day): aria2's session kept the original magnet under its own GID, which
  came back after a restart and collided with the real torrent (error 12). The
  engine now drops session entries that are not on its list; seen working on
  every restart since.

## Not fixed, noted

- A second copy of a torrent already on the list is added, opens the picker and
  fails with error 12, instead of being refused with "already on the list".
  The SD card list only spots copies with the same file name.
- A torrent whose files are already complete on the card shows the picker
  behind "Download finished"; Start or X both settle it.
- Once, right after a file re-selection, the home screen showed 16 MB/s for a
  second: aria2's own speed figure as the download restarted.
- With a download at 10–15 peers, some API calls time out (socket limit, see
  [measurements](../measurements.md#what-limits-the-speed)).

## Not tested

- Lockdown off: it needs the web password, which only the owner has.
- Turning back on after Power off: needs PWR pressed by hand.
- Real finger touches while locked.
