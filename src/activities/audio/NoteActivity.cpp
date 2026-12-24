#include "NoteActivity.h"

#if CROSSFADE_AUDIO && CROSSPOINT_VOICE_NOTES

#include <GfxRenderer.h>
#include <I18n.h>

#include "AudioUi.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "audio/AudioPlayer.h"
#include "components/InputFeedback.h"
#include "components/StatusLine.h"
#include "components/UITheme.h"
#include "components/icons/kaftIcons.h"
#include "components/themes/kaft/KaftTheme.h"
#include "fontIds.h"
#include "voice/NoteRecorder.h"

namespace {
// design px, as the now-playing bar of the lists
constexpr int BAR_HEIGHT = 64;
constexpr int BAR_PAD = 16;
constexpr int ICON = 24;
constexpr int GAP = 12;
}  // namespace

bool NoteActivity::loaded() const {
  const audio::Player& player = audio::Player::get();
  return player.source() == audio::Source::Book && player.active() && player.book() && path_ == player.book()->path();
}

bool NoteActivity::playing() const { return loaded() && audio::Player::get().playing(); }

void NoteActivity::onExit() {
  if (loaded()) audio::Player::get().stop();
  DictionaryDefinitionActivity::onExit();
}

void NoteActivity::togglePlay() {
  audio::Player& player = audio::Player::get();
  if (loaded()) {
    player.togglePause();
    return;
  }
  voice::recorder::stop();
  if (player.playBook(path_.c_str())) return;
  statusline::set(tr(STR_AUDIO_CANNOT_PLAY), statusline::Tone::Note, statusline::NOTE_MS);
  requestUpdate();
}

int NoteActivity::footHeight() const { return designToLogical(renderer, BAR_HEIGHT); }

Rect NoteActivity::bar() const {
  const Rect content = UITheme::getContentArea(renderer);
  const int hints = mappedInput.hasTouch() ? 0 : UITheme::getInstance().getMetrics().buttonHintsHeight;
  return Rect{content.x, content.y + content.height - hints - footHeight(), content.width, footHeight()};
}

void NoteActivity::drawFoot() {
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const Rect b = bar();
  kaftGrayFill(renderer, b.x, b.y, b.width, d(1), KaftShade::DIVIDER);
  const int icon = d(ICON);
  drawMaskArt(renderer, shownPlaying_ ? icon_k_pause : icon_k_play, KAFT_ICON_SRC, b.x + d(BAR_PAD),
              b.y + (b.height - icon) / 2, icon);

  char length[16];
  audioui::clockLabel(lengthMs_, length, sizeof(length));
  const int lengthWidth = renderer.getTextWidth(UI_10_FONT_ID, length);
  const int lengthX = b.x + b.width - d(BAR_PAD) - lengthWidth;
  const int textX = b.x + d(BAR_PAD) + icon + d(GAP);
  const int textY = b.y + (b.height - renderer.getLineHeight(UI_10_FONT_ID)) / 2;
  audioui::drawLine(renderer, UI_10_FONT_ID, tr(STR_NOTES_ORIGINAL), textX, textY, lengthX - d(GAP) - textX, true,
                    KaftShade::INK);
  audioui::drawLine(renderer, UI_10_FONT_ID, length, lengthX, textY, lengthWidth, false, KaftShade::SECONDARY);
  inputfeedback::target(renderer, b);
}

bool NoteActivity::handleFoot() {
  // The recording ends by itself, and earphones can pause it.
  if (const bool now = playing(); now != shownPlaying_) {
    {
      RenderLock lock(*this);
      shownPlaying_ = now;
    }
    requestUpdate();
  }
  int x = 0;
  int y = 0;
  const bool tapped = mappedInput.wasScreenTapped(x, y) && audioui::contains(bar(), x, y);
  if (!tapped && !mappedInput.wasReleased(MappedInputManager::Button::Confirm)) return false;
  if (tapped) haptic_feedback::touchAction();
  togglePlay();
  return true;
}

const char* NoteActivity::confirmLabel() const { return tr(STR_AUDIO_PLAY_PAUSE); }

#endif
