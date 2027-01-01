#pragma once

#include <functional>
#include <string>
#include <vector>

#include "Connections.h"
#include "activities/Activity.h"
#include "activities/wiki/LocalStrip.h"
#include "components/ListPager.h"

class Mailbox;
class WikiSources;

// The connections of the local internet: each file with its connections under it. A tap on a box turns a file or a
// connection on or off, a tap on the name of a connection opens its details. In the header, the plus makes a new one and
// the arrows connect what is on.
class ConnectionsActivity final : public Activity {
 public:
  // `leave` is called when a button of the bar is tapped, before this screen closes.
  ConnectionsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, WikiSources& sources,
                      std::function<void(localstrip::Button)> leave);

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  navstrip::Place place() const override { return navstrip::Place::Wiki; }
  bool repeat(const screenstate::Step& step, const std::string& child) override;

 private:
  struct Row {
    int file = 0;
    int connection = -1;  // -1: the row of the file
    int height = 0;       // with the line above, where a file comes after connections
    bool gap = false;
  };
  struct Layout {
    Rect list;
    Rect strip;  // empty on a landscape screen
    ListPages pages;
  };
  // The caller holds the render lock for these two.
  void listRows();
  Layout layout() const;

  void handleTap(int x, int y);
  void turn(int pages);
  void toggle(const Row& row);
  void openNew();
  bool openDetails(const std::string& key);
  void connect();
  void drawFile(const Row& row, const Rect& cell, bool cursor);
  void drawConnection(const Row& row, const Rect& cell, bool cursor);

  WikiSources& sources_;
  connections::Connections& connections_;
  Mailbox& mailbox_;
  const std::function<void(localstrip::Button)> leave_;
  std::vector<Row> rows_;
  int page_ = 0;
  int cursor_ = 0;
  ListPager pager_;
};
