#include "MailWriteActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <cstdio>

#include "MailSync.h"
#include "Mailbox.h"
#include "components/StatusLine.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
constexpr size_t TEXT_MAX = 8000;
// Design px.
constexpr int SIDE = 16;
constexpr int SUBJECT = 44;
constexpr int ABOVE_TEXT = 10;
}  // namespace

MailWriteActivity::MailWriteActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Mailbox& mailbox,
                                     Draft draft)
    : WritingActivity("MailWrite", renderer, mappedInput, TEXT_MAX), mailbox_(mailbox), draft_(std::move(draft)) {}

std::string MailWriteActivity::title() const {
  if (draft_.name.empty()) return draft_.to;
  char text[96];
  // "Reply to Anna"
  snprintf(text, sizeof(text), tr(STR_MAIL_REPLY_TO), draft_.name.substr(0, draft_.name.find(' ')).c_str());
  return text;
}

KeyboardEntryActivity::Entry MailWriteActivity::entry() const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  Rect area = contentArea();
  const int above = D(ABOVE_TEXT) + (inLandscape() ? 0 : D(SUBJECT));
  return Entry{Rect(area.x + D(SIDE), area.y + above, area.width - 2 * D(SIDE), area.height - above), /*lines=*/true};
}

void MailWriteActivity::drawContent(const Rect& area) {
  if (inLandscape()) return;
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  constexpr auto BOLD = EpdFontFamily::BOLD;
  const std::string subject =
      renderer.truncatedText(UI_10_FONT_ID, draft_.subject.c_str(), area.width - 2 * D(SIDE), BOLD);
  renderer.drawText(UI_10_FONT_ID, area.x + D(SIDE),
                    area.y + (D(SUBJECT) - renderer.getLineHeight(UI_10_FONT_ID)) / 2, subject.c_str(), true, BOLD);
  themeDottedHLine(renderer, area.x, area.y + D(SUBJECT), area.width, D(1));
}

void MailWriteActivity::onDone() {
  if (typed().find_first_not_of(' ') == std::string::npos) {
    openKeys(false);
    return;
  }
  bool kept;
  {
    RenderLock lock(*this);
    kept = mailbox_.queue(draft_.from, draft_.to, draft_.subject, typed(), draft_.answers);
  }
  if (!kept) {
    statusline::set(tr(STR_SD_CARD_ERROR), statusline::Tone::Note, statusline::NOTE_MS);
    requestWholeFrame();
    return;
  }
  auto screen = mailsync::screen(renderer, mappedInput, mailbox_, mailsync::What::Send, draft_.from);
  if (!screen) {
    finish();
    return;
  }
  leaveKeys();
  // Sent or not, it is out of this screen's hands: what could not be sent waits in the outbox.
  startActivityForResult(std::move(screen), [](const ActivityResult&) { finish(); });
}
