# Contributing to ESPTorrent

Thanks for looking. Bug reports, board ports and small focused pull requests are all welcome.

## Before you open a pull request

- Build all three environments: `pio run -e torrent -e torrent_lcd349 -e torrent_ramdisk`.
- If you touched the engine, run the checks in [docs/SD_CARD_CHECKS.md](docs/SD_CARD_CHECKS.md) that apply.
- If you touched the web page, check it with `python3 tools/mock_board.py web/index.html`.
- Changes to the torrent engine or the aria2 port belong in [aria2-embedded](https://github.com/<you>/aria2-embedded).

## Reporting a bug

Include the board, the build environment, the card (size, FAT32 or exFAT) and the serial log
(`pio device monitor`, 115200 baud) from boot to the problem.

## Scope

ESPTorrent is for downloading content you are allowed to share. Issues or pull requests about
specific copyrighted torrents or trackers will be closed.
