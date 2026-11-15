# Checks to run with an SD card

Everything below was tested only without a card (the "No SD card" state) or on
the `torrent_ramdisk` build (3 MB in memory). Run these once a card is in.
Use the normal `torrent` build.

## Card
- [ ] FAT32 card (exFAT too, if the build mounts it) mounts at boot; the serial log has no mount error.
- [ ] Settings shows "SD card" with the right used and free space, on the board and on the web page.
- [ ] Booting with no card still shows "No SD card", and Add says downloads need one.
- [ ] `/sd/downloads`, `/sd/torrents` and `/sd/.esptorrent` get created on a blank card.

## Downloading
- [ ] Add a magnet (Debian netinst is a good one) from the board and from the web page; metadata arrives, then the file picker shows.
- [ ] A torrent with hundreds of files: the picker opens and scrolls without freezing the board.
- [ ] Download a whole torrent end to end; the file on the card matches the published checksum (check on a computer).
- [ ] A file over 2 GB downloads past the 2 GB mark (needs about 4.5 GB free).
- [ ] A torrent bigger than the free space is refused or stops with a clear "card full" message, not a crash.
- [ ] Names with spaces, accents, emoji and `%` show correctly on the board, in Files and in the browser's save dialog.
- [ ] Download, upload and the limits on Settings apply (watch the speeds).
- [ ] Pause, resume and remove work; remove with "delete files" really deletes them from the card.

## Restarts
- [ ] Restart mid-download: every torrent comes back (`list.txt`), at the same progress, and carries on.
- [ ] Pull the power mid-download (not a clean restart): it comes back and rechecks rather than corrupting.
- [ ] Paused torrents stay paused after a restart.
- [ ] Settings > Power > Restart mid-download: the log says "[engine] stopped in N ms" (under 9 s), and the torrent comes back at the same progress with no recheck from zero.
- [ ] Settings > Power > Power off: the board switches off (or sleeps until BOOT, if USB keeps it powered); PWR brings it back with the downloads intact.

## Seeding
- [ ] A finished torrent seeds to the set ratio, then stops; with seeding off it stops straight away.
- [ ] Upload speed shows while seeding, and "Stop seeding" works.

## .torrent files
- [ ] Upload a .torrent from the web page; it lands in `/sd/torrents` and starts.
- [ ] Add's "SD card" tab lists the .torrent files on the card and adds one.

## Files on the web page
- [ ] Files lists `/sd/downloads`; folders first, sorted; partial files are marked.
- [ ] Download a finished file to a phone over Wi-Fi: the save prompt shows the right name and size, and the speed is reasonable (note it).
- [ ] Cancel a phone download halfway and restart it; it resumes (Range) where the browser supports it.
- [ ] Two downloads at once work; a third waits or is turned away cleanly.
- [ ] The board stays responsive (touch, screens) while a phone downloads a large file and a torrent runs.
- [ ] A file downloaded while still partial is clearly marked, and the browser doesn't claim it's finished.

## Filters
- [ ] With torrents in every state (not started, downloading, paused, finished, error), each filter on the board and on the web page shows the right ones, and the counts add up.
