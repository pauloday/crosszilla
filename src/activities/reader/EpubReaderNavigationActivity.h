#pragma once

#include <Epub.h>

#include <memory>
#include <string>
#include <vector>

#include "BookmarkEntry.h"
#include "activities/Activity.h"
#include "components/OptionPopup.h"
#include "components/theme/Theme.h"

// Where to go in the book, in three views that the icons at the foot switch. The chapters and the clippings stand along
// a line that runs down the book, solid up to the page that is open, with a large dot there that can be dragged. The
// third view is a percentage, typed or set on a slider that has the whole book. Bookmarks are in the first and the third.
class EpubReaderNavigationActivity final : public Activity {
 public:
  // The page that is open.
  struct Here {
    float fraction = 0;  // of the book
    int percent = 0;     // as the menu shows it
    int toc = 0;         // its contents entry
    int chapter = 0;     // counted from 1, as the menu does
    int chapters = 0;
  };
  EpubReaderNavigationActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::shared_ptr<Epub> epub,
                               const Here& here, bool xray)
      : Activity("EpubReaderNavigation", renderer, mappedInput), epub_(std::move(epub)), here_(here), xray_(xray) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;

 private:
  enum class View : uint8_t { Chapters, Clippings, Percent };
  static constexpr int VIEWS = 3;
  enum class Part : uint8_t { View, Item, Bookmark, XRay, Key, Enter, Delete, Minus, Plus };
  struct Hit {
    Rect rect;
    Part part = Part::View;
    int index = 0;
  };
  // An entry of the line. The contents and the clippings are on the card, so each is read when it is first needed.
  struct Entry {
    bool read = false;
    int16_t spine = -1;
    float start = -1;  // where it is in the book; -1: not known yet
    int height = 0;    // to the next one; 0: not known yet
  };
  struct Shown {
    int index = 0;
    int y = 0;  // of its dot
  };

  int D(int px) const;
  bool landscape() const;
  Rect body() const;

  void cancel();
  void setView(View view);
  void loadBookmarks();
  void loadClippings();

  // The line.
  Entry& chapter(int index);
  float start(int index);
  float end(int index);  // where the next one starts
  std::vector<std::string> linesOf(int index);
  int height(int index);
  int lead();     // from the top of the view to the first dot
  int current();  // the entry that holds the open page; -1: before the first
  void scroll(int by);
  void showCurrent();

  bool drag();
  void tap(int x, int y);
  void longPress(int x, int y);
  void press(const Hit& hit);
  void open(int index);
  void openBookmark(int index);
  void goTo(float fraction);
  void setValue(int percent);
  void bookmarkActions(int index);
  void renameBookmark(int index);
  void confirmDelete(StrId question, void (EpubReaderNavigationActivity::*remove)(int), int index);
  void deleteBookmark(int index);
  void deleteClipping(int index);
  const char* bookmarkName(int index) const;

  void addHit(const Rect& rect, Part part, int index = 0);
  void icon(const uint8_t* mask, int middleX, int middleY, int size) const;
  void dot(int x, int y, int size) const;
  void drawHeader();
  void drawFoot();
  void drawLine();
  void drawPercent();
  Rect sliderTrack() const;

  std::shared_ptr<Epub> epub_;
  const Here here_;
  const bool xray_;
  View view_ = View::Chapters;
  std::vector<BookmarkEntry> bookmarks_;
  std::vector<int> bookmarkOrder_;  // through the book
  std::vector<Entry> chapters_;
  std::vector<Entry> clippings_;
  std::vector<int> clippingOrder_;  // through the book
  std::vector<Hit> hits_;           // of the frame on show
  std::vector<Shown> shown_;
  int first_ = 0;   // the first entry of the line in the view
  int offset_ = 0;  // how far that one is scrolled out of it
  int firstBookmark_ = 0;
  int value_ = -1;  // the percentage that is entered
  Rect track_;      // of the drag
  Rect handle_;     // what takes the finger for it
  int handleAt_ = 0;
  bool dragging_ = false;
  bool moved_ = false;
  int landedY_ = 0;
  int dragY_ = 0;
  OptionPopup popup_;
};
