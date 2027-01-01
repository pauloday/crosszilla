#include "DirectionsListActivity.h"

#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>

#include "DirectionsActivity.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "util/Distance.h"

namespace fui = freeink::ui;

namespace {
constexpr char BETWEEN[] = " \xC2\xB7 ";

// "4.1 mi · 3 of 11 done"
std::string detailOf(const directions::Saved& trip) {
  char text[64];
  if (!trip.good) return tr(STR_DIRECTIONS_BROKEN);
  std::string detail;
  if (trip.rides && trip.seconds > 0) {
    distance::formatTime(text, sizeof(text), static_cast<int>(trip.seconds));
    detail = std::string(text) + BETWEEN;
  } else if (trip.metres > 0) {
    distance::format(text, sizeof(text), trip.metres);
    detail = std::string(text) + BETWEEN;
  }
  if (trip.done > 0) {
    snprintf(text, sizeof(text), tr(STR_DIRECTIONS_DONE_FORMAT), trip.done, trip.steps);
  } else {
    snprintf(text, sizeof(text), tr(STR_DIRECTIONS_STEPS_FORMAT), trip.steps);
  }
  return detail + text;
}
}  // namespace

void DirectionsListActivity::onEnter() {
  read();
  UiListActivity::onEnter();
}

void DirectionsListActivity::read() {
  std::vector<directions::Saved> trips = directions::list();
  RenderLock lock(*this);
  trips_ = std::move(trips);
  details_.clear();
  items_.clear();
  for (const auto& trip : trips_) details_.push_back(detailOf(trip));
  for (size_t i = 0; i < trips_.size(); ++i) {
    fui::ListItem item;
    item.label = trips_[i].name.c_str();
    item.subtitle = details_[i].c_str();
    item.actionValue = static_cast<int16_t>(i);
    items_.push_back(item);
  }
}

const char* DirectionsListActivity::headerTitle() const { return tr(STR_DIRECTIONS); }

// Opening directions moves them up in the list.
bool DirectionsListActivity::repeat(const screenstate::Step& step, const std::string& child) {
  const auto at = std::find_if(trips_.begin(), trips_.end(),
                               [&step](const directions::Saved& trip) { return trip.file == step.what; });
  if (at == trips_.end()) return false;
  screenstate::Step moved = step;
  moved.index = static_cast<int32_t>(at - trips_.begin());
  return UiListActivity::repeat(moved, child);
}

UIIcon DirectionsListActivity::rowIcon(const int index) const {
  if (!trips_[index].good) return UIIcon::FileOther;
  switch (trips_[index].mode) {
    case directions::Mode::Walk:
      return UIIcon::Walk;
    case directions::Mode::Bike:
      return UIIcon::Bike;
    case directions::Mode::Drive:
      return UIIcon::Drive;
    default:
      return UIIcon::Ride;
  }
}

void DirectionsListActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getMetrics();
  screen.setContentMarginFromScreen(fui::Insets{fui::clampI16(metrics.topPadding + metrics.headerHeight), 0, 0, 0});
  if (trips_.empty()) {
    GUI.drawEmptyState(renderer, statusMessageArea(renderer), Theme::EmptyIcon::List, tr(STR_DIRECTIONS_EMPTY),
                       tr(STR_DIRECTIONS_EMPTY_BODY));
    return;
  }
  fui::ListProps props;
  props.count = static_cast<uint16_t>(items_.size());
  props.items = items_.data();
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch | fui::InputLongPress;
  prepareThemedRows(props);
  syncListViewport(screen, props);
  drawRows(screen, props);
}

void DirectionsListActivity::activateIndex(const int index) {
  app.clearTapFlash();
  if (!trips_[index].good) return;
  auto trip = makeUniqueNoThrow<DirectionsActivity>(renderer, mappedInput, trips_[index].file);
  if (!trip) {
    LOG_ERR("DIR", "OOM: directions");
    return;
  }
  startActivityForResult(std::move(trip), [this](const ActivityResult&) {
    // It is the first one now, and further along.
    read();
    moveSelectionTo(0);
  });
}

void DirectionsListActivity::onRowLongPress(const int index) {
  app.clearTapFlash();
  const char* const options[] = {tr(STR_CANCEL), tr(STR_DELETE)};
  popup_.show(tr(STR_DIRECTIONS_DELETE), trips_[index].name.c_str(), options, 2, -1,
              [this, file = trips_[index].file](const int choice) {
                if (choice != 1) return;
                if (!directions::remove(file)) LOG_ERR("DIR", "Could not delete %s", file.c_str());
                read();
                requestUpdate();
              });
  requestUpdate();
}

bool DirectionsListActivity::handleCustomInput() {
  return popup_.handleInput(mappedInput, [this] { requestUpdate(); });
}

void DirectionsListActivity::render(RenderLock&& lock) {
  if (popup_.processRender(renderer, mappedInput)) return;
  UiListActivity::render(std::move(lock));
}
