#include "OpdsServerListActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <cstring>

#include "CrossPointSettings.h"
#include "ButtonChoiceActivity.h"
#include "MappedInputManager.h"
#include "OpdsServerStore.h"
#include "OpdsSettingsActivity.h"
#include "activities/ActivityManager.h"
#include "activities/browser/OpdsBookBrowserActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "util/OpdsFilename.h"

namespace fui = freeink::ui;

namespace {
// Normalizes a user-typed folder: trims spaces, "" => SD root, otherwise a
// single leading '/' and no trailing '/'. Cold path (runs once per edit).
std::string normalizeFolder(std::string v) {
  while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.erase(v.begin());
  while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
  if (v.empty()) return "";
  if (v.front() != '/') v.insert(v.begin(), '/');
  while (v.size() > 1 && v.back() == '/') v.pop_back();
  if (v == "/") return "";  // a bare slash is SD root, same as empty
  return v;
}

// Label shown for the current OPDS filename format in the list subtitle.
StrId opdsFormatLabel(uint8_t format) {
  switch (format) {
    case static_cast<uint8_t>(OpdsFilenameFormat::TitleAuthor):
      return StrId::STR_FMT_TITLE_AUTHOR;
    case static_cast<uint8_t>(OpdsFilenameFormat::TitleOnly):
      return StrId::STR_FMT_TITLE;
    case static_cast<uint8_t>(OpdsFilenameFormat::ServerFilename):
      return StrId::STR_FMT_SERVER_FILENAME;
    default:
      return StrId::STR_FMT_AUTHOR_TITLE;
  }
}
}  // namespace

// Kaft adds a server with the "+" in the header; other themes keep an "Add server" row.
bool OpdsServerListActivity::hasAddRow() { return !UITheme::getInstance().isKaft(); }

int OpdsServerListActivity::getItemCount() const {
  int count = static_cast<int>(OPDS_STORE.getCount());
  // Picker mode appends "Add Server"; Settings also adds folder and format.
  if (hasAddRow()) ++count;
  if (!pickerMode) count += 2;
  return count;
}

int OpdsServerListActivity::folderIndex() const {
  return static_cast<int>(OPDS_STORE.getCount()) + (hasAddRow() ? 1 : 0);
}

UIIcon OpdsServerListActivity::rowIcon(const int index) const {
  if (!UITheme::getInstance().isKaft()) return UIIcon::None;
  if (index < static_cast<int>(OPDS_STORE.getCount())) return UIIcon::Cloud;
  if (pickerMode) return UIIcon::None;
  return index == folderIndex() ? UIIcon::Folder : UIIcon::FileOther;
}

OpdsServerListActivity::OpdsServerListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                               const bool pickerMode)
    : UiListActivity("OpdsServerList", renderer, mappedInput), pickerMode(pickerMode) {}

void OpdsServerListActivity::onEnter() {
  UiListActivity::onEnter();
  app.on(ACTION_ADD, &OpdsServerListActivity::onAddEvent, this);

  // Reload from disk in case servers were added/removed by a subactivity or the web UI
  OPDS_STORE.loadFromFile();
  nav.selected = 0;
  rebuildRowItems();
}

// Rebuilds rowItems_ (labels/actionValue, server subtitles) from OPDS_STORE.
// Structural — call only when the server list actually reloads, not from
// buildScreen(). The folder/format rows' live subtitle is refreshed in place
// by buildScreen() every render instead, since those track live SETTINGS
// values that can change without a server-list reload.
void OpdsServerListActivity::rebuildRowItems() {
  rowItems_.clear();
  const int itemCount = getItemCount();
  if (itemCount == 0) return;
  rowItems_.reserve(itemCount);

  const auto& servers = OPDS_STORE.getServers();
  const auto serverCount = static_cast<int>(servers.size());
  for (int i = 0; i < serverCount; i++) {
    fui::ListItem item;
    item.label = servers[i].name.empty() ? servers[i].url.c_str() : servers[i].name.c_str();
    if (!servers[i].name.empty()) item.subtitle = servers[i].url.c_str();
    item.actionValue = static_cast<int16_t>(i);
    rowItems_.push_back(item);
  }
  if (hasAddRow()) {
    fui::ListItem addServer;
    addServer.label = tr(STR_ADD_SERVER);
    addServer.actionValue = static_cast<int16_t>(serverCount);
    rowItems_.push_back(addServer);
  }

  if (!pickerMode) {
    fui::ListItem folder;
    folder.label = tr(STR_OPDS_DOWNLOAD_FOLDER);
    folder.actionValue = static_cast<int16_t>(folderIndex());
    // Figma: the two settings sit under a "Settings" heading.
    if (UITheme::getInstance().isKaft()) folder.sectionHeading = tr(STR_SETTINGS_TITLE);
    rowItems_.push_back(folder);  // value refreshed per render below

    fui::ListItem format;
    format.label = tr(STR_OPDS_FILENAME_FORMAT);
    format.actionValue = static_cast<int16_t>(folderIndex() + 1);
    rowItems_.push_back(format);  // value refreshed per render below
  }
}

