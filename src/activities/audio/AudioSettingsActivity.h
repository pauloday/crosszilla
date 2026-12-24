#pragma once

#include "AudioRowsActivity.h"
#include "audio/AudioConfig.h"
#include "audio/AudioOutput.h"
#if CROSSFADE_AUDIO_LE
#include "audio/LeAudioLink.h"
#endif

#if CROSSFADE_AUDIO

// Audio settings: where the sound goes (USB-C or Bluetooth), how loud it starts, and the Bluetooth headphones.
class AudioSettingsActivity final : public AudioRowsActivity {
 public:
  AudioSettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : AudioRowsActivity("AudioSettings", renderer, mappedInput) {}
  void onEnter() override;

 protected:
  int listCount() const override { return count_; }
  void fillRow(int index, Row& row) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override { activateIndex(index); }
  std::string rowKey(int index) const override { return std::to_string(static_cast<int>(items_[index])); }
  const char* headerTitle() const override;
  void work() override;

 private:
  enum class Item : uint8_t { Output, Volume, Device, Find, Forget };
  void rebuild();
  void chooseOutput(audio::OutputRoute route);
  void pickVolume();

  static constexpr int MAX = 8;
  Item items_[MAX] = {};
  int count_ = 0;
  uint32_t shown_ = 0;
  uint32_t polledAt_ = 0;
  uint32_t drawnAt_ = 0;
};

#if CROSSFADE_AUDIO_LE
// Bluetooth headphones and speakers: those known, and those nearby in pairing mode.
class AudioDevicesActivity final : public AudioRowsActivity {
 public:
  AudioDevicesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : AudioRowsActivity("AudioDevices", renderer, mappedInput) {}
  void onEnter() override;
  void onExit() override;
  bool preventAutoSleep() override { return searching_; }

 protected:
  int listCount() const override;
  void fillRow(int index, Row& row) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override { activateIndex(index); }
  const char* headerTitle() const override;
  void drawEmpty(const Rect& area) override;
  int bottomBand() const override;
  void drawBottomBand(const Rect& area) override;
  void work() override;

 private:
  bool read();
  static constexpr int MAX = 16;
  audio::LeDevice rows_[MAX];
  int count_ = 0;
  bool searching_ = false;
  uint32_t polledAt_ = 0;
};
#endif

#endif
