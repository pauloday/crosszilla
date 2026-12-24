#pragma once

#include <cstdint>
#include <string>

// Writes voice notes out as text, one after the other, in the background. Everything happens on the reader: the
// speech files are read from the card into memory while there is work, and nothing is sent anywhere.
namespace voice::transcriber {

constexpr const char* SPEECH_DIR = "/speech";

enum class Problem : uint8_t { None, NoFiles, Memory, Card, NoWords };

// Whether the speech files are on the card.
bool ready();
// Adds a note. Does nothing when it is waiting already.
void add(const std::string& notePath);
// Before all others, also the one being written out, which starts again after it: someone is waiting for this one.
void addFirst(const std::string& notePath);
// Gives the memory back for sound that is about to play: the note being written out waits and starts again later.
void makeRoom();
void remove(const std::string& notePath);

bool busy();
bool waiting(const std::string& notePath);
// The note being written out, and how far it is; empty when idle.
std::string current(int& percent);
// Changes when a note is done or could not be done.
uint32_t version();
// What stopped the last note. Reading it clears it.
Problem takeProblem();

// For restart, sleep and the USB drive: gives up what is running. Returns once the card is not used any more.
void stopAndWait();
void tick();

}  // namespace voice::transcriber