void OpdsServerListActivity::openChoice(const StrId title, std::vector<StrId> labels, const int current,
                                        std::function<void(int)> apply) {
  auto activity =
      makeUniqueNoThrow<ButtonChoiceActivity>(renderer, mappedInput, title, std::move(labels), current, std::move(apply));
  if (!activity) {
    LOG_ERR("OPS", "OOM: choice list");
    return;
  }
  startActivityForResult(std::move(activity), [this](const ActivityResult&) {
    SETTINGS.saveToFile();
    requestUpdate();
  });
}

void OpdsServerListActivity::onBackButton() {
  if (pickerMode) {
    activityManager.goHome();
  } else {
    finish();
  }
}

// Kaft draws its own header with the "+" from buildScreen().
const char* OpdsServerListActivity::headerTitle() const {
  return UITheme::getInstance().isKaft() ? nullptr : tr(STR_OPDS_SERVERS);
}

void OpdsServerListActivity::onAddEvent(const fui::ActionEvent&, void* user) {
  auto* self = static_cast<OpdsServerListActivity*>(user);
  self->app.clearTapFlash();
  self->addServer();
}

// Opens the editor for a new server; the list reloads when it closes.
void OpdsServerListActivity::addServer() {
  noteStep({screenstate::Step::Kind::Action, 0, {}});
  auto editor = makeUniqueNoThrow<OpdsSettingsActivity>(renderer, mappedInput, -1);
  if (!editor) {
    LOG_ERR("OPS", "OOM: OPDS settings activity");
    return;
  }
  startActivityForResult(std::move(editor), [this](const ActivityResult&) {
    OPDS_STORE.loadFromFile();
    nav.selected = 0;
    rebuildRowItems();
    requestUpdate();
  });
}

bool OpdsServerListActivity::repeat(const screenstate::Step& step, const std::string& child) {
  if (step.kind != screenstate::Step::Kind::Action) return UiListActivity::repeat(step, child);
  addServer();
  return true;
}

void OpdsServerListActivity::activateIndex(const int index) {
  nav.selected = index;
  // Activation opens an editor/browser or repaints a new value; a lingering
  // flash would gray an unrelated row.
  app.clearTapFlash();
  handleSelection(index);
  requestUpdate();
}

