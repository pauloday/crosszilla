#include "AudioService.h"

#if CROSSFADE_AUDIO

#include <Arduino.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#if CROSSFADE_AUDIO_USB
#include <HalWiredAudioPort.h>
#include <esp_heap_caps.h>
#endif

#include <algorithm>

#include "audio/AudioLog.h"
#include "audio/AudioOutput.h"
#include "audio/AudioPlayer.h"
#include "audio/BookLibrary.h"
#include "audio/MusicLibrary.h"
#include "audio/PodcastLibrary.h"
#include "util/BackgroundService.h"
#if CROSSPOINT_VOICE_NOTES
#include "voice/VoiceNotes.h"
#include "voice/VoiceService.h"
#endif
#if CROSSFADE_AUDIO_LE
#include "leaudio/LeAudioRadio.h"
#endif

namespace audioservice {

namespace {

// How long the sound needs to fade out before the power goes: the decoder's fade and the earphones' own buffer.
constexpr uint32_t FADE_OUT_MS = 300;
constexpr int KEPT_SONGS = 400;

void tick() { audio::Player::get().tick(); }

bool keepsAwake() { return audio::Player::get().keepsAwake(); }

void shutdown() {
  audio::Player& player = audio::Player::get();
  if (player.active()) {
    const bool playing = player.playing();
    player.pause();
    player.saveNow();
    if (playing) delay(FADE_OUT_MS);
  }
  audio::log::flush();
#if CROSSFADE_AUDIO_USB
  wiredport::release();
#endif
}

#if CROSSFADE_AUDIO_USB
void* psramFirst(const size_t bytes) {
  void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p ? p : malloc(bytes);
}
#endif

// Runs before setup(): the tables it fills are constant-initialised.
const bool registered = [] {
#if CROSSFADE_AUDIO_USB
  audio::podcast::Library::setAllocator(&psramFirst, &free);
#endif
  return background::add({&tick, &keepsAwake, &shutdown});
}();

}  // namespace

void makeFolders() {
  for (const char* dir : {audio::kMusicDir, audio::kBooksDir, audio::podcast::kDir}) {
    if (!Storage.exists(dir) && !Storage.mkdir(dir)) LOG_ERR("AUDIO", "Cannot make %s", dir);
  }
#if CROSSPOINT_VOICE_NOTES
  voice::makeFolder();
#endif
}

bool releaseForUsbDrive() {
  audio::Player& player = audio::Player::get();
  if (player.active()) {
    player.pause();
    player.saveNow();
  }
#if CROSSPOINT_VOICE_NOTES
  voice::releaseCard();
#endif
  audio::log::flush();
  return audio::Output::get().usbHostStarted();
}

void screenOpen(const bool open) {
#if CROSSFADE_AUDIO_LE
  leaudio::playerScreen(open);
#else
  (void)open;
#endif
}

void keep(const JsonObject out) {
  const audio::Player& player = audio::Player::get();
  if (!player.active() || player.source() == audio::Source::Radio) return;
  audio::NowPlaying now;
  player.snapshot(now);
  out["volume"] = now.volume;
  if (player.book()) {
    out["book"] = player.book()->path();  // its place is in its own file
  } else if (const audio::EpisodeToPlay* e = player.episode()) {
    out["ms"] = now.positionMs;
    const JsonObject episode = out["episode"].to<JsonObject>();
    episode["path"] = e->path;
    episode["title"] = e->title;
    episode["show"] = e->show;
    episode["folder"] = e->folder;
    episode["published"] = e->published;
    episode["id"] = e->id;
    episode["length"] = e->durationMs;
    episode["cover"] = e->cover.path;
    episode["coverOffset"] = e->cover.offset;
    episode["coverLength"] = e->cover.length;
    episode["coverType"] = static_cast<int>(e->cover.type);
  } else if (player.source() == audio::Source::Music) {
    // Of a long queue the part around the song.
    const int first = std::max(0, player.queuePosition() - KEPT_SONGS / 4);
    const int last = std::min(player.queueSize(), first + KEPT_SONGS);
    const JsonArray songs = out["songs"].to<JsonArray>();
    for (int i = first; i < last; ++i) songs.add(player.queueTrack(i));
    out["at"] = player.queuePosition() - first;
    out["ms"] = now.positionMs;
    out["shuffle"] = now.shuffle;
    // The numbers are the library's: another card or a new scan gives them to other songs.
    audio::IndexTrack track{};
    if (audio::MusicLibrary::get().track(player.currentTrack(), track)) out["song"] = track.path;
  }
}

void reopen(const JsonObjectConst in) {
  audio::Player& player = audio::Player::get();
  if (in.isNull() || player.source() != audio::Source::None) return;
  bool held = false;
  if (const char* book = in["book"]) {
    held = Storage.exists(book) && player.holdBook(book);
  } else if (const JsonObjectConst episode = in["episode"]; !episode.isNull()) {
    auto e = makeUniqueNoThrow<audio::EpisodeToPlay>();
    if (!e) return;
    snprintf(e->path, sizeof(e->path), "%s", episode["path"] | "");
    snprintf(e->title, sizeof(e->title), "%s", episode["title"] | "");
    snprintf(e->show, sizeof(e->show), "%s", episode["show"] | "");
    snprintf(e->folder, sizeof(e->folder), "%s", episode["folder"] | "");
    e->published = episode["published"] | int64_t{0};
    e->id = episode["id"] | 0u;
    e->durationMs = episode["length"] | 0u;
    snprintf(e->cover.path, sizeof(e->cover.path), "%s", episode["cover"] | "");
    e->cover.offset = episode["coverOffset"] | 0u;
    e->cover.length = episode["coverLength"] | 0u;
    e->cover.type = static_cast<decltype(e->cover.type)>(episode["coverType"] | 0);
    held = Storage.exists(e->path) && player.holdEpisode(*e, in["ms"] | 0u);
  } else if (const JsonArrayConst kept = in["songs"]; kept.size() > 0) {
    audio::MusicLibrary& library = audio::MusicLibrary::get();
    library.open();
    audio::SongIds songs;
    songs.reserve(kept.size());
    for (const JsonVariantConst id : kept) songs.push_back(id | audio::kIndexNone);
    const int at = std::clamp(in["at"] | 0, 0, static_cast<int>(songs.size()) - 1);
    audio::IndexTrack track{};
    held = library.isOpen() && library.track(songs[at], track) && strcmp(track.path, in["song"] | "") == 0 &&
           Storage.exists(track.path) && player.holdSongs(songs, at, in["ms"] | 0u, in["shuffle"] | false);
  }
  if (held) player.setVolume(in["volume"] | player.volume());
}

}  // namespace audioservice

#endif  // CROSSFADE_AUDIO
