// Signing in to the web page: a password, nothing else.
//
// The password is kept as a salted PBKDF2-SHA256 hash in NVS (namespace "web").
// Where it comes from, first match wins:
//   - one set on the web page (Settings), or a new one from the board's screen;
//   - WEB_PASSWORD in include/secrets.h, on first boot;
//   - otherwise the board makes one up on first boot and shows it on its
//     Settings > Web page screen.
// A password the board made up is kept readable too, so the screen can show it;
// one a person chose is only ever kept as its hash.
//
// Signing in gives a session cookie (random, 128-bit), kept in NVS so a restart
// does not sign anyone out; up to 8, the oldest goes first. Changing the
// password signs every other session out.
//
// A one-time key (the board's QR code) signs a phone in without the password:
// whoever can see the board's screen is trusted. A key lasts 10 minutes.
//
// Safe to call from any task.
#pragma once

#include <stdint.h>

#include <string>

namespace auth {

void begin();

enum class Result { Ok, Wrong, Locked };
// Five wrong tries in a row lock signing in, for 30 s and doubling each time after.
Result check(const std::string &password, uint32_t *wait_s = nullptr);
std::string new_session();             // after Ok: the cookie's value
bool session_ok(const std::string &token);
void end_session(const std::string &token);

// A password chosen on the web page (6 to 64 characters). Keeps `keep` signed in.
bool set_password(const std::string &password, const std::string &keep);
// A new password made up by the board, shown on its screen; signs everyone out.
// Refused (false) in lockdown.
bool generate();
// The password, if the board made it up (and so may show it); "" otherwise, and in lockdown.
std::string shown();

std::string new_key();                 // a one-time sign-in key, for a QR code; "" in lockdown
bool use_key(const std::string &key);  // true once per key, within 10 minutes; never in lockdown
void drop_keys();                      // forgets every key not yet used (lockdown turning on)

}  // namespace auth
