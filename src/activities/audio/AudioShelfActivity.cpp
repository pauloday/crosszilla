#include "AudioShelfActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <memory>

#include "AudioFindActivity.h"
#include "AudioJobs.h"
#include "AudioListActivity.h"
#include "AudioModel.h"
#include "AudioTransferActivity.h"
#include "AudioUi.h"
#include "HapticFeedback.h"
#include "audio/MusicLibrary.h"
#include "audio/PodcastLibrary.h"
#include "components/FocusVisibility.h"
#include "components/InputFeedback.h"
#include "components/StatusLine.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/uiIcons.h"
#include "components/theme/ReaderMenu.h"
#include "fontIds.h"

namespace fui = freeink::ui;

namespace {
enum MusicTile : int { SHUFFLE, ARTISTS, SONGS, PLAYLISTS };
enum PodcastTile : int { LATEST, DOWNLOADS };
constexpr int STEP_FIND = 100;  // beside the tiles, for repeat()

// Design px.
constexpr int COLUMNS = 2;
constexpr int PAD = 16;
constexpr int TOP = 8;
constexpr int TEXT_GAP = 6;
constexpr int TEXT_LINE = 20;
constexpr int TEXT_LINES = 2;
constexpr int CELL = TOP + audioart::SHELF + TEXT_GAP + TEXT_LINES * TEXT_LINE;

// A long read shows how far it is this often.
constexpr uint32_t STATUS_EVERY_MS = 3000;

audio::podcast::Library& podcasts() { return audio::podcast::Library::get(); }

// Subscriptions whose feed has not been read yet have no show on the card.
int waitingFeed(int n) {
  for (int i = 0; i < podcasts().feedCount(); ++i) {
    if (podcasts().showForFeed(podcasts().feedUrl(i)) < 0 && n-- == 0) return i;
  }
  return -1;
}
int waitingFeeds() {
  int n = 0;
  while (waitingFeed(n) >= 0) ++n;
  return n;
}
}  // namespace

void AudioShelfActivity::onEnter() {
  if (music()) {
    audio::MusicLibrary::get().open();
  } else if (podcasts().loaded()) {
    load_ = Load::Done;
  }
  AudioRowsActivity::onEnter();
}

void AudioShelfActivity::onExit() {
  if (statusOn_) statusline::clear();
  AudioRowsActivity::onExit();
}

void AudioShelfActivity::status(const char* text) {
  if (text) {
    statusline::set(text);
    statusOn_ = true;
  } else if (statusOn_) {
    statusline::clear();
    statusOn_ = false;
  } else {
    return;
  }
  requestUpdate();
}

const char* AudioShelfActivity::headerTitle() const { return music() ? tr(STR_APP_MUSIC) : tr(STR_APP_PODCASTS); }

int AudioShelfActivity::listCount() const {
  if (music()) {
    auto& lib = audio::MusicLibrary::get();
    return lib.isOpen() ? static_cast<int>(lib.index().albumCount()) : 0;
  }
  return podcasts().loaded() ? podcasts().showCount() + waitingFeeds() : 0;
}

void AudioShelfActivity::fillRow(const int index, Row& row) {
  row.picture = true;
  if (music()) {
    audio::IndexAlbum album{};
    if (!audio::MusicLibrary::get().index().getAlbum(static_cast<uint32_t>(index), album)) return;
    row.title = album.name;
    AudioListActivity::albumCover(album, row.cover);
    return;
  }
  auto& lib = podcasts();
  if (index < lib.showCount()) {
    row.title = lib.show(index).rec.title;
    lib.showCover(index, row.cover);
    return;
  }
  const int feed = waitingFeed(index - lib.showCount());
  if (feed < 0) return;
  row.title = lib.feedName(feed)[0] ? lib.feedName(feed) : tr(STR_APP_PODCASTS);
  row.subtitle = tr(STR_PODCAST_NOT_UPDATED_YET);
}

