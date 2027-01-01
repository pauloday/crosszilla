#pragma once

#include <I18n.h>

#include <string>
#include <vector>

#include "activities/UiListActivity.h"

// The addresses that are on, to choose the one that a new mail goes from. A tap writes it to `from` and closes the list.
class MailFromActivity final : public UiListActivity {
 public:
  struct Address {
    std::string name;  // of its connection
    std::string address;
  };
  MailFromActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::vector<Address> all, std::string& from)
      : UiListActivity("MailFrom", renderer, mappedInput), all_(std::move(all)), from_(from) {}
  void onEnter() override;
  navstrip::Place place() const override { return navstrip::Place::Wiki; }

 private:
  int listCount() const override { return static_cast<int>(all_.size()); }
  bool rowChosen(const int index) const override { return all_[index].address == from_; }
  const char* headerTitle() const override { return tr(STR_MAIL_FROM); }
  bool headerBattery() const override { return true; }
  uint8_t rowSubtitleLines() const override { return 1; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;

  const std::vector<Address> all_;
  std::string& from_;
  std::vector<freeink::ui::ListItem> items_;
};
