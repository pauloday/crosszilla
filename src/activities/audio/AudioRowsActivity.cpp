#include "AudioRowsActivity.h"

#include <GfxRenderer.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "AudioPlayerActivity.h"
#include "AudioService.h"
#include "AudioUi.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "audio/ListenRules.h"
#include "components/InputFeedback.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "components/theme/Theme.h"

namespace fui = freeink::ui;

namespace {
// What the lists show of the player: another item, or play turned to pause.
uint32_t faceOf(const audio::NowPlaying& np) {
  uint32_t h = audio::rules::hashText(np.title, 2166136261u + static_cast<uint32_t>(np.state) * 7u);
  h = audio::rules::hashText(np.artist, h);
  return audio::rules::hashText(np.bookPath, h + static_cast<uint32_t>(np.index));
}
}  // namespace

void AudioRowsActivity::onEnter() {
  UiListActivity::onEnter();
  audioservice::screenOpen(true);
  // The first look at the player happens here, so that opening the screen is one frame.
  playerVersion_ = audio::Player::get().version();
  audio::NowPlaying np;
  audio::Player::get().snapshot(np);
  playerFace_ = faceOf(np);
  footShown_ = audio::Player::get().active();
}

void AudioRowsActivity::onExit() {
  audioservice::screenOpen(false);
  covers.clear();
  UiListActivity::onExit();
}

const AudioRowsActivity::Row* AudioRowsActivity::row(const int index) const {
  if (measured_ && index == measuredIndex_) return measured_;
  const int i = index - first_;
  return i >= 0 && i < static_cast<int>(rows_.size()) ? &rows_[i] : nullptr;
}

UIIcon AudioRowsActivity::rowIcon(const int index) const {
  const Row* r = row(index);
  return r ? r->icon : UIIcon::None;
}

UIIcon AudioRowsActivity::rowTrailingIcon(const int index) const {
  const Row* r = row(index);
  return r ? r->trailing : UIIcon::None;
}

bool AudioRowsActivity::rowMuted(const int index) const {
  const Row* r = row(index);
  return r && r->muted;
}

bool AudioRowsActivity::rowChosen(const int index) const {
  const Row* r = row(index);
  return r && r->chosen;
}

Theme::ListRowSpec::Cover AudioRowsActivity::rowCover(const int index, const char*& path) const {
  const Row* r = row(index);
  if (!r || !r->picture) return Theme::ListRowSpec::Cover::None;
  path = r->coverPath;
  return r->coverState;
}

int AudioRowsActivity::headerHeight() const { return UITheme::getMetrics().headerHeight; }

Rect AudioRowsActivity::listArea() const {
  const auto& metrics = UITheme::getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const int top = metrics.topPadding + headerHeight();
  const int bottom =
      (footShown_ ? renderer.getScreenHeight() - audioFootHeight(renderer, foot_) : content.y + content.height) -
      bottomBand();
  return Rect{content.x, top, content.width, std::max(0, bottom - top)};
}

void AudioRowsActivity::readRows(const int first, const int count, const int coverSize) {
  first_ = first;
  rows_.assign(static_cast<size_t>(std::max(0, count)), Row{});
  items_.assign(rows_.size(), fui::ListItem{});
  for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
    Row& r = rows_[i];
    fillRow(first_ + i, r);
    if (r.picture) {
      r.coverState = audioart::find(renderer, r.cover, coverSize, covers, r.coverPath, sizeof(r.coverPath));
    }
    items_[i] = itemOf(r, first_ + i);
  }
}

fui::ListItem AudioRowsActivity::itemOf(const Row& r, const int index) {
  fui::ListItem item;
  item.label = r.title.c_str();
  if (!r.subtitle.empty()) item.subtitle = r.subtitle.c_str();
  if (!r.value.empty()) item.value = r.value.c_str();
  if (!r.heading.empty()) item.sectionHeading = r.heading.c_str();
  item.actionValue = static_cast<int16_t>(index);
  return item;
}

int AudioRowsActivity::rowHeight(const fui::ListProps& props, const ThemedRowOptions& options, const int index,
                                 const int width) {
  Row r;
  fillRow(index, r);
  if (r.picture) r.coverState = Theme::ListRowSpec::Cover::Pending;  // as high as any other
  const fui::ListItem item = itemOf(r, index);
  fui::ListProps one = props;
  one.items = &item;
  one.itemsWindowFirst = static_cast<uint16_t>(index);
  one.itemsWindowCount = 1;
  measured_ = &r;
  measuredIndex_ = index;
  const int height = UiListActivity::rowHeight(one, options, index, width);
  measured_ = nullptr;
  return height;
}

