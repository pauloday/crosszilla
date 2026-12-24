#pragma once

#include <functional>
#include <string>

#include "activities/Activity.h"
#include "components/OptionPopup.h"
#include "components/themes/BaseTheme.h"

class ConfirmationActivity : public Activity {
 private:
  // Input data
  std::string heading;
  std::string body;
  std::string cancelLabel;
  std::string confirmLabel;

  OptionPopup confirmPopup;

  // Kaft: a full page instead of the sheet (a notice to read, not a quick yes/no). `pageTitle` goes in
  // the header; heading, body and the confirm button use the message layout. Back cancels.
  const char* pageTitle = nullptr;
  BaseTheme::EmptyIcon pageIcon = BaseTheme::EmptyIcon::None;
  bool asPage() const;

 public:
  ConfirmationActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const std::string& heading,
                       const std::string& body, const std::string& cancelLabel = {},
                       const std::string& confirmLabel = {});

  // Shows the confirmation as a full page on Kaft (see asPage()); other themes keep the sheet.
  void showAsPage(const char* title, BaseTheme::EmptyIcon icon) {
    pageTitle = title;
    pageIcon = icon;
  }

  void onEnter() override;
  void loop() override;
  void render(RenderLock&& lock) override;
};
