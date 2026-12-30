#pragma once

#include <functional>
#include <vector>

#include "Connections.h"
#include "activities/Activity.h"
#include "activities/wiki/LocalStrip.h"
#include "components/ListPager.h"

class Mailbox;

// The connections of the local internet: the file they are in, which opens the list of files, and a row for each. A tap
// on the box turns one on or off, a tap on its name opens its details. The arrows in the header connect what is on.
class ConnectionsActivity final : public Activity {
 public:
  // `changed` is called when another connection is on or the file is another, `leave` when a button of the bar is
  // tapped, before this screen closes.
  ConnectionsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, connections::Connections& connections,
                      Mailbox& mailbox, std::function<void()> changed, std::function<void(localstrip::Button)> leave)
      : Activity("Connections", renderer, mappedInput),
        connections_(connections),
        mailbox_(mailbox),
        changed_(std::move(changed)),
        leave_(std::move(leave)) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  navstrip::Place place() const override { return navstrip::Place::Wiki; }
  bool repeat(const screenstate::Step& step, const std::string& child) override;

 private:
  struct Layout {
    Rect file;   // the row of the file
    Rect list;   // the connections
    Rect strip;  // empty on a landscape screen
    int rowHeight = 1;
    int rows = 1;  // on a page
    bool paged = false;
  };
  Layout layout() const;
  bool canConnect() const;
  void handleTap(int x, int y);
  void turn(int pages);
  void toggle(int index);
  void openFiles();
  bool openDetails(const std::string& name);
  void connect();

  connections::Connections& connections_;
  Mailbox& mailbox_;
  const std::function<void()> changed_;
  const std::function<void(localstrip::Button)> leave_;
  int top_ = 0;
  int cursor_ = 0;  // 0: the file
  ListPager pager_;
};
