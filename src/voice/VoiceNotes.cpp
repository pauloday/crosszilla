#include "VoiceNotes.h"

#if CROSSPOINT_VOICE_NOTES

#include <HalClock.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Wav.h>
#include <strings.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "audio/HalAudioFile.h"

namespace voice {

namespace {
constexpr size_t MAX_TEXT_BYTES = 256 * 1024;
constexpr size_t MAX_NOTES = 1000;
constexpr int OPENING_BYTES = 96;

std::string withoutExtension(const std::string& path) { return path.substr(0, path.rfind('.')); }

// Cut at a word, so that no character is split.
std::string openingOf(const std::string& textPath) {
  HalFile f = Storage.open(textPath.c_str(), O_RDONLY);
  char head[OPENING_BYTES + 1];
  const int n = f ? f.read(head, OPENING_BYTES) : 0;
  if (n <= 0) return {};
  head[n] = '\0';
  std::string s = head;
  const size_t line = s.find('\n');
  if (line != std::string::npos) {
    s.resize(line);
  } else if (n == OPENING_BYTES) {
    const size_t space = s.rfind(' ');
    if (space != std::string::npos) s.resize(space);
  }
  return s;
}
}  // namespace

std::string Note::textPath() const { return withoutExtension(path) + ".txt"; }

std::string Note::when() const {
  std::string s = withoutExtension(path.substr(path.rfind('/') + 1));
  // "2026-12-22 14.30": a file name cannot hold the colon.
  int y, mo, d, h, mi;
  if (sscanf(s.c_str(), "%4d-%2d-%2d %2d.%2d", &y, &mo, &d, &h, &mi) == 5) s[13] = ':';
  return s;
}

void makeFolder() {
  if (!Storage.exists(NOTES_DIR) && !Storage.mkdir(NOTES_DIR)) LOG_ERR("VOICE", "Cannot make %s", NOTES_DIR);
}

void list(std::vector<Note>& out) {
  out.clear();
  std::vector<std::string> texts;
  {
    HalFile dir = Storage.open(NOTES_DIR, O_RDONLY);
    if (!dir || !dir.isDirectory()) return;
    char name[256];
    for (HalFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
      entry.getName(name, sizeof(name));
      const char* dot = strrchr(name, '.');
      if (entry.isDirectory() || name[0] == '.' || !dot) continue;
      const std::string path = std::string(NOTES_DIR) + "/" + name;
      if (strcasecmp(dot, ".txt") == 0) texts.push_back(withoutExtension(path));
      if (strcasecmp(dot, ".wav") == 0 && out.size() < MAX_NOTES) {
        Note note;
        note.path = path;
        out.push_back(std::move(note));
      }
    }
  }
  std::sort(texts.begin(), texts.end());
  std::sort(out.begin(), out.end(), [](const Note& a, const Note& b) { return a.path > b.path; });
  for (Note& note : out) {
    audio::HalAudioFile f;
    audio::WavInfo info;
    if (f.open(note.path.c_str()) && audio::readWavInfo(f, info)) note.lengthMs = info.durationMs();
    note.hasText = std::binary_search(texts.begin(), texts.end(), withoutExtension(note.path));
    if (note.hasText) note.opening = openingOf(note.textPath());
  }
}

std::string newNotePath() {
  char stem[64];
  struct tm t;
  const bool dated = halClock.localTime(t) && t.tm_year >= 120;
  for (int n = 1; n < 10000; ++n) {
    if (!dated) {
      snprintf(stem, sizeof(stem), "Note %04d", n);
    } else {
      const int at = snprintf(stem, sizeof(stem), "%04d-%02d-%02d %02d.%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                              t.tm_hour, t.tm_min);
      if (n > 1) snprintf(stem + at, sizeof(stem) - at, " (%d)", n);
    }
    const std::string path = std::string(NOTES_DIR) + "/" + stem + ".wav";
    if (!Storage.exists(path.c_str())) return path;
  }
  return {};
}

bool remove(const Note& note) {
  audio::forgetBook(note.path.c_str());
  const std::string text = note.textPath();
  if (Storage.exists(text.c_str())) Storage.remove(text.c_str());
  return Storage.remove(note.path.c_str());
}

bool readText(const Note& note, std::string& out) {
  return Storage.readFileToString("VOICE", note.textPath(), MAX_TEXT_BYTES, out);
}

bool writeText(const std::string& notePath, const std::string& text) {
  const std::string path = withoutExtension(notePath) + ".txt";
  const std::string tmp = path + ".tmp";
  {
    HalFile f = Storage.open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC);
    if (!f || f.write(text.data(), text.size()) != text.size()) return false;
  }
  return Storage.replaceFile(tmp.c_str(), path.c_str());
}

}  // namespace voice

#endif  // CROSSPOINT_VOICE_NOTES
