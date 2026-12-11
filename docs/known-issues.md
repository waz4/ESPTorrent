# Known issues

Problems we know about and haven't fixed, so they're no surprise when they
come back, and so it's easy to pick what to fix next. A fixed issue moves to
**Fixed** at the bottom with the commit or PR that fixed it. Don't delete it:
if it comes back, the history is there.

Each entry says what you see, when, what we know of the cause, what to do
meanwhile, and ideas for a fix. *Impact*: **high** = loses data or makes a main
feature unusable; **medium** = a feature works only partly or needs a
workaround; **low** = cosmetic, rare, or tooling only.

## Adding an entry

Copy the template, give it the next number in its area, and fill in what's
known. "Not investigated" is a fine cause. Link the PR, issue or test notes
where it was seen.

```markdown
### AREA-N: one line saying what goes wrong
- **Impact:** high / medium / low · **First seen:** YYYY-MM-DD, where (PR, test run)
- **What you see:**
- **When:**
- **Cause:** (known / suspected / not investigated)
- **Meanwhile:**
- **Fix ideas:**
```

Areas: `NET` (Wi-Fi, sockets, speed), `TS` (Tailscale), `ENG` (torrent
engine), `WEB` (page and API), `UI` (board screens), `HW` (board, power, SD),
`DEV` (build, test tools).

## Open

