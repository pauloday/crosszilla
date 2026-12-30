#pragma once

#include <I18n.h>

#include <string>
#include <vector>

#include "Connections.h"
#include "activities/UiListActivity.h"

// The files in /connections, the one that is used with a dot. A tap uses another one and closes the list.
class ConnectionFilesActivity final : public UiListActivity {
 public:
  ConnectionFilesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, connections::Connections& connections)
      : UiListActivity("ConnectionFiles", renderer, mappedInput), connections_(connections) {}
  void onEnter() override;
  navstrip::Place place() const override { return navstrip::Place::Wiki; }

 private:
  int listCount() const override { return static_cast<int>(files_.size()); }
  bool rowChosen(const int index) const override { return files_[index].name == connections_.file().name; }
  const char* headerTitle() const override { return tr(STR_CONNECTIONS_CHOOSE); }
  bool headerBattery() const override { return true; }
  uint8_t rowSubtitleLines() const override { return 1; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;

  connections::Connections& connections_;
  std::vector<connections::Connections::File> files_;
  std::vector<std::string> about_;
  std::vector<std::string> changed_;
  std::vector<freeink::ui::ListItem> items_;
};