std::string AudioShelfActivity::rowKey(const int index) const {
  if (!music()) return index < podcasts().showCount() ? std::string(podcasts().show(index).folder) : std::string();
  audio::IndexAlbum album{};
  if (!audio::MusicLibrary::get().index().getAlbum(static_cast<uint32_t>(index), album)) return {};
  return std::string(album.name) + "\n" + album.artist;
}

int AudioShelfActivity::tileCount() const { return listCount() == 0 ? 0 : music() ? 4 : 2; }

void AudioShelfActivity::openTile(const int tile) {
  using List = AudioListActivity::Kind;
  if (music() && tile == SHUFFLE) {
    if (audiomodel::shuffleLibrary()) showPlaying();
    return;
  }
  noteStep({screenstate::Step::Kind::Action, tile, {}});
  app.clearTapFlash();
  List kind = List::Latest;
  const char* title = tr(STR_PODCAST_LATEST_EPISODES);
  if (music()) {
    kind = tile == ARTISTS ? List::Artists : tile == SONGS ? List::Songs : List::Playlists;
    title = tile == ARTISTS ? tr(STR_MUSIC_ARTISTS) : tile == SONGS ? tr(STR_MUSIC_SONGS) : tr(STR_MUSIC_PLAYLISTS);
  } else if (tile == DOWNLOADS) {
    kind = List::Downloads;
    title = tr(STR_PODCAST_DOWNLOADS);
  }
  auto list = makeUniqueNoThrow<AudioListActivity>(renderer, mappedInput, kind, 0, title);
  if (!list) {
    LOG_ERR("AUDIO", "OOM: audio list");
    return;
  }
  startActivityForResult(std::move(list), [this](const ActivityResult&) { requestUpdate(); });
}

bool AudioShelfActivity::repeat(const screenstate::Step& step, const std::string& child) {
  if (step.kind != screenstate::Step::Kind::Action || child == "AudioPlayer") {
    return AudioRowsActivity::repeat(step, child);
  }
  if (!music() && step.index == STEP_FIND) {
    findPodcasts();
    return true;
  }
  if (step.index < 0 || step.index >= tileCount() || (music() && step.index == SHUFFLE)) return false;
  openTile(step.index);
  return true;
}

void AudioShelfActivity::activateIndex(const int index) {
  using List = AudioListActivity::Kind;
  nav.selected = index;
  app.clearTapFlash();
  std::unique_ptr<AudioListActivity> list;
  if (music()) {
    audio::IndexAlbum album{};
    const auto id = static_cast<uint32_t>(index);
    if (!audio::MusicLibrary::get().index().getAlbum(id, album)) return;
    list = makeUniqueNoThrow<AudioListActivity>(renderer, mappedInput, List::Album, id, album.name);
  } else if (index >= podcasts().showCount()) {
    updatePodcasts();
    return;
  } else {
    list = makeUniqueNoThrow<AudioListActivity>(renderer, mappedInput, List::Show, static_cast<uint32_t>(index),
                                                podcasts().show(index).rec.title);
  }
  if (!list) {
    LOG_ERR("AUDIO", "OOM: audio list");
    return;
  }
  startActivityForResult(std::move(list), [this](const ActivityResult&) { requestUpdate(); });
}

void AudioShelfActivity::onRowLongPress(const int index) {
  app.clearTapFlash();
  if (music()) {
    activateIndex(index);
    return;
  }
  const int shows = podcasts().showCount();
  const int feed = index >= shows ? waitingFeed(index - shows) : -1;
  if (index >= shows && feed < 0) return;
  const std::string url = feed >= 0 ? podcasts().feedUrl(feed) : podcasts().show(index).rec.feedUrl;
  const std::string title = feed >= 0 ? podcasts().feedName(feed) : podcasts().show(index).rec.title;
  const char* options[] = {tr(STR_PODCAST_UPDATE_ALL), tr(STR_PODCAST_UNSUBSCRIBE)};
  popup.show(title.c_str(), options, 2, -1, [this, url](const int choice) {
    if (choice == 0) {
      updatePodcasts();
    } else if (choice == 1) {
      RenderLock lock(*this);
      podcasts().removeFeed(url.c_str());
      podcasts().load();
    }
    requestUpdate();
  });
  requestUpdate();
}