| ID | Impact | Summary |
|---|---|---|
| [NET-1](#net-1-the-page-and-api-stop-answering-under-many-peers) | medium | The page and API stop answering when many peers are connected |
| [NET-2](#net-2-download-speed-is-capped-per-peer) | medium | Download speed is capped per peer |
| [TS-1](#ts-1-large-file-downloads-over-the-tailnet-stall) | medium | Large file downloads over the tailnet stall |
| [TS-2](#ts-2-tailscale-takes-a-few-tries-to-connect-right-after-boot) | low | Tailscale takes a few tries to connect right after boot |
| [TS-3](#ts-3-tailscale-leaves-a-thin-internal-ram-margin) | medium | Tailscale leaves a thin internal RAM margin |
| [TS-4](#ts-4-psram-leaks-about-05-kb-per-tailscale-offon) | low | PSRAM leaks about 0.5 KB per Tailscale off/on |
| [TS-5](#ts-5-a-board-joined-by-login-link-expires) | medium | A board joined by login link drops off the tailnet when its key expires |
| [TS-6](#ts-6-tailscale-not-tested-on-the-lcd-349-board) | medium | Tailscale not tested on the LCD 3.49 board |
| [ENG-1](#eng-1-a-second-copy-of-a-torrent-fails-with-error-12) | low | A second copy of a torrent fails with error 12 |
| [ENG-2](#eng-2-the-picker-shows-for-a-torrent-thats-already-complete) | low | The picker shows for a torrent that's already complete |
| [ENG-3](#eng-3-a-one-second-speed-spike-after-re-selecting-files) | low | A one-second speed spike after re-selecting files |
| [UI-1](#ui-1-the-tailscale-row-is-below-the-fold) | low | The Tailscale row on the Web page screen is below the fold |
| [DEV-1](#dev-1-usb-test-drags-dont-scroll) | low | USB test drags (`d…`) don't scroll |
| [DEV-2](#dev-2-the-nip-probe-blocks-the-main-loop-for-40-s) | low | The `N<ip>` probe blocks the main loop for ~40 s |

### NET-1: The page and API stop answering under many peers
- **Impact:** medium · **First seen:** 2026-12-08, [feature tests](benchmarks/2026-12-08-feature-tests.md)
- **What you see:** some API calls time out, or the page stops answering for a while. Serial shows `error in accept (23)` (ENFILE).
- **When:** downloading with 10–15 peers, or one torrent seeding to many peers while another downloads.
- **Cause:** known. The prebuilt Arduino-ESP32 libraries allow 16 lwIP sockets in all (`CONFIG_LWIP_MAX_SOCKETS`). aria2's peers, its listener, DHT and trackers use most of them, and the web server can't accept. With Tailscale on, MicroLink takes ~5 more. See [measurements](measurements.md#what-limits-the-speed).
- **Meanwhile:** lower *Running at once*, stop seeding, or wait. The page comes back by itself.
- **Fix ideas:** rebuild the framework libraries with more sockets; cap aria2's peers so a few sockets stay free for the web server.

### NET-2: Download speed is capped per peer
- **Impact:** medium · **First seen:** 2026-12-08, [measurements](measurements.md#what-limits-the-speed)
- **What you see:** 30–60 KB/s per peer; speed grows only with more peers.
- **When:** always.
- **Cause:** known. The prebuilt libraries set a 5,760-byte TCP receive window (`CONFIG_LWIP_TCP_WND_DEFAULT`).
- **Meanwhile:** nothing on the board.
- **Fix ideas:** rebuild the framework libraries with a larger window, which needs RAM for it. This probably also limits TS-1.

### TS-1: Large file downloads over the tailnet stall
- **Impact:** medium · **First seen:** 2026-12-10, PR #7 (the owner's phone, away from home)
- **What you see:** downloading a big file from the board's page over Tailscale starts, then stops and doesn't finish. The page itself works.
- **When:** away from the home network, through the tailnet. Small files and the page are fine.
- **Cause:** not investigated. Suspects: the small TCP window (NET-2) over a relayed (DERP) path with high latency; socket or internal RAM pressure while aria2 runs (NET-1, TS-3); MicroLink's WireGuard path on a long transfer.
- **Meanwhile:** the tailnet is for control (adding, watching, managing torrents). Copy big files at home, over Wi-Fi or by taking the card out. The owner accepted this for now.
- **Fix ideas:** first check whether the path was direct or DERP (`tailscale status` on the phone, `N` on the board), and whether it stalls with no torrents running. Then look at the web server's send timeouts for long responses, and NET-2.

### TS-2: Tailscale takes a few tries to connect right after boot
- **Impact:** low · **First seen:** 2026-12-10, PR #7
- **What you see:** for ~20 s after boot the page shows *Connecting*, and serial shows `mbedtls_ssl_setup -0x7f00` a few times, then *Connected*.
- **When:** boot with Tailscale on, while aria2 is also starting.
- **Cause:** known. Not enough internal RAM for DERP's TLS session at the moment aria2 is starting. It retries.
- **Meanwhile:** wait ~20 s.
- **Fix ideas:** start Tailscale a few seconds after aria2 has settled, or the reverse; give mbedTLS's buffers to PSRAM if the build allows it.

### TS-3: Tailscale leaves a thin internal RAM margin
- **Impact:** medium · **First seen:** 2026-12-09, PR #7
- **What you see:** nothing yet. `h` over USB shows the low-water mark: 9.7 KB once (all stacks internal), 19.5 KB after the PSRAM-stack change during remote use.
- **When:** Tailscale on and a download running, at the moment a TLS session starts.
- **Cause:** known. Tailscale on costs ~25 KB of internal RAM: `ml_coord`'s 12 KB stack, which must stay internal because it writes flash, plus mbedTLS. If internal RAM runs out, aria2 or Wi-Fi can fail, as in the crash the README's *How it fits* section describes.
- **Meanwhile:** nothing needed so far. If the board crashes with Tailscale on, check `h` first.
- **Fix ideas:** shrink `ml_coord`'s stack after checking its high-water mark (`N` shows it, ≥ 4.9 KB free so far); TLS buffers in PSRAM; TS-2's start ordering.

### TS-4: PSRAM leaks about 0.5 KB per Tailscale off/on
- **Impact:** low · **First seen:** 2026-12-10, PR #7
- **What you see:** PSRAM free drops ~0.5 KB each time Tailscale is turned off and on.
- **When:** every off/on cycle. The same with and without the PSRAM-stack change, so it's in MicroLink.
- **Cause:** suspected inside MicroLink (`microlink_destroy` not freeing everything).
- **Meanwhile:** irrelevant in practice: thousands of cycles before it matters, and a reboot clears it.
- **Fix ideas:** find the allocation and report it upstream (CamM2325/microlink).

### TS-5: A board joined by login link expires
- **Impact:** medium · **First seen:** 2026-12-10, from Tailscale's defaults, not yet observed
- **What you see:** after the key expiry period (180 days by default), the board drops off the tailnet and the page shows the login link again.
- **When:** the board joined with the interactive login link, not a tagged auth key, and key expiry wasn't turned off for it.
- **Cause:** known. That's how Tailscale treats user-owned devices.
- **Meanwhile:** in the admin console, *Disable key expiry* for the board, or join it with a tagged auth key (see the README).
- **Fix ideas:** have the page warn when the node isn't tagged and its key will expire.

### TS-6: Tailscale not tested on the LCD 3.49 board
- **Impact:** medium · **First seen:** 2026-12-09, PR #7
- **What you see:** unknown. CI builds `torrent_lcd349`, but it has never run with Tailscale on.
- **When:** LCD 3.49 board, Tailscale on.
- **Cause:** not tested.
- **Meanwhile:** —
- **Fix ideas:** run PR #7's checklist on that board: on/off, connected, a download, `h` and `N`.

### ENG-1: A second copy of a torrent fails with error 12
- **Impact:** low · **First seen:** 2026-12-08, [feature tests](benchmarks/2026-12-08-feature-tests.md)
- **What you see:** adding a torrent that's already on the list opens the file picker, then fails with error 12 instead of saying "already on the list". The SD card list only catches copies with the same file name.
- **When:** the same torrent added again, e.g. from another .torrent file or a magnet.
- **Cause:** known: the duplicate is detected by aria2, late, not by its info-hash on add.
- **Meanwhile:** remove the failed entry.
- **Fix ideas:** compare info-hashes on add and refuse early.

### ENG-2: The picker shows for a torrent that's already complete
- **Impact:** low · **First seen:** 2026-12-08, [feature tests](benchmarks/2026-12-08-feature-tests.md)
- **What you see:** the file picker sits behind *Download finished*.
- **When:** a torrent whose files are already complete on the card.
- **Meanwhile:** tap Start or X; either settles it.
- **Fix ideas:** don't open the picker when the check finds everything complete.

### ENG-3: A one-second speed spike after re-selecting files
- **Impact:** low · **First seen:** 2026-12-08, [feature tests](benchmarks/2026-12-08-feature-tests.md)
- **What you see:** once, the home screen showed 16 MB/s for a second.
- **When:** right after a file re-selection, as the download restarts.
- **Cause:** aria2's own speed figure as it restarts.
- **Fix ideas:** ignore the first speed sample after a restart.

### UI-1: The Tailscale row is below the fold
- **Impact:** low · **First seen:** 2026-12-09, PR #7
- **What you see:** on the AMOLED board's *Settings › Web page* screen, the *Tailscale* row (address or state) is under *Address*, just past the bottom of the screen. Scroll to see it.
- **Fix ideas:** move it up, or show the tailnet address next to the LAN address.

### DEV-1: USB test drags don't scroll
- **Impact:** low (test tooling) · **First seen:** 2026-12-09, PR #7
- **What you see:** `d<x1>,<y1>,<x2>,<y2>,<ms>` over USB doesn't scroll a screen. On Settings it acted as a tap where it started. Taps (`t…`) work.
- **Cause:** not investigated: the test pointer in `src/main.cpp` (`tap_read`) or how LVGL reads it.
- **Meanwhile:** reach things below the fold some other way. To press *New password* in a test, a temporary serial command was used.
- **Fix ideas:** check that LVGL sees the moving points; maybe the pointer needs a press held still before moving.

### DEV-2: The `N<ip>` probe blocks the main loop for ~40 s
- **Impact:** low (USB debug command) · **First seen:** 2026-12-10, PR #7
- **What you see:** after `N<tailnet ip>`, the board's screen and loop stop responding for ~40 s.
- **Cause:** known: lwIP's connect timeout on the dropped probe; the 3 s send timeout doesn't cover it.
- **Fix ideas:** a non-blocking connect with `select()` and a short timeout.

## Fixed

| ID | What | Fixed in |
|---|---|---|
| TS-F1 | A refused auth key was retried every ~18 s (a TLS handshake each time, internal RAM down to ~12 KB) | PR #7, 0d577c1 |
| TS-F2 | Turning Tailscale off answered with the old state and login link | PR #7, 0d577c1 |
| TS-F3 | A fresh clone didn't build MicroLink (`x25519.h` not found) | PR #7, 183d593 |
| TS-F4 | Crash loop on the first direct WireGuard handshake: a flash write from a PSRAM stack | PR #7, b4eed89 |
| ENG-F1 | File count wrong after picking files | [feature tests](benchmarks/2026-12-08-feature-tests.md) |
| ENG-F2 | Ghost of a magnet came back after a clean stop (error 12) | [feature tests](benchmarks/2026-12-08-feature-tests.md) |
| UI-F1 | Quick settings didn't redraw when changed from the page | [feature tests](benchmarks/2026-12-08-feature-tests.md) |