void AudioRowsActivity::buildScreen(UiScreen& screen) {
  const Rect area = listArea();
  screen.setContentMarginFromScreen(
      fui::Insets{fui::clampI16(area.y), 0, fui::clampI16(renderer.getScreenHeight() - area.y - area.height), 0});
  const int count = listCount();
  if (count == 0) {
    rows_.clear();
    drawEmpty(area);
    return;
  }
  fui::ListProps props;
  props.count = static_cast<uint16_t>(std::min(count, 32000));
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch | fui::InputLongPress;
  prepareThemedRows(props);
  syncListViewport(screen, props);

  // Only the rows on screen are read (songs come from the card).
  const int first = props.topIndex;
  readRows(first, std::min<int>(nav.visibleRows, count - first), audioart::LIST);
  props.items = items_.data();
  props.itemsWindowFirst = static_cast<uint16_t>(first);
  props.itemsWindowCount = static_cast<uint16_t>(items_.size());
  drawRows(screen, props);
}

void AudioRowsActivity::drawNowFoot() {
  footHit_ = Rect{0, 0, 0, 0};
  if (!footShown_) return;
  const int height = audioFootHeight(renderer, foot_);
  const Rect foot{0, renderer.getScreenHeight() - height, renderer.getScreenWidth(), height};
  renderer.fillRect(foot.x, foot.y, foot.width, foot.height, false);
  themeAudioFoot(renderer, foot.y, foot_);
  footHit_ = foot;
  inputfeedback::target(renderer, foot);
}

void AudioRowsActivity::drawFooter() {
  drawNowFoot();
  if (const int band = bottomBand()) {
    const Rect list = listArea();
    drawBottomBand(Rect{0, list.y + list.height, renderer.getScreenWidth(), band});
  }
}

bool AudioRowsActivity::handleCustomInput() {
  if (popup.handleInput(mappedInput, [this] { requestUpdate(); })) return true;
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return false;
  Rect foot;
  {
    RenderLock lock(*this);
    foot = footHit_;
  }
  if (audioui::contains(foot, x, y)) {
    haptic_feedback::touchAction();
    openPlayer();
    return true;
  }
  return handleTap(x, y);
}

// The rows that open the player also start something in it: only the player is opened again.
bool AudioRowsActivity::repeat(const screenstate::Step& step, const std::string& child) {
  if (child != "AudioPlayer") return UiListActivity::repeat(step, child);
  if (!audio::Player::get().active()) return false;
  openPlayer();
  return true;
}

void AudioRowsActivity::openPlayer() {
  // A list opened from the player goes back to it.
  if (activityManager.popTo("AudioPlayer")) return;
  if (!stepNoted()) noteStep({screenstate::Step::Kind::Action, 0, {}});
  app.clearTapFlash();
  auto player = makeUniqueNoThrow<AudioPlayerActivity>(renderer, mappedInput);
  if (!player) {
    LOG_ERR("AUDIO", "OOM: player screen");
    return;
  }
  startActivityForResult(std::move(player), [this](const ActivityResult&) {
    audioservice::screenOpen(true);
    playerChanged();
    requestUpdate();
  });
}

void AudioRowsActivity::showPlaying() {
  app.clearTapFlash();
  activityManager.goToAudio();
}

void AudioRowsActivity::loop() {
  work();
  audio::Player& player = audio::Player::get();
  const bool active = player.active();
  if (player.version() != playerVersion_ || active != footShown_) {
    playerVersion_ = player.version();
    audio::NowPlaying np;
    player.snapshot(np);
    const uint32_t face = faceOf(np);
    if (face != playerFace_ || active != footShown_) {
      {
        RenderLock lock(*this);
        playerFace_ = face;
        footShown_ = active;
      }
      playerChanged();
      requestUpdate();
    }
  }
  if (footShown_ && player.playing() && !popup.isActive() && millis() - drawnAt_ >= drawAgainMs_) requestUpdate();
  if (covers.step()) requestUpdate();
  UiListActivity::loop();
}

void AudioRowsActivity::render(RenderLock&& lock) {
  if (popup.processRender(renderer, mappedInput)) return;
  if (footShown_) {
    audio::NowPlaying np;
    audio::Player::get().snapshot(np);
    foot_ = audioui::nowFoot(np);
    // Not more than once a minute: the list is drawn with it.
    drawAgainMs_ = std::max<uint32_t>(60000, audioui::positionEveryMs(np));
  }
  drawnAt_ = millis();
  UiListActivity::render(std::move(lock));
}