void AudioShelfActivity::findPodcasts() {
  auto screen = makeUniqueNoThrow<AudioFindActivity>(renderer, mappedInput, AudioFindActivity::What::Podcasts);
  if (!screen) {
    LOG_ERR("AUDIO", "OOM: finder");
    return;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_FIND, {}});
  startActivityForResult(std::move(screen), [this](const ActivityResult&) { requestUpdate(); });
}

void AudioShelfActivity::updatePodcasts() {
  auto transfer =
      makeUniqueNoThrow<AudioTransferActivity>(renderer, mappedInput, tr(STR_APP_PODCASTS), audiojobs::updateFeeds());
  if (!transfer) return;
  startActivityForResult(std::move(transfer), [this](const ActivityResult&) { requestUpdate(); });
}

int AudioShelfActivity::headerHeight() const {
  const int title = AudioRowsActivity::headerHeight();
  return tileCount() ? title + designToLogical(renderer, CELL_HEIGHT) + designToLogical(renderer, 1) : title;
}

void AudioShelfActivity::drawChrome() {
  AudioRowsActivity::drawChrome();
  for (Rect& r : tiles_) r = Rect{0, 0, 0, 0};
  find_ = refresh_ = Rect{0, 0, 0, 0};
  const int count = tileCount();
  if (!music() && !statusline::text()) {
    find_ = stripActionCell(renderer, count ? 2 : 1);
    stripAction(renderer, icon_cc_plus, count ? 2 : 1);
    if (count) {
      refresh_ = stripActionCell(renderer);
      stripAction(renderer, icon_k_refresh_cw);
    }
  }
  if (count == 0) return;
  struct Tile {
    const MaskArt* icon;
    const char* label;
  };
  const Tile musicTiles[] = {{&icon_k_shuffle, tr(STR_AUDIO_SHUFFLE)},
                             {&icon_k_user, tr(STR_MUSIC_ARTISTS)},
                             {&icon_k_music, tr(STR_MUSIC_SONGS)},
                             {&icon_k_list, tr(STR_MUSIC_PLAYLISTS)}};
  const Tile podcastTiles[] = {{&icon_k_clock, tr(STR_PODCAST_LATEST)}, {&icon_k_download, tr(STR_PODCAST_DOWNLOADS)}};
  const Tile* tiles = music() ? musicTiles : podcastTiles;
  const int width = renderer.getScreenWidth();
  const int height = designToLogical(renderer, CELL_HEIGHT);
  const int top = UITheme::getMetrics().topPadding + AudioRowsActivity::headerHeight();
  for (int i = 0; i < count; ++i) {
    const int x = width * i / count;
    tiles_[i] = Rect{x, top, width * (i + 1) / count - x, height};
    menuCell(renderer, tiles_[i], tiles[i].icon, tiles[i].label);
    inputfeedback::target(renderer, tiles_[i]);
  }
  themeDottedHLine(renderer, 0, top + height, width, designToLogical(renderer, 1));
}

bool AudioShelfActivity::handleTap(const int x, const int y) {
  Rect find;
  Rect refresh;
  {
    RenderLock lock(*this);
    find = find_;
    refresh = refresh_;
  }
  if (audioui::contains(find, x, y)) {
    haptic_feedback::touchAction();
    app.clearTapFlash();
    findPodcasts();
    return true;
  }
  if (audioui::contains(refresh, x, y)) {
    haptic_feedback::touchAction();
    app.clearTapFlash();
    updatePodcasts();
    return true;
  }
  for (int i = 0; i < MAX_TILES; ++i) {
    Rect tile;
    {
      RenderLock lock(*this);
      tile = tiles_[i];
    }
    if (!audioui::contains(tile, x, y)) continue;
    haptic_feedback::touchAction();
    openTile(i);
    return true;
  }
  return false;
}

