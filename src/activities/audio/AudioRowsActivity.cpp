#include "AudioRowsActivity.h"

#if CROSSFADE_AUDIO

#include <GfxRenderer.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "AudioPlayerActivity.h"
#include "AudioService.h"
#include "AudioUi.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "audio/ListenRules.h"
#include "components/InputFeedback.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "components/icons/kaftIcons.h"
#include "components/themes/kaft/KaftTheme.h"
#include "fontIds.h"

namespace fui = freeink::ui;

namespace {
constexpr int BAR_HEIGHT = 64;  // design px
constexpr int BAR_COVER = 40;
constexpr int BAR_PAD = 16;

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
  barShown_ = hasNowBar() && audio::Player::get().active();
}

void AudioRowsActivity::onExit() {
  audioservice::screenOpen(false);
  covers.clear();
  UiListActivity::onExit();
}

const AudioRowsActivity::Row* AudioRowsActivity::row(const int index) const {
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

BaseTheme::ListRowSpec::Cover AudioRowsActivity::rowCover(const int index, const char*& path) const {
  const Row* r = row(index);
  if (!r || !r->picture) return BaseTheme::ListRowSpec::Cover::None;
  path = r->coverPath;
  return r->coverState;
}

int AudioRowsActivity::nowBarHeight() const { return barShown_ ? designToLogical(renderer, BAR_HEIGHT) : 0; }

int AudioRowsActivity::headerHeight() const { return UITheme::getInstance().getMetrics().headerHeight; }

Rect AudioRowsActivity::listArea() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const int top = metrics.topPadding + headerHeight();
  int bottom = content.y + content.height - bottomBand() - nowBarHeight();
  if (!mappedInput.hasTouch()) bottom -= metrics.buttonHintsHeight;
  return Rect{content.x, top, content.width, std::max(0, bottom - top)};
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
  const bool themed = prepareThemedRows(props);
  syncListViewport(screen, props);

  // Only the rows on screen are read (songs come from the card), and one more for the clipped row at the bottom.
  first_ = props.topIndex;
  const int cap = std::max<int>(1, nav.visibleRows) + 2;
  const int shown = std::min(cap, count - first_);
  rows_.assign(static_cast<size_t>(std::max(0, shown)), Row{});
  items_.assign(rows_.size(), fui::ListItem{});
  for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
    Row& r = rows_[i];
    fillRow(first_ + i, r);
    if (r.picture) {
      r.coverState = audioart::find(renderer, r.cover, audioart::LIST, covers, r.coverPath, sizeof(r.coverPath));
    }
    fui::ListItem& item = items_[i];
    item.label = r.title.c_str();
    if (!r.subtitle.empty()) item.subtitle = r.subtitle.c_str();
    if (!r.value.empty()) item.value = r.value.c_str();
    if (!r.heading.empty()) item.sectionHeading = r.heading.c_str();
    item.actionValue = static_cast<int16_t>(first_ + i);
  }
  props.items = items_.data();
  props.itemsWindowFirst = static_cast<uint16_t>(first_);
  props.itemsWindowCount = static_cast<uint16_t>(items_.size());
  drawRows(screen, props, themed);
}

void AudioRowsActivity::drawNowBar() {
  barHit_ = barButton_ = Rect{0, 0, 0, 0};
  if (!barShown_) return;
  audio::NowPlaying np;
  audio::Player::get().snapshot(np);
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const Rect area = listArea();
  const Rect bar{area.x, area.y + area.height, area.width, nowBarHeight()};
  renderer.fillRect(bar.x, bar.y, bar.width, bar.height, false);
  kaftGrayFill(renderer, bar.x, bar.y, bar.width, d(1), KaftShade::DIVIDER);

  const int side = d(BAR_COVER);
  const int y = bar.y + (bar.height - side) / 2;
  char path[128];
  const auto cover = audioart::find(renderer, np.cover, BAR_COVER, covers, path, sizeof(path));
  audioui::drawCover(renderer, Rect{bar.x + d(BAR_PAD), y, side, side}, cover, path,
                     audioui::placeholderFor(np.source));

  const int target = d(BAR_HEIGHT);
  barButton_ = Rect{bar.x + bar.width - target, bar.y, target, bar.height};
  const int icon = d(24);
  drawMaskArt(renderer, np.state == audio::PlayState::Playing ? icon_k_pause : icon_k_play, KAFT_ICON_SRC,
              bar.x + bar.width - d(BAR_PAD) - icon, bar.y + (bar.height - icon) / 2, icon);

  const int tx = bar.x + d(BAR_PAD) + side + d(12);
  const int tw = barButton_.x - tx;
  const int lh = d(20);
  const char* second = np.artist[0] ? np.artist : np.album;
  int ty = bar.y + (bar.height - (second[0] ? 2 : 1) * lh) / 2 + (lh - renderer.getLineHeight(UI_10_FONT_ID)) / 2;
  audioui::drawLine(renderer, UI_10_FONT_ID, np.title, tx, ty, tw, true, KaftShade::INK);
  if (second[0]) {
    ty += lh;
    audioui::drawLine(renderer, UI_10_FONT_ID, second, tx, ty, tw, false, KaftShade::SECONDARY);
  }
  barHit_ = bar;
  inputfeedback::target(renderer, bar);
  inputfeedback::target(renderer, barButton_);
}

void AudioRowsActivity::drawFooter() {
  drawNowBar();
  const Rect content = UITheme::getContentArea(renderer);
  if (const int band = bottomBand()) {
    const int hints = mappedInput.hasTouch() ? 0 : UITheme::getInstance().getMetrics().buttonHintsHeight;
    drawBottomBand(Rect{0, content.y + content.height - hints - band, renderer.getScreenWidth(), band});
  }
  UiListActivity::drawFooter();
}

bool AudioRowsActivity::handleCustomInput() {
  if (popup.handleInput(mappedInput, [this] { requestUpdate(); })) return true;
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return false;
  Rect bar;
  Rect button;
  {
    RenderLock lock(*this);
    bar = barHit_;
    button = barButton_;
  }
  if (audioui::contains(button, x, y)) {
    haptic_feedback::touchAction();
    audio::Player::get().togglePause();
    return true;
  }
  if (audioui::contains(bar, x, y)) {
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

void AudioRowsActivity::loop() {
  work();
  audio::Player& player = audio::Player::get();
  const bool active = hasNowBar() && player.active();
  if (player.version() != playerVersion_ || active != barShown_) {
    playerVersion_ = player.version();
    audio::NowPlaying np;
    player.snapshot(np);
    const uint32_t face = faceOf(np);
    if (face != playerFace_ || active != barShown_) {
      {
        RenderLock lock(*this);
        playerFace_ = face;
        barShown_ = active;
      }
      playerChanged();
      requestUpdate();
    }
  }
  if (covers.step()) requestUpdate();
  UiListActivity::loop();
}

void AudioRowsActivity::render(RenderLock&& lock) {
  if (popup.processRender(renderer, mappedInput)) return;
  UiListActivity::render(std::move(lock));
}

#endif  // CROSSFADE_AUDIO
