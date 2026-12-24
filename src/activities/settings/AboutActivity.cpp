#include "AboutActivity.h"

#include <BoardConfig.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <HalFrontlight.h>
#include <HalStorage.h>
#include <HalSystem.h>
#include <HalTiltSensor.h>
#include <I18n.h>
#include <esp_mac.h>

#include <cstdio>

#include "MappedInputManager.h"
#include "ProjectConfig.h"
#include "activities/RenderLock.h"
#include "components/ThemedRowList.h"
#include "components/StatusLine.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {
enum MenuItem {
  ITEM_PROJECT = 0,
  ITEM_DEVICE,
  ITEM_FIRMWARE,
  ITEM_CHIP,
  ITEM_FLASH,
  ITEM_SD_SIZE,
  ITEM_SD_USED,
  ITEM_SD_FREE,
  ITEM_DISPLAY,
  ITEM_RESOLUTION,
  ITEM_TOUCH,
  ITEM_FRONTLIGHT,
  ITEM_RTC,
  ITEM_IMU,
  ITEM_MAC,
  ITEM_ENUM_COUNT,
};
static_assert(ITEM_ENUM_COUNT == AboutActivity::ITEM_COUNT, "About rows and ITEM_COUNT differ");

// Hardware labels are deliberately hardcoded English, exempt from the tr() rule:
// support reads these screenshots across every device language, so they must be
// identical on every unit.
const char* const menuNames[AboutActivity::ITEM_COUNT] = {
    nullptr,
    "Device",
    "Firmware",
    "Chip",
    "Flash",
    "SD size",
    "SD used",
    "SD free",
    "Display controller",
    "Resolution",
    "Touch",
    "Frontlight",
    "RTC",
    "Tilt sensor (IMU)",
    "MAC address",
};

// "14.5 GB" / "35 MB": GiB with one decimal, MiB below 1 GiB.
std::string formatBytes(const uint64_t bytes) {
  char buf[24];
  constexpr uint64_t MIB = 1024ull * 1024ull;
  constexpr uint64_t GIB = 1024ull * MIB;
  if (bytes >= GIB) {
    const uint64_t tenths = (bytes * 10 + GIB / 2) / GIB;
    snprintf(buf, sizeof(buf), "%u.%u GB", static_cast<unsigned>(tenths / 10), static_cast<unsigned>(tenths % 10));
  } else {
    snprintf(buf, sizeof(buf), "%u MB", static_cast<unsigned>((bytes + MIB / 2) / MIB));
  }
  return buf;
}

}  // namespace

AboutActivity::AboutActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("About", renderer, mappedInput) {}

const char* AboutActivity::headerTitle() const { return "About"; }

void AboutActivity::onEnter() {
  UiListActivity::onEnter();
  for (int i = 0; i < ITEM_COUNT; i++) {
    rowItems_[i].label = i == ITEM_PROJECT ? tr(STR_PROJECT) : menuNames[i];
    rowItems_[i].actionValue = static_cast<int16_t>(i);
  }

  // First row (Figma "About, page 1"): name, site and one line about the project.
  rowValues_[ITEM_PROJECT] = PROJECT_REPOSITORY[0] == '\0' ? PROJECT_NAME : PROJECT_REPOSITORY;
  rowItems_[ITEM_PROJECT].subtitle = tr(STR_ABOUT_PROJECT_DESC);

  char buf[32];
  // Hardware and firmware information is fixed after boot; fill it once here.
  rowValues_[ITEM_DEVICE] = BoardConfig::ACTIVE.name;
  rowValues_[ITEM_FIRMWARE] = CROSSPOINT_VERSION;
  snprintf(buf, sizeof(buf), "%s rev %u", ESP.getChipModel(), static_cast<unsigned>(ESP.getChipRevision()));
  rowValues_[ITEM_CHIP] = buf;
  snprintf(buf, sizeof(buf), "%u MB", static_cast<unsigned>(ESP.getFlashChipSize() / (1024u * 1024u)));
  rowValues_[ITEM_FLASH] = buf;
  rowValues_[ITEM_DISPLAY] = "EPDiy";
  snprintf(buf, sizeof(buf), "%ux%u", static_cast<unsigned>(BoardConfig::ACTIVE.displayWidth),
           static_cast<unsigned>(BoardConfig::ACTIVE.displayHeight));
  rowValues_[ITEM_RESOLUTION] = buf;
  rowValues_[ITEM_TOUCH] = "FT6336U";
  rowValues_[ITEM_FRONTLIGHT] = Frontlight.present() ? "Yes" : "No";
  rowValues_[ITEM_RTC] = halClock.isAvailable() ? "Yes" : "No";
  rowValues_[ITEM_IMU] = halTiltSensor.isAvailable() ? "Yes" : "No";
  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  rowValues_[ITEM_MAC] = buf;

  // The used-space scan walks the whole FAT (seconds on a large card): answer the press with a status line first.
  // onEnter runs without the render lock; take it for the line.
  {
    RenderLock lock;
    statusline::show(renderer, tr(STR_STATUS_CHECKING_STORAGE));
  }
  // The firmware does not boot without a card, so About always has one.
  const uint64_t sdTotal = Storage.sdTotalBytes();
  rowValues_[ITEM_SD_SIZE] = formatBytes(sdTotal);
  uint64_t sdUsed = 0;
  if (Storage.sdUsedBytes(sdUsed)) {
    rowValues_[ITEM_SD_USED] = formatBytes(sdUsed);
    rowValues_[ITEM_SD_FREE] = formatBytes(sdUsed <= sdTotal ? sdTotal - sdUsed : 0);
  } else {
    rowValues_[ITEM_SD_USED] = rowValues_[ITEM_SD_FREE] = "Error.";
  }
  statusline::clear();  // the first render brings the clock back
}

UIIcon AboutActivity::rowIcon(const int index) const { return index == ITEM_PROJECT ? UIIcon::FileBook : UIIcon::None; }

void AboutActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getMetrics();
  for (int i = 0; i < ITEM_COUNT; i++) {
    rowItems_[i].value = rowValues_[i].c_str();
  }

  fui::ListProps props;
  prepareThemedRows(props);

  setThemedListMargins(renderer, screen);
  props.items = rowItems_;
  props.count = ITEM_COUNT;
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  syncListViewport(screen, props);
  drawRows(screen, props);
}
