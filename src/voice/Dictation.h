#pragma once

#include <cstdint>
#include <string>

// Speaking instead of typing: records, writes it out as text, hands the text over and keeps nothing on the card.
// One at a time, main task only. The screen that uses it calls poll() on every pass.
namespace voice::dictation {

enum class State : uint8_t { Idle, Starting, Recording, Writing };
enum class Result : uint8_t {
  Busy,           // still going, or never started
  Text,           // `text` holds what was said
  NoWords,        // nothing that sounds like words
  NoMicrophone,   // it does not answer, or gives no sound
  NoSpeechFiles,  // the speech folder is missing on the card
  Memory,
  Card,
};

// Whether this board has a microphone the firmware can use: without one, show no button.
bool available();
// `why` says what is missing when it returns false (Busy: a recording is running).
bool start(Result& why);
// Ends the recording and starts writing it out; poll() returns the text when it is there.
void stop();
// Drops everything. Also for leaving the screen.
void cancel();

State state();
uint32_t lengthMs();  // of the recording
int percent();        // of the writing out

// Anything but Busy is given once, and ends the dictation. The text has no punctuation; paragraphs become spaces.
Result poll(std::string& text);

}  // namespace voice::dictation
