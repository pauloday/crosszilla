#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "audio/BookLibrary.h"

// The recordings in the voice notes folder, and the text beside each ("2026-12-22 14.30.wav" + ".txt").
namespace voice {

constexpr const char* NOTES_DIR = audio::kNotesDir;

struct Note {
  std::string path;
  uint32_t lengthMs = 0;
  bool hasText = false;
  std::string opening;  // the first words of the text

  std::string textPath() const;
  // The day and time it was recorded, from the file name.
  std::string when() const;
};

void makeFolder();
// Newest first.
void list(std::vector<Note>& out);
// A path that is not taken, named after the clock (or numbered, on a reader whose clock is not set).
std::string newNotePath();
// The recording, its text, and the place playback had reached.
bool remove(const Note& note);
bool readText(const Note& note, std::string& out);
bool writeText(const std::string& notePath, const std::string& text);

}  // namespace voice