void OpdsServerListActivity::handleSelection(const int selected) {
  const auto serverCount = static_cast<int>(OPDS_STORE.getCount());

  if (pickerMode) {
    // Picker mode: selecting a server navigates to the OPDS browser
    if (selected < serverCount) {
      const auto* server = OPDS_STORE.getServer(static_cast<size_t>(selected));
      if (server) {
        activityManager.replaceActivity(std::make_unique<OpdsBookBrowserActivity>(renderer, mappedInput, *server));
      }
    } else {
      addServer();
    }
    return;
  }

  // Index layout: [servers 0..serverCount-1], [Add Server], [Download folder], [Filename format].
  if (selected == folderIndex()) {
    auto folderHandler = [this](const ActivityResult& result) {
      if (!result.isCancelled) {
        const auto& kb = std::get<KeyboardResult>(result.data);
        const std::string norm = normalizeFolder(kb.text);
        strncpy(SETTINGS.opdsDownloadFolder, norm.c_str(), sizeof(SETTINGS.opdsDownloadFolder) - 1);
        SETTINGS.opdsDownloadFolder[sizeof(SETTINGS.opdsDownloadFolder) - 1] = '\0';
        SETTINGS.saveToFile();
        requestUpdate();
      }
    };
    startActivityForResult(
        std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_OPDS_DOWNLOAD_FOLDER),
                                                std::string(SETTINGS.opdsDownloadFolder), 63, InputType::Text),
        folderHandler);
    return;
  }

  // "Filename format": a radio list.
  if (selected == folderIndex() + 1) {
    openChoice(StrId::STR_OPDS_FILENAME_FORMAT,
               {StrId::STR_FMT_AUTHOR_TITLE, StrId::STR_FMT_TITLE_AUTHOR, StrId::STR_FMT_TITLE,
                StrId::STR_FMT_SERVER_FILENAME},
               SETTINGS.opdsFilenameFormat,
               [](const int idx) { SETTINGS.opdsFilenameFormat = static_cast<uint8_t>(idx); });
    return;
  }

  // Settings mode: open editor for selected server, or create a new one
  auto resultHandler = [this](const ActivityResult&) {
    // Reload server list when returning from editor
    OPDS_STORE.loadFromFile();
    nav.selected = 0;
    rebuildRowItems();
  };

  if (selected < serverCount) {
    startActivityForResult(std::make_unique<OpdsSettingsActivity>(renderer, mappedInput, selected), resultHandler);
  } else {
    startActivityForResult(std::make_unique<OpdsSettingsActivity>(renderer, mappedInput, -1), resultHandler);
  }
}

void OpdsServerListActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  fui::ListProps props;
  const bool themed = prepareThemedRows(props);
  if (UITheme::getInstance().isKaft()) {
    Rect addHit;
    if (GUI.drawAddHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight},
                          tr(STR_OPDS_SERVERS), addHit) &&
        addHit.width > 0) {
      screen.frame().hit(fui::Rect{fui::clampI16(addHit.x), fui::clampI16(addHit.y), fui::clampI16(addHit.width),
                                   fui::clampI16(addHit.height)},
                         ACTION_ADD, 0, fui::InputTouch);
    }
  }
  if (themed) {
    setThemedListMargins(renderer, screen);
  } else {
    // Content below the GUI.drawHeader band, above the button hints; derived
    // from the safe area so board bezel insets apply.
    const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
    screen.setContentMarginFromScreen(fui::Insets{
        static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
        static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
        static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height) + metrics.buttonHintsHeight),
        static_cast<int16_t>(safe.x)});
    screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
  }

  const int itemCount = getItemCount();
  if (itemCount == 0) {
    screen.centeredText(tr(STR_NO_SERVERS), screen.theme().bodyText);
    return;
  }

  // rowItems_ (labels/actionValue, server subtitles) was built by
  // rebuildRowItems() when the server list last reloaded; only the
  // folder/format rows' live subtitle needs refreshing here (pointer
  // reassignment onto already-owned strings — no allocation).
  if (!pickerMode) {
    const int folderRow = folderIndex();
    const char* folderText = SETTINGS.opdsDownloadFolder[0] ? SETTINGS.opdsDownloadFolder : tr(STR_OPDS_SD_ROOT);
    const char* formatText = I18N.get(opdsFormatLabel(SETTINGS.opdsFilenameFormat));
    if (UITheme::getInstance().isKaft()) {
      // Figma: the current choice sits at the right edge of the row.
      rowItems_[folderRow].value = folderText;
      rowItems_[folderRow + 1].value = formatText;
    } else {
      rowItems_[folderRow].subtitle = folderText;
      rowItems_[folderRow + 1].subtitle = formatText;
    }
  }

  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  if (!themed) {
    for (int i = 0; i < static_cast<int>(rowItems_.size()); ++i) rowItems_[i].actionValue = static_cast<int16_t>(i);
    props.items = rowItems_.data();
    props.count = static_cast<uint16_t>(rowItems_.size());
    syncListViewport(screen, props);
    screen.list(props);
    return;
  }

  for (int i = 0; i < static_cast<int>(rowItems_.size()); ++i) rowItems_[i].actionValue = static_cast<int16_t>(i);
  props.items = rowItems_.data();
  props.count = static_cast<uint16_t>(rowItems_.size());
  syncListViewport(screen, props);
  drawRows(screen, props, themed);
}
