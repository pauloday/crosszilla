#pragma once

#include <functional>
#include <string>

#include "activities/Activity.h"
#include "components/OptionPopup.h"
#include "components/theme/Theme.h"

class ConfirmationActivity : public Activity {
 private:
  // Input data
  std::string heading;
  std::string body;
  std::string cancelLabel;
  std::string confirmLabel;

  OptionPopup confirmPopup;

  // A full page instead of the sheet (a notice to read, not a quick yes/no). `pageTitle` goes in
  // the header; heading, body and the confirm button use the message layout. Back cancels.
  const char* pageTitle = nullptr;
  Theme::EmptyIcon pageIcon = Theme::EmptyIcon::None;
  bool asPage() const;

 public:
  ConfirmationActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const std::string& heading,
                       const std::string& body, const std::string& cancelLabel = {},
                       const std::string& confirmLabel = {});

  // Shows the confirmation as a full page (see asPage()).
  void showAsPage(const char* title, Theme::EmptyIcon icon) {
    pageTitle = title;
    pageIcon = icon;
  }

  void onEnter() override;
  void loop() override;
  void render(RenderLock&& lock) override;
};
