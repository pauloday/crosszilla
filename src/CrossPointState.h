#pragma once
#include <ArduinoJson.h>
#include <PersistableStore.h>

#include <cstdint>
#include <string>

class CrossPointState : public PersistableStore<CrossPointState> {
  CrossPointState() = default;

  friend class PersistableStore<CrossPointState>;

 public:
  // What the reader opens to (ActivityManager::goHome).
  enum class Content : uint8_t { None, Book, Map, Wiki, Audio };

  static constexpr uint8_t SLEEP_AVOID_REPEAT_LOOKBACK = 5;

  std::string openEpubPath;
  uint32_t sleepLcgCount = 0;
  uint32_t sleepLcgState = 0;
  uint32_t sleepOverlayLcgCount = 0;
  uint32_t sleepOverlayLcgState = 0;
  uint8_t readerActivityLoadCount = 0;
  bool lastSleepFromReader = false;
  bool showBootScreen = true;
  Content lastContent = Content::None;  // the last one viewed
  Content lastRead = Content::None;     // the same without audio: where the audio screen goes back to

  uint8_t unreadNews = 0;  // bits of navstrip::News: for the icon of the local internet

  // The library's list: the shelf it is limited to and its order. The numbers are kept on the card.
  enum class BookFilter : uint8_t { Reading = 0, Unread = 1, Finished = 2, All = 255 };
  enum class BookOrder : uint8_t { Title = 0, Author = 1, Date = 2 };
  BookFilter libraryFilter = BookFilter::All;
  BookOrder libraryOrder = BookOrder::Title;

  // Notes what is on screen now, and saves it when it changed.
  void viewing(Content content);

  static const char* getFilePath() { return "/.crosspoint/state.json"; }
  void toJson(JsonDocument& doc) const;
  bool fromJson(JsonVariantConst doc);

  void getSleepLCG(uint32_t& seed, uint32_t& state, uint16_t& indexesLeft, uint16_t& indexesTotal) const;
  void getSleepOverlayLCG(uint32_t& seed, uint32_t& state, uint16_t& indexesLeft, uint16_t& indexesTotal) const;

  void setSleepLCG(uint32_t seed, uint32_t state, uint16_t indexesLeft, uint16_t indexesTotal);
  void setSleepOverlayLCG(uint32_t seed, uint32_t state, uint16_t indexesLeft, uint16_t indexesTotal);
};

#define APP_STATE CrossPointState::getInstance()
