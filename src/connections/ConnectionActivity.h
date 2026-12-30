#pragma once

#include <string>

#include "Connections.h"
#include "activities/Activity.h"
#include "components/theme/Theme.h"

class Mailbox;
class WikiSources;

// One connection: whether it is on, its address, when it last worked, what came from it, and what is wrong with it. The
// arrows in the header connect it.
class ConnectionActivity final : public Activity {
 public:
  ConnectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, WikiSources& sources, std::string key);

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  navstrip::Place place() const override { return navstrip::Place::Wiki; }

 private:
  // The caller holds the render lock.
  int index() const { return connections_.find(key_); }
  bool canConnect() const;
  Rect onRow() const;
  void toggle();
  void connect();

  WikiSources& sources_;
  connections::Connections& connections_;
  Mailbox& mailbox_;
  const std::string key_;
};