int AudioShelfActivity::swipeRows(const int travel) {
  const int pageRows = std::max(1, (activeNav().inputPageRows() + COLUMNS - 1) / COLUMNS);
  return rowsForSwipeTravel(travel, cellHeight_.load(), pageRows) * COLUMNS;
}

void AudioShelfActivity::drawCell(const Rect& cell, const Row& row, const bool highlight) const {
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  if (highlight) themePlate(renderer, cell, d(8), true, true, false);
  const int side = d(audioart::SHELF);
  const int x = cell.x + d(PAD);
  int y = cell.y + d(TOP);
  audioui::drawCover(renderer, Rect{x, y, side, side}, row.coverState, row.coverPath,
                     audioui::placeholderFor(music() ? audio::Source::Music : audio::Source::Podcast));
  y += side + d(TEXT_GAP);
  const int textWidth = cell.width - d(PAD) - d(8);
  const int drop = (d(TEXT_LINE) - renderer.getLineHeight(UI_10_FONT_ID)) / 2;
  int left = TEXT_LINES;
  for (const auto& line :
       renderer.wrappedText(UI_10_FONT_ID, row.title.c_str(), textWidth, left - (row.subtitle.empty() ? 0 : 1),
                            EpdFontFamily::BOLD)) {
    audioui::drawLine(renderer, UI_10_FONT_ID, line.c_str(), x, y + drop, textWidth, true, Shade::INK);
    y += d(TEXT_LINE);
    --left;
  }
  if (left > 0) {
    audioui::drawLine(renderer, UI_10_FONT_ID, row.subtitle.c_str(), x, y + drop, textWidth, false, Shade::INK);
  }
}

// The covers are the items of the list: a page is some whole rows of them, and the row after that is cut off at the
// bottom to show that there is more.
void AudioShelfActivity::buildScreen(UiScreen& screen) {
  const Rect area = listArea();
  screen.setContentMarginFromScreen(
      fui::Insets{fui::clampI16(area.y), 0, fui::clampI16(renderer.getScreenHeight() - area.y - area.height), 0});
  const int count = listCount();
  if (count == 0) {
    drawEmpty(area);
    return;
  }
  const int cellHeight = designToLogical(renderer, CELL);
  cellHeight_ = cellHeight;
  const int pageRows = std::max(1, area.height / cellHeight);
  const int page = pageRows * COLUMNS;

  fui::ListProps props;
  props.count = static_cast<uint16_t>(std::min(count, 32000));
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch | fui::InputLongPress;
  prepareThemedRows(props);
  props.rowHeight = static_cast<int16_t>(std::max(1, area.height / page));
  const int previousTop = nav.top;
  syncListViewport(screen, props);

  // Buttons pull the view just far enough to show the selected cover. A swipe moves it by covers, which the list stops
  // short at the end, so it goes to a whole row in its direction.
  const int lastTopRow = std::max(0, (count + COLUMNS - 1) / COLUMNS - pageRows);
  int topRow = props.topIndex / COLUMNS;
  if (nav.followPending && props.selectedIndex >= 0) {
    const int selectedRow = props.selectedIndex / COLUMNS;
    topRow = std::clamp(previousTop / COLUMNS, std::max(0, selectedRow - pageRows + 1), selectedRow);
  } else if (props.topIndex > previousTop) {
    topRow = (props.topIndex + COLUMNS - 1) / COLUMNS;
  }
  const int top = std::clamp(topRow, 0, lastTopRow) * COLUMNS;
  nav.top = top;

  readRows(top, std::min(page + COLUMNS, count - top), audioart::SHELF);

  auto& frame = screen.frame();
  const int bottom = area.y + area.height;
  const int width = renderer.getScreenWidth() / COLUMNS;
  int drawn = 0;
  bool selectedDrawn = false;
  for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
    const int index = top + i;
    const Rect cell{i % COLUMNS * width, area.y + i / COLUMNS * cellHeight, width, cellHeight};
    if (cell.y >= bottom) break;
    const bool partial = cell.y + cell.height > bottom;
    const bool selected = !partial && nav.selected == index;
    selectedDrawn = selectedDrawn || selected;
    fui::State state = selected ? fui::StateSelected : fui::StateNormal;
    const fui::Rect hit{fui::clampI16(cell.x), fui::clampI16(cell.y), fui::clampI16(cell.width),
                        fui::clampI16(std::min(cell.height, bottom - cell.y))};
    if (partial) {
      // The cut-off row takes taps only when enough of it shows.
      if (hit.height >= UITheme::touchHeight(0)) {
        frame.hit(hit, props.action, items_[i].actionValue, fui::InputTouch, state);
      }
      const fui::Rect clip = frame.target().clipRect();
      frame.target().setClipRect(screen.body());
      drawCell(cell, *row(index), false);
      frame.target().setClipRect(clip);
      continue;
    }
    frame.hit(hit, props.action, items_[i].actionValue, props.inputMask, state);
    state = frame.stateFor(props.action, items_[i].actionValue, state);
    drawCell(cell, *row(index),
             fui::hasState(state, fui::StateFocused) || fui::hasState(state, fui::StateActive) ||
                 (fui::hasState(state, fui::StateSelected) && !focusvis::hidden()));
    ++drawn;
  }
  nav.onListRendered(static_cast<uint16_t>(top), static_cast<uint16_t>(drawn), selectedDrawn);
  if (drawn > 0) nav.drawnCount = props.count;
}

