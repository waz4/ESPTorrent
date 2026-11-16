// Hand-written stand-in for the config.h that aria2's ./configure would make,
// for ESP-IDF 5.5 (newlib + lwIP) under the Arduino framework on the ESP32-S3.
//
// Features: BitTorrent (with DHT, PEX, magnet metadata and MSE encryption via
// aria2's own SHA-1, ARC4 and bignum code), libaria2's C++ API. Off: TLS,
// metalink, XML-RPC, WebSocket, zlib, SQLite, SFTP, async DNS, mmap,
// fallocate, fork.
#pragma once

#define PACKAGE "aria2"
#define PACKAGE_NAME "aria2"
#define PACKAGE_STRING "aria2 1.37.0"
#define PACKAGE_TARNAME "aria2"
#define PACKAGE_VERSION "1.37.0"
#define PACKAGE_BUGREPORT "https://github.com/aria2/aria2/issues"
#define PACKAGE_URL "https://aria2.github.io/"
#define VERSION "1.37.0"
#define BUILD "xtensa-esp32s3-elf"
#define HOST "xtensa-esp32s3-elf"
#define TARGET "xtensa-esp32s3-elf"
#define LOCALEDIR "/nonexistent"
#define CA_BUNDLE ""

// The disk cache is a startup option too; this is only the default.
#define DEFAULT_DISK_CACHE "0"

// Features
#define ENABLE_BITTORRENT 1
#define USE_INTERNAL_BIGNUM 1
#define USE_INTERNAL_ARC4 1
#define USE_INTERNAL_MD 1

// Headers newlib and lwIP provide
#define HAVE_ARPA_INET_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_NETDB_H 1
#define HAVE_NETINET_IN_H 1
#define HAVE_NETINET_TCP_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDLIB_H 1
#define HAVE_SYS_SOCKET_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SYS_PARAM_H 1
#define HAVE_SYS_IOCTL_H 1
#define HAVE_SYS_UIO_H 1
#define HAVE_UTIME_H 1
#define HAVE_SIGNAL_H 1
#define HAVE_MEMCPY 1

// Functions newlib and lwIP provide
#define HAVE_ASCTIME_R 1
#define HAVE_BASENAME 1
#define HAVE_GAI_STRERROR 1
#define HAVE_GETADDRINFO 1
#define HAVE_GETTIMEOFDAY 1
#define HAVE_LOCALTIME_R 1
#define HAVE_USLEEP 1
#define HAVE_SLEEP 1
#define HAVE_A2_STRUCT_TIMESPEC 1
#define HAVE_OPTION_CONST_NAME 1

// lwIP's sockaddr_in has sin_len
#define HAVE_SOCKADDR_IN_SIN_LEN 1
#define HAVE_SOCKADDR_IN6_SIN6_LEN 1

// configure.ac:181
#define CXX11_OVERRIDE override

// Xtensa is little-endian: WORDS_BIGENDIAN stays undefined.

// The SD card's FAT filesystem (ESP-IDF FatFs), via patches/0003:
// rename() does not replace an existing file, and " * : < > ? \ | are not
// allowed in names (escaped as %XX, as aria2 does on Windows).
// off_t is 32 bits, which would stop files at 2 GiB: with A2_BIG_FILES
// (patches/0005, big_file.cc) the disk writer goes to FatFs directly, so a file
// can be 4 GiB - 1 (FAT32's limit). aria2 refuses a torrent with a bigger file
// when it is added ("Too large file size"); a torrent of many smaller files can
// be any size.
#define A2_BIG_FILES 1
#define A2_RENAME_NO_REPLACE 1
#define A2_FAT_PATHS 1
