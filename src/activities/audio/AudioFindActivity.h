#pragma once

#include <I18n.h>
#include <memory>
#include <string>
#include <vector>

#include "AudioNet.h"
#include "AudioRowsActivity.h"
#include "apps/audiobooks/LibriVox.h"
#include "audio/PodcastDirectory.h"

// Looking for podcasts (Apple's directory) or audiobooks (LibriVox's free recordings) over Wi-Fi. A list that leads to
// lists: what to look by, a category or genre, then the shows or books found. Tapping one says what it is and offers
// Subscribe or Download.
class AudioFindActivity final : public AudioRowsActivity {
 public:
  enum class What : uint8_t { Podcasts, Audiobooks };

  AudioFindActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, What what)
      : AudioRowsActivity("AudioFind", renderer, mappedInput), what_(what) {}

  void onEnter() override;
  void onExit() override;
  void render(RenderLock&&) override;
  const char* wifiUse() const override { return tr(STR_AUDIO_GET); }
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;
  bool preventAutoSleep() override { return busy_; }

 protected:
  int listCount() const override;
  void fillRow(int index, Row& row) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override { activateIndex(index); }
  void onBackButton() override;
  const char* headerTitle() const override { return levels_.back().title.c_str(); }
  void drawEmpty(const Rect& area) override;
  void work() override;

 private:
  enum class List : uint8_t { Menu, Topics, Subtopics, Regions, Results };
  struct Level {
    List list;
    int topic;
    std::string title;
    freeink::ui::ListNav nav;
  };
  // What the next request asks for.
  enum class Ask : uint8_t { None, Wifi, Results, More, Book, Show };

  bool podcasts() const { return what_ == What::Podcasts; }
  void push(List list, int topic, std::string title);
  void typeText(bool author);
  void ask(Ask what);
  bool cancelled();
  static bool cancelledTrampoline(void* self) { return static_cast<AudioFindActivity*>(self)->cancelled(); }
  void run(Ask what);
  bool fetchPodcasts();
  bool fetchBooks(bool more);
  bool fetchBook();
  void showPodcast(int index);
  void subscribe(int index);
  void offerBook();
  void say(const char* text);
  void endStatus();
  void loadRegion();
  void saveRegion();

  What what_;
  audionet::Session session_;
  std::vector<Level> levels_;

  // The question behind the results shown.
  std::string text_;
  int category_ = -1;  // podcasts
  apps::audiobooks::librivox::Kind kind_ = apps::audiobooks::librivox::Kind::Popular;
  int genre_ = -1;  // audiobooks

  // Podcasts: a country; audiobooks: a language.
  std::string region_;

  audio::podcast::dir::FoundList shows_;
  apps::audiobooks::librivox::BookList books_;
  std::shared_ptr<apps::audiobooks::librivox::Book> book_;
  int picked_ = -1;

  Ask next_ = Ask::None;
  bool frameOut_ = false;  // the "Loading" frame has been drawn: the request may block now
  bool busy_ = false;
  bool cancel_ = false;
  bool failed_ = false;
  bool statusOn_ = false;
  inputfeedback::Token press_ = 0;  // of the row that asked, until the answer is in
};

