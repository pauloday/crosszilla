#pragma once

#include <string>

#include "activities/util/KeyboardEntryActivity.h"
#include "components/theme/Theme.h"

// Where a mail or a text is written: the icon strip, a title with the way back, content of its own, the typed text and
// the keys, whose last one sends it.
class WritingActivity : public KeyboardEntryActivity {
 protected:
  WritingActivity(std::string name, GfxRenderer& renderer, MappedInputManager& mappedInput, const size_t maxLength)
      : KeyboardEntryActivity(std::move(name), renderer, mappedInput, maxLength) {}

  virtual std::string title() const = 0;
  // Between the title and the keys.
  virtual void drawContent(const Rect& area) = 0;
  // Loop task: a swipe over the content.
  virtual void turn(int pages) {}
  Rect contentArea() const;

  void drawAround() final;
  bool handleAround() final;
  void onBackButton() override { finish(); }
  const char* doneLabel() const final;

 private:
  Theme::LibraryHeaderLayout header_;
};
