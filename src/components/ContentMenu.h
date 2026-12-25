#pragma once

#include <ArduinoJson.h>
#include <memory>
#include <string>
#include <vector>

#include "activities/reader/ReaderToolbarUi.h"
#include "components/NavStrip.h"

class GfxRenderer;
class MappedInputManager;

// The menu over a map or a wiki article, in the look of the book's: the icon strip in the header band, the quick
// settings, the content dimmed, and a sheet with tiles or a list (map areas), in pages when it is long.
//
// The host draws its content only when pageReady() says so, then calls finishFrame() and show(). The content
// is kept while the menu is up, so opening, paging and closing do not draw it again.
//
// A sheet with `overContent` has rows only: the content above it stays as it is, header included, and a tap there
// closes the sheet.
class ContentMenu {
 public:
  struct Row {
    std::string label;
    std::string value;   // over the content, one that is too long goes below the label, on more rows if it must
    bool child = false;  // belongs to the row above
    int id = -1;         // Choice::row; -1: its number in the list
  };
  struct Tile {
    const MaskArt* icon = nullptr;
    std::string label;
    bool on = false;
  };
  struct Sheet {
    std::string title;  // of a sheet opened from the first one: it has a back arrow
    std::vector<Tile> tiles;
    std::vector<Row> rows;
    std::string caption;  // below the rows
    std::string foot;     // at the edge of the screen, like the chapter in the book's menu
    TitleFoot titleFoot;  // in place of `foot`
    int bottomReserve = 0;  // paper left at the foot for a status bar the host draws itself
    int current = 0;          // opens on the page that holds this row
    bool overContent = false;
  };
  struct Choice {
    bool handled = false;  // the frame has to be drawn again
    int tile = -1;
    int row = -1;
    bool back = false;
    bool toPlace = false;
    navstrip::Place place = navstrip::Place::Books;
  };

  ContentMenu(GfxRenderer& renderer, navstrip::Place here) : renderer_(renderer), here_(here) {}

  // Loop task. The host asks for a redraw after open(), close() and every handled input.
  bool isOpen() const { return ui_ != nullptr; }
  // Also from one sheet to another.
  void open(Sheet sheet);
  void close();
  // A choice leaves the menu open: the host closes it, or goes to another screen.
  // Where an `overContent` sheet starts at its tallest page; logical px.
  int top() const { return top_; }
  Choice handleInput(MappedInputManager& input);
  void setTileOn(size_t tile, bool on);
  // The page of the open sheet and the cursor on it, for a start that opens it again (ScreenState.h).
  void saveView(JsonObject out) const;
  void restoreView(JsonObjectConst in);
  // Goes to another part of the reader.
  void leaveFor(navstrip::Place place);

  // Render task. True when the frame already holds the content; `unchanged` says that it is still the right one.
  bool pageReady(bool unchanged);
  void finishFrame();
  // Shows the frame: a menu that opens, changes or closes takes a shorter one.
  void show();
  // The render lock is held. Gives back the kept content.
  void release();

 private:
  int pages() const { return static_cast<int>(pageStarts_.size()) - 1; }
  int rowsPerPage() const;
  void layOut();
  void wrapRows();
  ReaderToolbarUi::Item itemOf(const Row& row) const;
  void turn(int delta);
  void buildSheet();

  GfxRenderer& renderer_;
  const navstrip::Place here_;
  std::unique_ptr<ReaderToolbarUi> ui_;
  Sheet sheet_;
  std::vector<int> pageStarts_{0, 0};
  int top_ = 0;
  int page_ = 0;
  bool kept_ = false;        // the content is stored beside the framebuffer
  bool erased_ = false;      // the frame takes the menu off the content
  bool clean_ = false;       // the framebuffer holds the content and nothing over it
  uint32_t cleanVisit_ = 0;  // of this screen visit: another screen draws over it
};
