#include "NavStrip.h"

#include <WiFi.h>

#include <atomic>

#include "CrossPointState.h"
#include "components/icons/uiIcons.h"

namespace navstrip {

namespace {
std::atomic<bool> downloading{false};
}  // namespace

void setDownloading(const bool now) { downloading = now; }

void setUnread(const News kind, const bool unread) {
  const auto bit = static_cast<uint8_t>(kind);
  const uint8_t news = unread ? APP_STATE.unreadNews | bit : APP_STATE.unreadNews & ~bit;
  if (news == APP_STATE.unreadNews) return;
  APP_STATE.unreadNews = news;
  APP_STATE.saveToFile();
}

bool available(const Place place) {
  switch (place) {
    default:
      return true;
  }
}

const MaskArt& icon(const Place place) {
  switch (place) {
    case Place::Settings:
      return icon_k_wrench;
    case Place::Files:
      return icon_k_folder_open;
    case Place::Map:
      return icon_k_earth;
    case Place::Wiki: {
      const bool unread = APP_STATE.unreadNews != 0;
      if (downloading) return unread ? icon_k_monitor_down_dot : icon_k_monitor_down;
      if (WiFi.status() != WL_CONNECTED) return unread ? icon_k_monitor_off_dot : icon_k_monitor_off;
      return unread ? icon_k_monitor_dot : icon_k_monitor;
    }
    case Place::Audio:
      return icon_k_volume_1;
    case Place::Books:
    default:
      return icon_k_book_open;
  }
}

namespace {
Place current = NOWHERE;
}  // namespace

void setHere(const Place place) { current = place; }

Place here() { return current; }

}  // namespace navstrip
