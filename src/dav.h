// The SD card as a network drive: WebDAV at http://<board>/dav/, on the web
// page's own server (web.cpp), so it takes no sockets of its own.
//
// macOS Finder (Go > Connect to Server), Windows Explorer (Map network drive),
// Linux file managers (dav://) and phone file apps can mount it. It signs in
// with the web page's password (auth.h) over HTTP Basic; any user name.
//
// Off, read-only (the default) or read and write, from the web page's
// Settings. Read and write still keeps every torrent's files safe while aria2
// has them (downloading, waiting, paused or seeding): they cannot be deleted,
// moved or overwritten. The engine's own folder (.esptorrent) is not shared.
//
// Methods: OPTIONS, PROPFIND (Depth 0 and 1), GET and HEAD (with Range),
// PUT, DELETE, MKCOL, MOVE, COPY, PROPPATCH (accepted, nothing kept), and
// LOCK/UNLOCK (pretend locks, which Finder needs to mount read and write).
// Files stream through a 16 KB buffer in PSRAM, past 4 GB on exFAT.
#pragma once

#include <esp_http_server.h>
#include <stdint.h>

namespace dav {

enum class Mode : uint8_t { Off = 0, ReadOnly = 1, ReadWrite = 2 };

void begin();  // loads the setting (NVS namespace "dav")
Mode mode();
void set_mode(Mode m);  // saved at once; safe from any task

// For web.cpp's server: httpd_config_t::open_fn (lets PUT take chunked bodies,
// which Finder sends), and the handlers, registered before the catch-all "/*".
esp_err_t on_open(httpd_handle_t hd, int sockfd);
void attach(httpd_handle_t server);

}  // namespace dav
