#pragma once

// The clock sets itself: there are no settings for it. Each time the reader joins a Wi-Fi network, it gets the time
// over NTP and the time zone from the network's public address (ip-api.com), both in the background. The chip keeps
// UTC while the reader is off; the zone's rule is kept in flash, so daylight saving changes without a network.
namespace autoclock {

// Applies the saved time zone. Call once at boot, before anything reads the local time.
void begin();

// A Wi-Fi network was joined. Only waits, for five seconds at most, while the time is not known at all: secure
// connections need the date.
void onWifiJoined();

// Call from the main loop: takes over what arrived.
void tick();

// The local time is right: a network has given the time and the zone at least once.
bool known();

}  // namespace autoclock
