// Tailscale: the board on its owner's tailnet, so its web page can be reached
// safely from anywhere, whatever network the board sits on, with no port
// forwarding.
//
// The client is MicroLink (lib/microlink, an unofficial Tailscale-compatible
// client for the ESP32: the control protocol, WireGuard on lwIP, NAT traversal,
// DERP relays). It starts once Wi-Fi is up, when it is turned on in the
// settings. It joins with an auth key from the web page, or, without one, by a
// login link the web page shows. The node's keys stay in NVS (namespace
// "microlink"), so it joins once and comes back as the same node.
//
// The tailnet is for the owner and the board only: the web page (port 80) and
// ping. Torrent traffic never goes through it, and this is enforced twice:
//   - every socket aria2's task opens is bound to the Wi-Fi interface
//     (SO_BINDTODEVICE, in a wrapper of lwip_socket): its connections and its
//     listening sockets can only use Wi-Fi, even to a 100.64.0.0/10 address;
//   - the tunnel's network interface takes and sends only IPv4 between the
//     board's tailnet address and 100.64.0.0/10, TCP to or from port 80, and
//     ICMP. Anything else is dropped and counted (status_json: "dropped").
// The tunnel is never the default route: it is a /10 with no gateway, and the
// Wi-Fi interface stays lwIP's default.
//
// The auth key is kept in NVS (namespace "tailnet"), like the Wi-Fi password,
// and never logged or sent back to the page.
#pragma once

#include <stdint.h>

#include <string>

namespace tailnet {

void begin();  // loads the settings; nothing starts before Wi-Fi is up
void tick();   // from loop(): starts, stops and restarts the client

enum class State {
  Off,         // turned off in the settings
  Waiting,     // on, waiting for Wi-Fi
  Connecting,  // talking to the control server
  Login,       // no auth key: waiting for someone to open the login link
  Connected,
  KeyRejected, // the auth key was refused (expired, used, revoked)
  Error,
};
State state();
bool enabled();
const char *ip();    // "100.101.102.103" while connected, "" otherwise
const char *name();  // the board's name on the tailnet

// For the web page (from the web server's task). Changes are carried out by tick().
void status_json(std::string &out);  // {"on":true,"state":"connected","ip":"100.x.y.z",...}
// on: -1 leaves it as it is. key, name: nullptr leaves them; key "" removes it.
// forget: drops the node's identity, so the board joins as a new node next time.
void configure(int on, const std::string *key, const std::string *name, bool forget);

// Over USB ("N"): the interfaces, the default route, where a few addresses go,
// and the guard's counts. With a tailnet address, also tries a connection to
// it on port 6881 (BitTorrent's), which the guard must refuse.
void dump(const char *probe);

}  // namespace tailnet
