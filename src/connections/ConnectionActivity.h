#pragma once

#include <functional>
#include <string>

#include "Connections.h"
#include "activities/Activity.h"
#include "components/theme/Theme.h"

class Mailbox;

// One connection: whether it is on, its address, when it last worked, what came from it, and what is wrong with it. The
// arrows in the header connect it.
class ConnectionActivity final : public Activity {
 public:
  ConnectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, connections::Connections& connections,
                     Mailbox& mailbox, std::string name, std::function<void()> changed)
      : Activity("Connection", renderer, mappedInput),
        connections_(connections),
        mailbox_(mailbox),
        name_(std::move(name)),
        changed_(std::move(changed)) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  navstrip::Place place() const override { return navstrip::Place::Wiki; }

 private:
  // The caller holds the render lock.
  int index() const { return connections_.find(name_); }
  bool canConnect() const;
  Rect onRow() const;
  void toggle();
  void connect();

  connections::Connections& connections_;
  Mailbox& mailbox_;
  const std::string name_;
  const std::function<void()> changed_;
};
