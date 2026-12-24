#pragma once

#include <cstdint>
#include <string>

// Records the reader's microphone into a WAV file (16 kHz mono). One recording at a time.
//
// The capture task moves samples from the microphone into a buffer that holds several seconds, and a second task writes
// the buffer to the card, so that a slow card loses nothing. The file's header is brought up to date every few seconds:
// a recording cut off by an empty battery still plays.
namespace voice::recorder {

enum class State : uint8_t { Idle, Starting, Recording, Saving };
enum class Problem : uint8_t { None, NoMicrophone, Silent, Card, Memory };

// Whether this board has a microphone the firmware can use.
bool available();
// Call when a screen that can record opens: the microphone's slow first start happens then, not at the first recording.
void prepare();
// False when one is running already, or there is no memory for it. The first start after switching on takes seconds,
// see prepare().
bool start(const std::string& path);
// Ends the recording; the rest is saved in the background (state() goes to Saving, then Idle).
void stop();
// For sleep, restart and the USB drive: returns when the file is closed.
void stopAndWait();

State state();
// What ended the last recording, when stop() did not.
Problem problem();
uint32_t lengthMs();
// The last recording, or the one that is running; empty when nothing was kept.
std::string path();

// The screen that shows the recording calls this on every pass. Without it the recording ends: the microphone never
// stays on behind another screen.
void onScreen();
void tick();

}  // namespace voice::recorder