void AudioShelfActivity::drawEmpty(const Rect& area) {
  if (load_ != Load::Done) return;  // the status line says what is going on
  using Icon = Theme::EmptyIcon;
  if (music()) {
    GUI.drawEmptyState(renderer, area, Icon::Music, tr(STR_AUDIO_EMPTY_MUSIC), tr(STR_AUDIO_EMPTY_MUSIC_BODY));
  } else {
    GUI.drawEmptyState(renderer, area, Icon::Podcast, tr(STR_AUDIO_EMPTY_PODCASTS), tr(STR_AUDIO_EMPTY_PODCASTS_BODY));
  }
}

void AudioShelfActivity::loadMusic() {
  auto& lib = audio::MusicLibrary::get();
  if (load_ == Load::Waiting) {
    bool scan = false;
    {
      RenderLock lock(*this);
      scan = lib.checkForChanges() && lib.beginScan();
      if (!scan) lib.open();
    }
    load_ = scan ? Load::Scanning : Load::Done;
    statusAt_ = 0;
    if (!scan) requestUpdate();
    return;
  }
  bool more = false;
  {
    RenderLock lock(*this);
    more = lib.scanStep();
    if (!more) lib.open();
  }
  if (!more) {
    load_ = Load::Done;
    status(nullptr);
    requestUpdate();
  } else if (statusAt_ == 0 || millis() - statusAt_ >= STATUS_EVERY_MS) {
    statusAt_ = millis();
    char text[64];
    snprintf(text, sizeof(text), tr(STR_MUSIC_READING_FORMAT), lib.scanDone(), lib.scanTotal());
    status(text);
  }
}

void AudioShelfActivity::load() {
  if (load_ == Load::Done) return;
  if (music()) {
    loadMusic();
    return;
  }
  {
    RenderLock lock(*this);
    podcasts().load();
    load_ = Load::Done;
  }
  requestUpdate();
}

// A long read of new music goes on once the screen is up.
bool AudioShelfActivity::settle() {
  if (load_ == Load::Waiting) load();
  return load_ != Load::Waiting;
}

void AudioShelfActivity::work() {
  if (drawn_) load();  // the first frame goes out before the card is read
}

void AudioShelfActivity::render(RenderLock&& lock) {
  AudioRowsActivity::render(std::move(lock));
  drawn_ = true;
}
