#pragma once

// The Bluetooth audio radio (ClassicLink.cpp) as the rest of the firmware sees it. The audio engine reaches it through
// audio::LeLink (src/audio/LeAudioLink.h, the link returned by audio::defaultLeLink()); these are the few calls from
// outside the audio engine. Not in the simulator.
//
// One radio, two users: Bluetooth audio and the page turner (lib/BlePageTurner). They never run together. From the
// moment Bluetooth audio is asked to start until it has been shut down again (Disconnect or Forget in Settings, another
// output chosen, sleep, Wi-Fi) it holds the radio: the page turner is stopped first and kept off. After the shutdown
// the page turner starts again by its own rules.
namespace btaudio {

// Full sleep: stop the stream, let the headphones go and stop the stack (blocks for up to about 4 s).
void beforeSleep();

// Wi-Fi is about to start: Bluetooth audio is shut down first, and stays off until Wi-Fi has stopped. Blocks up to
// about 4 s. Called from the esp_wifi_start wrap.
void beforeWifi();
// Wi-Fi has stopped (the esp_wifi_stop and esp_wifi_deinit wraps): the headphones may be connected again.
void afterWifi(const char* how);

// Receiving files over Bluetooth (src/btfiles) uses the radio in place of Bluetooth audio and the page turner. lendRadio()
// shuts Bluetooth audio down, which can take up to about 4 s; it stays off until giveRadioBack(). The radio can be used
// once lentRadioFree() says that the page turner is off too.
void lendRadio();
bool lentRadioFree();
void giveRadioBack();

// The output route changed (AudioPlayer): the other routes shut Bluetooth audio down.
void routeChanged(bool bluetooth);

// Main loop, every pass: true while Bluetooth audio holds or wants the radio. The loop then keeps the page turner off
// and reports whether it is down (not running, not starting, not stopping).
bool radioClaimed();
void pageTurnerDown(bool down);

// Settings > Audio: look for the headphones, connect and pair them, and stop there - no stream is set up (never
// blocks); shut the link down (never blocks). What the link is doing is read through
// audio::defaultLeLink()->status().
void connectAndPair();
void off();

// An audio player's screen opened (true) or none is open any more (false). Never blocks. With the Bluetooth output
// chosen, a remembered device, Wi-Fi off and the link not in use, the link connects in the background as Connect does,
// so a play finds the headphones ready; nothing found, or the player left without a play, and the radio goes off again
// by itself.
void playerScreen(bool open);

}  // namespace btaudio
