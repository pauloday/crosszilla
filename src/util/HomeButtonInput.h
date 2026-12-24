#pragma once

#include <cstdint>

// Persisted indices: append actions without reordering existing values.
enum class HomeButtonAction : uint8_t {
  Home,
  Ignore,
  NextPage,
  Refresh,
  Footnotes,
  Confirm,
  Sync,
  Bookmark,
  Dictionary,
  ReaderMenu,
  ToggleFrontlight,
  CreateClipping,
  FileBrowser,
  PlayPause,
  BookOrPage,  // reading: the next page; anywhere else: open the book
  PreviousPage,
  Count
};

// Settings offers a short list of actions. The nearest one on it for an action saved by an older version.
constexpr HomeButtonAction offeredAction(const HomeButtonAction action) {
  switch (action) {
    case HomeButtonAction::NextPage:
    case HomeButtonAction::Confirm:
      return HomeButtonAction::BookOrPage;
    case HomeButtonAction::ReaderMenu:
      return HomeButtonAction::Home;
    case HomeButtonAction::Footnotes:
    case HomeButtonAction::Sync:
    case HomeButtonAction::Dictionary:
    case HomeButtonAction::CreateClipping:
    case HomeButtonAction::FileBrowser:
      return HomeButtonAction::Ignore;
    default:
      return action;
  }
}

class HomeButtonInput {
 public:
  static constexpr uint32_t DOUBLE_TAP_MS = 350;

  HomeButtonAction update(uint32_t now, bool tapped, bool held, bool swiped, bool pressed, HomeButtonAction tap,
                          HomeButtonAction doubleTap, HomeButtonAction longPress) {
    if (swiped) {
      reset();
      return HomeButtonAction::Ignore;
    }
    if (held) {
      reset();
      return longPress;
    }
    if (pending && !secondContact && now - tappedAt > DOUBLE_TAP_MS) {
      pending = tapped;
      tappedAt = now;
      return tap;
    }
    if (pending && pressed) secondContact = true;
    if (!tapped) return HomeButtonAction::Ignore;
    if (doubleTap == HomeButtonAction::Ignore) {
      reset();
      return tap;
    }
    if (pending) {
      reset();
      return doubleTap;
    }
    pending = true;
    tappedAt = now;
    return HomeButtonAction::Ignore;
  }

  void reset() {
    pending = false;
    secondContact = false;
  }

 private:
  uint32_t tappedAt = 0;
  bool pending = false;
  bool secondContact = false;
};
