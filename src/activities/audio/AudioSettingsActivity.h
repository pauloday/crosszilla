#pragma once

#include "AudioRowsActivity.h"
#include "AudioSettingRows.h"
#ifndef SIMULATOR
#include "audio/LeAudioLink.h"
#endif

// The audio settings on a screen of their own, which the player opens. The settings list has the same rows.
class AudioSettingsActivity final : public AudioRowsActivity {
 public:
  AudioSettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : AudioRowsActivity("AudioSettings", renderer, mappedInput) {}
  void onEnter() override;

 protected:
  int listCount() const override { return rows_.count(); }
  void fillRow(int index, Row& row) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override { activateIndex(index); }
  std::string rowKey(int index) const override { return std::to_string(rows_.key(index)); }
  const char* headerTitle() const override;
  void work() override;

 private:
  void changed();
  void findDevices();

  AudioSettingRows rows_{popup, [this] { changed(); }, [this] { findDevices(); }};
};

#ifndef SIMULATOR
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

