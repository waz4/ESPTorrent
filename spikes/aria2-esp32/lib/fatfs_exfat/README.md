# fatfs_exfat

ESP-IDF v5.5.5 `components/fatfs` (commit b774170f, the one the pioarduino
framework's prebuilt libs come from), with `FF_FS_EXFAT 1` in `ffconf.h` so
files can be over 4 GiB on exFAT cards. FAT32 cards keep working.

Only the SD card pieces are here: FatFs (`ff.c`, `ffunicode.c`,
`ffsystem.c` from port/freertos), `diskio.c`, `diskio_sdmmc.c`, `vfs_fat.c`
and `vfs_fat_sdmmc.c`. Wear levelling and raw flash are left out.

`library.json` sets `libArchive: false`, so these objects go straight to the
linker and win over the framework's `libfatfs.a`. Nothing else in the
prebuilt libs calls FatFs, but don't use Arduino's `SD_MMC` or `FFat` with
this library: they are compiled against the framework's `ff.h`, whose
`FIL` and `FSIZE_t` differ.

Licences: FatFs is ChaN's BSD-style licence (see `00readme.txt`); the
Espressif files are Apache-2.0. exFAT itself is covered by Microsoft
patents that were opened up through the Open Invention Network in 2019.
