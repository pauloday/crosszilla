#include "ConfirmationActivity.h"

#include <I18n.h>

#include "HalDisplay.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"

ConfirmationActivity::ConfirmationActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                           const std::string& heading, const std::string& body,
                                           const std::string& cancelLabel, const std::string& confirmLabel)
    : Activity("Confirmation", renderer, mappedInput),
      heading(heading),
      body(body),
      cancelLabel(cancelLabel),
      confirmLabel(confirmLabel) {}

bool ConfirmationActivity::asPage() const { return pageTitle && UITheme::getInstance().isKaft(); }

void ConfirmationActivity::onEnter() {
  Activity::onEnter();
  if (asPage()) {
    requestUpdate(true);
    return;
  }

  // Both texts live inside the dialog: the heading as its caption and the
  // subject (a book title) as the wrapping headline beneath it. No
  // pre-truncation — the dialog wraps both to its own width.
  // A confirmation is a clean page, never an overlay on the host's sheet.
  const char* options[] = {
      cancelLabel.empty() ? I18N.get(StrId::STR_CANCEL) : cancelLabel.c_str(),
      confirmLabel.empty() ? I18N.get(StrId::STR_CONFIRM) : confirmLabel.c_str(),
  };
  confirmPopup.show(heading.c_str(), body.c_str(), options, 2, -1, [this](int idx) {
    ActivityResult res;
    res.isCancelled = (idx != 1);
    setResult(std::move(res));
    finish();
  });

  requestUpdate(true);
}

void ConfirmationActivity::render(RenderLock&& lock) {
  renderer.clearScreen();

  if (asPage()) {
    const auto& metrics = UITheme::getInstance().getMetrics();
    GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight}, pageTitle);
    drawMessageScreen(renderer, pageIcon, heading.c_str(), body.c_str(),
                      confirmLabel.empty() ? I18N.get(StrId::STR_CONFIRM) : confirmLabel.c_str(), true);
    renderer.displayBuffer(HalDisplay::RefreshMode::FAST_REFRESH);
    return;
  }

  if (confirmPopup.processRender(renderer, mappedInput)) return;

  renderer.displayBuffer(HalDisplay::RefreshMode::FAST_REFRESH);
}

void ConfirmationActivity::loop() {
  if (asPage()) {
    const StatusConfirm choice = statusConfirmInput(renderer, mappedInput);
    if (choice == StatusConfirm::None) return;
    ActivityResult res;
    res.isCancelled = choice == StatusConfirm::Cancel;
    setResult(std::move(res));
    finish();
    return;
  }
  if (confirmPopup.handleInput(mappedInput, [this] {
        if (confirmPopup.isActive()) requestUpdate();
      }))
    return;

  // Popup dismissed without a selection (Back button or tap outside): cancel.
  ActivityResult res;
  res.isCancelled = true;
  setResult(std::move(res));
  finish();
}
