#include "WifiSelectionActivity.h"

#include <GfxRenderer.h>
#include <HalClock.h>
#include <I18n.h>
#include <Logging.h>
#include <TrustedTime.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_mac.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "WifiCredentialStore.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/KaftShade.h"
#include "components/MaskIcon.h"  // designToLogical
#include "components/RadioNote.h"
#include "components/StatusLine.h"
#include "components/StatusMessage.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "components/themes/kaft/KaftTheme.h"
#include "fontIds.h"
#include "network/WifiSwitch.h"
#include "util/PluginEvents.h"

namespace fui = freeink::ui;

namespace {
constexpr fui::ActionId ACTION_ROW = 1;
constexpr fui::ActionId ACTION_SCAN = 2;

// Bottom of the Kaft header and MAC row: where the screen below them starts.
int belowMacRow(const GfxRenderer& renderer, const ThemeMetrics& metrics) {
  return metrics.topPadding + metrics.headerHeight + GUI.rowListMinHeight(renderer);
}

// Leading signal icon of a network row (Kaft): >= -60 dBm full, >= -70 two bars, else one.
UIIcon signalIcon(const int32_t rssi) {
  if (rssi >= -60) return UIIcon::WifiSignal100;
  if (rssi >= -70) return UIIcon::WifiSignal66;
  return UIIcon::WifiSignal33;
}
}  // namespace

WifiSelectionActivity::WifiSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                             const bool autoConnect, const bool statusOverReader)
    : Activity("WifiSelection", renderer, mappedInput),
      UiAppHost(renderer),
      allowAutoConnect(autoConnect),
      statusOverReader(statusOverReader) {}

// Shows or clears the status line when the phase changes. Runs in loop(), so the
// render lock is ours to take (render() must not).
void WifiSelectionActivity::updateStatusLine() {
  QuietStatus wanted = QuietStatus::None;
  if (quietPhase()) wanted = state == WifiSelectionState::SCANNING ? QuietStatus::Finding : QuietStatus::Connecting;
  // Kaft has no scanning screen: the list screen waits empty with the message in the status line.
  else if (state == WifiSelectionState::SCANNING && GUI.hasRowList()) wanted = QuietStatus::Finding;
  if (wanted == shownStatus) return;
  shownStatus = wanted;
  RenderLock lock(*this);
  if (wanted == QuietStatus::None) {
    statusline::clear();
    // Our own screen showed it in its header: redraw without it (the quiet phase draws no screen).
    if (GUI.hasRowList()) requestUpdate();
    return;
  }
  const char* text = wanted == QuietStatus::Finding ? tr(STR_STATUS_FINDING_WIFI) : tr(STR_STATUS_CONNECTING_WIFI);
  if (!quietPhase()) {
    // A screen of our own is drawn: its header row shows the message.
    statusline::set(text);
    requestUpdate();
    return;
  }
  statusline::show(renderer, text, statusline::Tone::Working,
                   statusOverReader ? statusline::Where::Reader : statusline::Where::Header);
}

// Kaft "No networks found": the hidden-network row is the only one, so it sits at the bottom
// and the message fills the space above it.
bool WifiSelectionActivity::onlyHiddenRow() const {
  return GUI.hasRowList() && realNetworkCount == 0 && networks.size() == 1 && networks[0].isHiddenPlaceholder;
}

// Top of that bottom row (its divider is drawn above it, not below).
int WifiSelectionActivity::bottomRowTop() const {
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  return safe.y + safe.height - (GUI.rowListMinHeight(renderer) - designToLogical(renderer, 1));
}

void WifiSelectionActivity::onRowEvent(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<WifiSelectionActivity*>(user);
  if (self->state != WifiSelectionState::NETWORK_LIST) return;
  if (event.value < 0 || event.value >= static_cast<int16_t>(self->networks.size())) return;
  self->selectedNetworkIndex = static_cast<size_t>(event.value);
  // Long-press a saved network to forget it (mirrors the Left-button hold in loop()).
  if (event.longPress) {
    if (self->networks[self->selectedNetworkIndex].hasSavedPassword) {
      self->selectedSSID = self->networks[self->selectedNetworkIndex].ssid;
      self->app.clearTapFlash();
      self->openForgetPrompt();
    }
    return;
  }
  // Selection leaves this screen (password entry / connecting); a lingering
  // flash would gray an unrelated row.
  self->app.clearTapFlash();
  self->selectNetwork(static_cast<int>(self->selectedNetworkIndex));
}

void WifiSelectionActivity::onScanEvent(const fui::ActionEvent&, void* user) {
  auto* self = static_cast<WifiSelectionActivity*>(user);
  if (self->state != WifiSelectionState::NETWORK_LIST) return;
  self->app.clearTapFlash();  // the scan screen replaces this one
  self->startWifiScan();
}

// Save prompt: "Yes" stores the password; "No" and Back complete without saving.
void WifiSelectionActivity::openSavePrompt() {
  {
    // render() reads the state and the popup on the render task.
    RenderLock lock(*this);
    state = WifiSelectionState::SAVE_PROMPT;
    const char* options[] = {tr(STR_YES), tr(STR_NO)};
    promptPending = true;
    prompt.showMessage(tr(STR_CONNECTED), selectedSSID.c_str(), tr(STR_SAVE_PASSWORD), options, 2, /*current=*/0,
                       [this](const int choice) {
                         promptPending = false;
                         if (choice == 0) {
                           RenderLock lock(*this);
                           WIFI_STORE.addCredential(selectedSSID, enteredPassword);
                         }
                         onComplete(true);
                       });
  }
  requestUpdate();
}

// Forget prompt: "Forget" removes the saved password and rescans; "Cancel" and
// Back only rescan.
void WifiSelectionActivity::openForgetPrompt() {
  {
    // render() reads the state and the popup on the render task.
    RenderLock lock(*this);
    state = WifiSelectionState::FORGET_PROMPT;
    const char* options[] = {tr(STR_CANCEL), tr(STR_FORGET_BUTTON)};
    promptPending = true;
    prompt.showMessage(tr(STR_FORGET_NETWORK), selectedSSID.c_str(), tr(STR_FORGET_AND_REMOVE), options, 2,
                       /*current=*/0, [this](const int choice) {
                         promptPending = false;
                         if (choice == 1) {
                           RenderLock lock(*this);
                           WIFI_STORE.removeCredential(selectedSSID);
                           const auto network =
                               find_if(networks.begin(), networks.end(),
                                       [this](const WifiNetworkInfo& net) { return net.ssid == selectedSSID; });
                           if (network != networks.end()) {
                             network->hasSavedPassword = false;
                           }
                         }
                         startWifiScan();
                       });
  }
  requestUpdate();
}

// The popup closed without a choice (Back, a tap outside, a swipe away): the
// same as "No" / "Cancel".
void WifiSelectionActivity::onPromptDismissed() {
  if (state == WifiSelectionState::SAVE_PROMPT) {
    onComplete(true);
  } else {
    startWifiScan();
  }
}

void WifiSelectionActivity::onEnter() {
  Activity::onEnter();

  // Load saved WiFi credentials - SD card operations need lock as we use SPI
  // for both
  {
    RenderLock lock(*this);
    WIFI_STORE.loadFromFile();
  }

  // Reset state
  selectedNetworkIndex = 0;
  networks.clear();
  networkStatuses.clear();
  networkRowItems.clear();
  realNetworkCount = 0;
  state = WifiSelectionState::SCANNING;
  selectedSSID.clear();
  connectedIP.clear();
  connectionError.clear();
  enteredPassword.clear();
  usedSavedPassword = false;
  prompt.dismiss();
  promptPending = false;
  autoConnecting = false;
  manualNetworkListRequested = false;
  autoAttemptedSsids.clear();
  const size_t savedCredentialCount = WIFI_STORE.getCredentialCount();
  autoAttemptedSsids.reserve(savedCredentialCount);

  // Read the hardware-derived station MAC directly. WiFi.macAddress() depends
  // on the STA netif already existing, but this screen is entered while WiFi
  // is often still off (notably after an X4 Pro WiFi session).
  uint8_t mac[6] = {};
  char macStr[64];
  const esp_err_t macResult = esp_read_mac(mac, ESP_MAC_WIFI_STA);
  if (macResult == ESP_OK) {
    snprintf(macStr, sizeof(macStr), "%02x-%02x-%02x-%02x-%02x-%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  } else {
    LOG_ERR("WIFI", "Failed to read station MAC (err=%d)", static_cast<int>(macResult));
    snprintf(macStr, sizeof(macStr), "--");
  }
  cachedMacAddress = std::string(macStr);
  cachedMacLabel = std::string(tr(STR_MAC_ADDRESS)) + " " + cachedMacAddress;

  listNav.reset();
  resetUi();
  app.on(ACTION_ROW, &WifiSelectionActivity::onRowEvent, this);
  app.on(ACTION_SCAN, &WifiSelectionActivity::onScanEvent, this);
  app.setScreen(&WifiSelectionActivity::listScreen, this);

  // Trigger first update to show scanning message
  requestUpdate();

  // Attempt to auto-connect to known networks. Try the last successful
  // network first for speed, then scan and try any visible saved networks by
  // signal strength. The user can interrupt this and show the scan result.
  if (allowAutoConnect && savedCredentialCount != 0) {
    const std::string lastSsid = WIFI_STORE.getLastConnectedSsid();
    if (!lastSsid.empty()) {
      const auto cred = WIFI_STORE.findCredential(lastSsid);
      if (cred && tryAutoConnectCredential(*cred)) {
        return;
      }
    }

    startWifiScan(true);
    return;
  }

  // Fallback to scanning
  startWifiScan();
}

void WifiSelectionActivity::onExit() {
  Activity::onExit();

  LOG_DBG("WIFI", "Free heap at onExit start: %d bytes", ESP.getFreeHeap());

  // Stop any ongoing WiFi scan
  LOG_DBG("WIFI", "Deleting WiFi scan...");
  WiFi.scanDelete();
  LOG_DBG("WIFI", "Free heap after scanDelete: %d bytes", ESP.getFreeHeap());

  // Note: We do NOT disconnect WiFi here - the parent activity
  // (CrossPointWebServerActivity) manages WiFi connection state. We just clean
  // up the scan and task.

  LOG_DBG("WIFI", "Free heap at onExit end: %d bytes", ESP.getFreeHeap());
}

void WifiSelectionActivity::leaveFor(const navstrip::Place place) {
  wifiswitch::turnOff();  // the search turned the radio on
  Activity::leaveFor(place);
}

void WifiSelectionActivity::startWifiScan(const bool autoScan) {
  autoConnecting = autoScan;
  manualNetworkListRequested = false;
  {
    // render() reads networks and the cached rows on the render task.
    RenderLock lock(*this);
    listNav.reset();
    state = WifiSelectionState::SCANNING;
    networks.clear();
    // The cached rows point into the cleared networks' strings; drop them too.
    networkStatuses.clear();
    networkRowItems.clear();
  }
  requestUpdate();

  // Set WiFi mode to station. A live connection is kept so the list can mark
  // it "Connected"; anything else (a pending join) is dropped before scanning.
  if (!startRadio()) return;
  scanRetriesLeft = SCAN_RETRIES;
  requestScan();
}

// False when the radio does not start, most likely for lack of internal RAM for esp_wifi_init. The list then
// has only the hidden-network entry, under "Wi-Fi could not start" (renderNetworkList).
bool WifiSelectionActivity::startRadio() {
  if (WiFi.mode(WIFI_STA)) {
    startFailed = false;
    return true;
  }
  LOG_ERR("WIFI", "Wi-Fi did not start: internal RAM free %u, largest block %u",
          static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
          static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
  {
    // render() reads networks and the cached rows on the render task.
    RenderLock lock(*this);
    startFailed = true;
    networks.clear();
    realNetworkCount = 0;
    appendHiddenNetworkEntry();
    rebuildNetworkRowItems();
    autoConnecting = false;
    state = WifiSelectionState::NETWORK_LIST;
    selectedNetworkIndex = 0;
  }
  requestUpdate();
  return false;
}

void WifiSelectionActivity::requestScan() {
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.disconnect();
    delay(100);
  }
  scanRequestedAt = millis();
  WiFi.scanNetworks(true);  // true = async scan
}

void WifiSelectionActivity::processWifiScanResults() {
  const int16_t scanResult = WiFi.scanComplete();

  if (scanResult == WIFI_SCAN_RUNNING) {
    // Scan still in progress
    return;
  }

  // render() reads networks and the cached rows on the render task.
  RenderLock lock(*this);

  if (scanResult == WIFI_SCAN_FAILED) {
    // The radio refuses a scan while it is still busy with a join that just failed, which would
    // leave the list empty and the other saved networks untried. Ask again first. A refused scan
    // fails at once; one that ran and timed out is not repeated.
    const unsigned long sinceRequest = millis() - scanRequestedAt;
    if (scanRetriesLeft > 0 && sinceRequest < SCAN_REFUSED_WITHIN_MS) {
      if (sinceRequest < SCAN_RETRY_DELAY_MS) return;
      scanRetriesLeft--;
      LOG_DBG("WIFI", "Scan failed, retrying (%u left)", static_cast<unsigned>(scanRetriesLeft));
      requestScan();
      return;
    }
    networks.clear();
    realNetworkCount = 0;
    appendHiddenNetworkEntry();
    rebuildNetworkRowItems();
    autoConnecting = false;
    state = WifiSelectionState::NETWORK_LIST;
    selectedNetworkIndex = 0;
    lock.unlock();
    requestUpdate();
    return;
  }

  // Scan complete, process results — deduplicate in-place, keeping strongest signal
  networks.clear();
  networks.reserve(scanResult);

  for (int i = 0; i < scanResult; i++) {
    char ssid[33];
    strlcpy(ssid, WiFi.SSID(i).c_str(), sizeof(ssid));
    const int32_t rssi = WiFi.RSSI(i);

    // Skip hidden networks (empty SSID)
    if (ssid[0] == '\0') {
      continue;
    }

    auto it =
        std::find_if(networks.begin(), networks.end(), [&ssid](const WifiNetworkInfo& n) { return n.ssid == ssid; });
    if (it == networks.end()) {
      WifiNetworkInfo network;
      network.ssid = ssid;
      network.rssi = rssi;
      network.isEncrypted = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
      network.hasSavedPassword = WIFI_STORE.hasSavedCredential(network.ssid);
      networks.push_back(std::move(network));
    } else if (rssi > it->rssi) {
      it->rssi = rssi;
      it->isEncrypted = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
    }
  }

  // Sort: saved-password networks first, then by signal strength (strongest first)
  std::sort(networks.begin(), networks.end(), [](const WifiNetworkInfo& a, const WifiNetworkInfo& b) {
    if (a.hasSavedPassword != b.hasSavedPassword) {
      return a.hasSavedPassword;
    }
    return a.rssi > b.rssi;
  });

  realNetworkCount = networks.size();
  connectedSsid = WiFi.status() == WL_CONNECTED ? WiFi.SSID().c_str() : "";
  appendHiddenNetworkEntry();
  rebuildNetworkRowItems();
  lock.unlock();  // the auto-connect below takes its own locks

  WiFi.scanDelete();

  if (autoConnecting && !manualNetworkListRequested && tryNextSavedNetworkFromScan()) {
    return;
  }

  autoConnecting = false;
  state = WifiSelectionState::NETWORK_LIST;
  selectedNetworkIndex = 0;
  requestUpdate();
}

void WifiSelectionActivity::appendHiddenNetworkEntry() {
  // Synthetic list entry that lets the user type an SSID that is not broadcast.
  // ESP32 can join hidden APs as long as the SSID is supplied to WiFi.begin().
  WifiNetworkInfo placeholder;
  placeholder.rssi = 0;
  placeholder.isEncrypted = true;  // Treated as encrypted; an empty password still connects open APs
  placeholder.hasSavedPassword = false;
  placeholder.isHiddenPlaceholder = true;
  networks.push_back(std::move(placeholder));
}

// Derives networkStatuses/networkRowItems from `networks`. Called whenever
// `networks` changes (both branches of processWifiScanResults()) so
// buildListScreen() reuses the cached rows on every repaint instead of
// re-deriving a "+ * ||||" status string per network each time.
void WifiSelectionActivity::rebuildNetworkRowItems() {
  // Themed (Kaft) rows show icons instead of the status text.
  const bool themed = GUI.hasRowList();
  networkStatuses.assign(networks.size(), std::string());
  networkRowItems.clear();
  networkRowItems.reserve(networks.size());
  for (size_t i = 0; i < networks.size(); i++) {
    const auto& network = networks[i];
    if (!network.isHiddenPlaceholder && !themed) {
      networkStatuses[i] = std::string(network.hasSavedPassword ? "+ " : "") + (network.isEncrypted ? "* " : "") +
                           getSignalStrengthIndicator(network.rssi);
    }
    fui::ListItem item;
    item.label = network.isHiddenPlaceholder ? tr(STR_ADD_HIDDEN_NETWORK) : network.ssid.c_str();
    if (!networkStatuses[i].empty()) item.value = networkStatuses[i].c_str();
    if (themed && !network.isHiddenPlaceholder) {
      // Kaft status label left of the lock: "Connected" wins over "Saved".
      if (!connectedSsid.empty() && network.ssid == connectedSsid) {
        item.value = tr(STR_WIFI_CONNECTED_LABEL);
      } else if (network.hasSavedPassword) {
        item.value = tr(STR_WIFI_SAVED_LABEL);
      }
    }
    item.actionValue = static_cast<int16_t>(i);
    networkRowItems.push_back(item);
  }
}

void WifiSelectionActivity::selectNetwork(const int index) {
  if (index < 0 || index >= static_cast<int>(networks.size())) {
    return;
  }

  const auto& network = networks[index];

  // Synthetic "Add hidden network..." entry: prompt the user to type the SSID first
  if (network.isHiddenPlaceholder) {
    promptHiddenSsid();
    return;
  }

  selectedSSID = network.ssid;
  selectedRequiresPassword = network.isEncrypted;
  usedSavedPassword = false;
  enteredPassword.clear();
  autoConnecting = false;

  // Check if we have saved credentials for this network
  const auto savedCred = WIFI_STORE.findCredential(selectedSSID);
  if (savedCred && !savedCred->password.empty()) {
    // Use saved password - connect directly
    enteredPassword = savedCred->password;
    usedSavedPassword = true;
    LOG_DBG("WiFi", "Using saved password for %s, length: %zu", selectedSSID.c_str(), enteredPassword.size());
    attemptConnection();
    return;
  }

  if (selectedRequiresPassword) {
    promptPasswordEntry();
  } else {
    // Connect directly for open networks
    attemptConnection();
  }
}

void WifiSelectionActivity::promptPasswordEntry() {
  // Show password entry
  state = WifiSelectionState::PASSWORD_ENTRY;
  // Don't allow screen updates while changing activity
  startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_ENTER_WIFI_PASSWORD),
                                                                 "",  // No initial text
                                                                 64,  // Max password length
                                                                 InputType::Text),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) {
                             state = WifiSelectionState::NETWORK_LIST;
                           } else {
                             enteredPassword = std::get<KeyboardResult>(result.data).text;
                             // state will be updated in next loop iteration
                           }
                         });
}

void WifiSelectionActivity::promptHiddenSsid() {
  selectedSSID.clear();
  selectedRequiresPassword = true;  // Hidden networks are usually encrypted; empty password still joins open APs
  usedSavedPassword = false;
  enteredPassword.clear();
  autoConnecting = false;

  // Suppress rendering during the activity transition (see render()).
  state = WifiSelectionState::HIDDEN_SSID_ENTRY;
  auto keyboard = std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_ENTER_WIFI_SSID),
                                                          "",  // No initial text
                                                          32,  // Max SSID length (IEEE 802.11: 32 bytes)
                                                          InputType::Text);
  keyboard->setHeaderValue(tr(STR_SSID_LABEL));  // Kaft: the secondary value at the right of the header
  startActivityForResult(std::move(keyboard),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) {
                             state = WifiSelectionState::NETWORK_LIST;
                             return;
                           }
                           selectedSSID = std::get<KeyboardResult>(result.data).text;
                           if (selectedSSID.empty()) {
                             state = WifiSelectionState::NETWORK_LIST;
                           }
                           // Otherwise stay in HIDDEN_SSID_ENTRY; loop() continues the flow.
                         });
}

bool WifiSelectionActivity::hasAttemptedAutoSsid(const std::string& ssid) const {
  return std::find(autoAttemptedSsids.begin(), autoAttemptedSsids.end(), ssid) != autoAttemptedSsids.end();
}

bool WifiSelectionActivity::tryAutoConnectCredential(const WifiCredential& cred) {
  if (hasAttemptedAutoSsid(cred.ssid)) {
    return false;
  }

  LOG_DBG("WIFI", "Attempting saved network: %s", cred.ssid.c_str());
  autoAttemptedSsids.push_back(cred.ssid);
  selectedSSID = cred.ssid;
  enteredPassword = cred.password;
  selectedRequiresPassword = !cred.password.empty();
  usedSavedPassword = true;
  autoConnecting = true;
  manualNetworkListRequested = false;
  attemptConnection();
  requestUpdate();
  return true;
}

bool WifiSelectionActivity::tryNextSavedNetworkFromScan() {
  for (const auto& network : networks) {
    if (!network.hasSavedPassword || hasAttemptedAutoSsid(network.ssid)) {
      continue;
    }

    const auto cred = WIFI_STORE.findCredential(network.ssid);
    if (cred && tryAutoConnectCredential(*cred)) {
      return true;
    }
  }
  return false;
}

void WifiSelectionActivity::handleAutoConnectFailure() {
  LOG_DBG("WIFI", "Saved network failed: %s", selectedSSID.c_str());
  WiFi.disconnect();

  if (!networks.empty()) {
    if (tryNextSavedNetworkFromScan()) {
      return;
    }
    autoConnecting = false;
    state = WifiSelectionState::NETWORK_LIST;
    selectedNetworkIndex = 0;
    requestUpdate();
    return;
  }

  startWifiScan(true);
}

void WifiSelectionActivity::showNetworkListFromAutoConnect() {
  LOG_DBG("WIFI", "User requested manual network list");
  WiFi.disconnect();
  autoConnecting = false;
  manualNetworkListRequested = true;

  if (networks.empty()) {
    startWifiScan(false);
    manualNetworkListRequested = true;
    return;
  }

  state = WifiSelectionState::NETWORK_LIST;
  selectedNetworkIndex = 0;
  requestUpdate();
}

void WifiSelectionActivity::attemptConnection() {
  {
    // The join below drops any live link: no row may still say "Connected".
    RenderLock lock(*this);
    state = autoConnecting ? WifiSelectionState::AUTO_CONNECTING : WifiSelectionState::CONNECTING;
    if (!connectedSsid.empty()) {
      connectedSsid.clear();
      rebuildNetworkRowItems();
    }
  }
  connectionStartTime = millis();
  connectedIP.clear();
  connectionError.clear();
  requestUpdate();

  WiFi.persistent(false);  // Credentials are managed by WifiCredentialStore; suppress SDK NVS auto-connect
  if (!startRadio()) return;
  WiFi.disconnect(true, true);  // Abort any in-progress SDK auto-connect and clear NVS-saved SSID
  delay(100);

  // Scan all channels so networks with multiple APs use the strongest matching
  // BSSID instead of the first match found by the framework's default fast scan.
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);

  // Set hostname so routers show "CrossPoint-Reader-AABBCCDDEEFF" instead of "esp32-XXXXXXXXXXXX"
  uint8_t mac[6] = {};
  const esp_err_t macResult = esp_read_mac(mac, ESP_MAC_WIFI_STA);
  if (macResult == ESP_OK) {
    char hostname[sizeof("CrossPoint-Reader-") + 12];
    snprintf(hostname, sizeof(hostname), "CrossPoint-Reader-%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3],
             mac[4], mac[5]);
    WiFi.setHostname(hostname);
  } else {
    LOG_ERR("WIFI", "Failed to read station MAC for hostname (err=%d)", static_cast<int>(macResult));
  }

  if (selectedRequiresPassword && !enteredPassword.empty()) {
    WiFi.begin(selectedSSID.c_str(), enteredPassword.c_str());
  } else {
    WiFi.begin(selectedSSID.c_str());
  }
}

void WifiSelectionActivity::checkConnectionStatus() {
  if (state != WifiSelectionState::CONNECTING && state != WifiSelectionState::AUTO_CONNECTING) {
    return;
  }

  const wl_status_t status = WiFi.status();

  if (status == WL_CONNECTED) {
    // Successfully connected
    IPAddress ip = WiFi.localIP();
    char ipStr[16];
    snprintf(ipStr, sizeof(ipStr), "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
    connectedIP = ipStr;
    autoConnecting = false;

#if defined(ENABLE_SERIAL_LOG) && LOG_LEVEL >= 2
    uint8_t connectedBssid[6] = {};
    WiFi.BSSID(connectedBssid);
    LOG_DBG("WIFI", "Connected BSSID: %02x:%02x:%02x:%02x:%02x:%02x, channel: %d, RSSI: %d dBm",
            static_cast<unsigned>(connectedBssid[0]), static_cast<unsigned>(connectedBssid[1]),
            static_cast<unsigned>(connectedBssid[2]), static_cast<unsigned>(connectedBssid[3]),
            static_cast<unsigned>(connectedBssid[4]), static_cast<unsigned>(connectedBssid[5]), WiFi.channel(),
            WiFi.RSSI());
#endif

    // Sync RTC from NTP on the first successful WiFi connection only. The DS3231
    // drifts ~2 ppm so one sync is enough; users can force a re-sync from
    // Settings > System > Clock > Sync clock now.
    if (halClock.isAvailable() && !SETTINGS.clockHasBeenSynced) {
      if (halClock.syncFromNTP()) {
        SETTINGS.clockHasBeenSynced = 1;
        SETTINGS.saveToFile();
      }
    }

    // Every station join is a chance to snap the loan-clock floor to real
    // time (non-blocking; see TrustedTime).
    trustedtime::startSync();

    // Save this as the last connected network - SD card operations need lock as
    // we use SPI for both
    {
      RenderLock lock(*this);
      WIFI_STORE.setLastConnectedSsid(selectedSSID);
    }

    // Every station join is a window where plugin senders are deliverable, so
    // drain the plugin outboxes here (web server up and sleep entry are the
    // other such moments). Cheap no-op when nothing is queued.
    pluginevents::drain(&renderer);

    // If we entered a new password, ask if user wants to save it
    // Otherwise, immediately complete so parent can start web server
    if (!usedSavedPassword && !enteredPassword.empty()) {
      openSavePrompt();
    } else {
      // Using saved password or open network - complete immediately
      LOG_DBG("WIFI",
              "Connected with saved/open credentials, "
              "completing immediately");
      onComplete(true);
    }
    return;
  }

  if (status == WL_CONNECT_FAILED || status == WL_NO_SSID_AVAIL) {
    connectionError = tr(STR_ERROR_GENERAL_FAILURE);
    if (status == WL_NO_SSID_AVAIL) {
      connectionError = tr(STR_ERROR_NETWORK_NOT_FOUND);
    }
    if (autoConnecting) {
      handleAutoConnectFailure();
      return;
    }
    state = WifiSelectionState::CONNECTION_FAILED;
    requestUpdate();
    return;
  }

  // The first automatic attempt often needs the full time to join. Later ones
  // time out sooner so the next saved network is tried quickly.
  const bool laterAutoAttempt = autoConnecting && autoAttemptedSsids.size() > 1;
  const unsigned long timeoutMs = laterAutoAttempt ? AUTO_CONNECTION_TIMEOUT_MS : CONNECTION_TIMEOUT_MS;
  if (millis() - connectionStartTime > timeoutMs) {
    WiFi.disconnect();
    connectionError = tr(STR_ERROR_CONNECTION_TIMEOUT);
    if (autoConnecting) {
      handleAutoConnectFailure();
      return;
    }
    state = WifiSelectionState::CONNECTION_FAILED;
    requestUpdate();
    return;
  }
}

void WifiSelectionActivity::loop() {
  updateStatusLine();

  // Check scan progress
  if (state == WifiSelectionState::SCANNING) {
    if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
      WiFi.scanDelete();
      onComplete(false);
      return;
    }
    if (autoConnecting && mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      autoConnecting = false;
      manualNetworkListRequested = true;
      requestUpdate();
    }
    processWifiScanResults();
    return;
  }

  // Check connection progress
  if (state == WifiSelectionState::CONNECTING || state == WifiSelectionState::AUTO_CONNECTING) {
    if (state == WifiSelectionState::AUTO_CONNECTING) {
      if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
        WiFi.disconnect();
        onComplete(false);
        return;
      }
      if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
        showNetworkListFromAutoConnect();
        return;
      }
    }
    checkConnectionStatus();
    return;
  }

  // Reached once the hidden-network SSID has been entered (and was non-empty).
  if (state == WifiSelectionState::HIDDEN_SSID_ENTRY) {
    const auto savedCred = WIFI_STORE.findCredential(selectedSSID);
    if (savedCred && !savedCred->password.empty()) {
      // We already know this hidden network - connect with the saved password
      enteredPassword = savedCred->password;
      usedSavedPassword = true;
      LOG_DBG("WiFi", "Using saved password for hidden network %s", selectedSSID.c_str());
      attemptConnection();
    } else {
      // Prompt for the password (empty password connects to open hidden APs)
      promptPasswordEntry();
    }
    return;
  }

  if (state == WifiSelectionState::PASSWORD_ENTRY) {
    // Reach here once password entry finished in subactivity
    attemptConnection();
    return;
  }

  // Save and forget prompts: the OptionPopup takes the input.
  if (state == WifiSelectionState::SAVE_PROMPT || state == WifiSelectionState::FORGET_PROMPT) {
    prompt.handleInput(mappedInput, [this] { requestUpdate(); });
    if (promptPending && !prompt.isActive()) {
      promptPending = false;
      onPromptDismissed();
    }
    return;
  }

  // Handle connected state (should not normally be reached - connection
  // completes immediately)
  if (state == WifiSelectionState::CONNECTED) {
    // Safety fallback - immediately complete
    onComplete(true);
    return;
  }

  // Handle connection failed state
  if (state == WifiSelectionState::CONNECTION_FAILED) {
    // On release: the forget popup would take this press's release as its own.
    if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
        mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      // If we were auto-connecting or using a saved credential, offer to forget
      // the network
      if (autoConnecting || usedSavedPassword) {
        autoConnecting = false;
        openForgetPrompt();
        return;
      } else {
        // Go back to network list on failure for non-saved credentials
        state = WifiSelectionState::NETWORK_LIST;
      }
      requestUpdate();
      return;
    }
  }

  // Handle network list state
  if (state == WifiSelectionState::NETWORK_LIST) {
    if (manualNetworkListRequested) {
      if (!mappedInput.isPressed(MappedInputManager::Button::Confirm)) {
        manualNetworkListRequested = false;
      }
      return;
    }

    // Check for Back button to exit (cancel)
    if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
      onComplete(false);
      return;
    }

    // Check for Confirm button to select network or rescan
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      if (!networks.empty()) {
        selectNetwork(selectedNetworkIndex);
      } else {
        startWifiScan();
      }
      return;
    }

    if (mappedInput.wasPressed(MappedInputManager::Button::Right)) {
      startWifiScan();
      return;
    }

    const bool leftPressed = mappedInput.wasPressed(MappedInputManager::Button::Left);
    if (leftPressed) {
      const bool hasSavedPassword = !networks.empty() && networks[selectedNetworkIndex].hasSavedPassword;
      if (hasSavedPassword) {
        selectedSSID = networks[selectedNetworkIndex].ssid;
        openForgetPrompt();
        return;
      }
    }

    // Touch goes through the FreeInkApp: render() registered the row hit
    // rects; route the snapshot and let onRowEvent dispatch. Long-press on a
    // network row fires "forget" while the finger is down.
    const auto route = routeTouch(mappedInput, /*withLongPress=*/true);
    if (route.routed && app.invalidated()) requestUpdate();
    if (route) return;  // dispatched to onRowEvent

    if (!networks.empty()) {
      // Swipes scroll the viewport; the selection stays put and button
      // navigation pulls the view back to it.
      int travel = 0;
      const auto swipe = mappedInput.wasSwipe(nullptr, nullptr, &travel);
      if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down) {
        // As far as the finger moved; without a measured row (the SDK list), a page.
        const int rows = rowsForSwipeTravel(travel, rowPitch.load(), listNav.visibleRows);
        const int delta = swipe == MappedInputManager::SwipeDir::Up ? rows : -rows;
        if (listNav.scrollBy(delta, static_cast<int>(networks.size()))) requestUpdate();
        return;
      }
    }

    const auto moveSelection = [this](const int index) {
      selectedNetworkIndex = static_cast<size_t>(index);
      listNav.selected = index;
      listNav.follow(static_cast<int>(networks.size()));
      requestUpdate();
    };
    buttonNavigator.onNext(
        [this, &moveSelection] { moveSelection(ButtonNavigator::nextIndex(selectedNetworkIndex, networks.size())); });
    buttonNavigator.onPrevious([this, &moveSelection] {
      moveSelection(ButtonNavigator::previousIndex(selectedNetworkIndex, networks.size()));
    });
  }
}

std::string WifiSelectionActivity::getSignalStrengthIndicator(const int32_t rssi) {
  // Convert RSSI to signal bars representation
  if (rssi >= -50) {
    return "||||";  // Excellent
  }
  if (rssi >= -60) {
    return " |||";  // Good
  }
  if (rssi >= -70) {
    return "  ||";  // Fair
  }
  return "   |";  // Very weak
}

void WifiSelectionActivity::render(RenderLock&&) {
  // Auto-connect: no screen. Return before clearScreen() so the framebuffer, and the panel, keep
  // the previous screen for the status line to paint over.
  if (quietPhase()) return;

  // Don't render if we're in a keyboard-entry state - we're just transitioning
  // from the keyboard subactivity back to the main activity
  if (state == WifiSelectionState::PASSWORD_ENTRY || state == WifiSelectionState::HIDDEN_SSID_ENTRY) {
    return;
  }

  renderer.clearScreen();

  auto& theme = UITheme::getInstance();
  auto metrics = theme.getMetrics();
  Rect screen = theme.getScreenSafeArea(renderer, true, false);

  // Draw header
  // STR_NETWORKS_FOUND is ~37 bytes once the Arabic translation is substituted,
  // so 32 truncated it. See ClockSyncActivity for the same class of bug.
  char countStr[64];
  snprintf(countStr, sizeof(countStr), tr(STR_NETWORKS_FOUND), realNetworkCount);
  // drawHeader self-insets by the board's viewable margins, so it takes the
  // full-width rect at metrics.topPadding that every other caller uses; the
  // safe-area `screen` would inset it twice.
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight},
                 tr(STR_WIFI_NETWORKS), countStr);
  const Rect macBand{screen.x, metrics.topPadding + metrics.headerHeight, screen.width,
                     GUI.hasRowList() ? GUI.rowListMinHeight(renderer) : metrics.tabBarHeight};
  if (GUI.hasRowList()) {
    // Kaft: the MAC is a list row (label left, address right) above the networks.
    const BaseTheme::ListRowSpec macRow{tr(STR_MAC_ADDRESS), nullptr, cachedMacAddress.c_str()};
    GUI.drawRowListRow(renderer, macBand, macRow, /*highlight=*/false);
  } else {
    GUI.drawSubHeader(renderer, macBand, cachedMacLabel.c_str());
  }

  switch (state) {
    case WifiSelectionState::AUTO_CONNECTING:
      renderConnecting(&screen, &metrics);
      break;
    case WifiSelectionState::SCANNING:
      renderConnecting(&screen, &metrics);  // Reuse connecting screen with different message
      break;
    case WifiSelectionState::NETWORK_LIST:
      renderNetworkList(&screen, &metrics);
      break;
    case WifiSelectionState::HIDDEN_SSID_ENTRY:
      // Transitioning to/from the SSID keyboard subactivity - nothing to draw
      break;
    case WifiSelectionState::CONNECTING:
      renderConnecting(&screen, &metrics);
      break;
    case WifiSelectionState::CONNECTED:
      renderConnected(&screen, &metrics);
      break;
    case WifiSelectionState::SAVE_PROMPT:
    case WifiSelectionState::FORGET_PROMPT: {
      // The list stays visible under the veil; the popup draws over it.
      renderUi();
      drawListNote(screen);
      prompt.render(renderer);
      if (!GUI.hasOptionPicker()) {
        const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
        GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
      }
      break;
    }
    case WifiSelectionState::CONNECTION_FAILED:
      renderConnectionFailed(&screen, &metrics);
      break;
  }

#if CROSSPOINT_GRAY_UI_4TONE
  // The network list's view moved since the last frame: a scroll step.
  const int shownTop = state == WifiSelectionState::NETWORK_LIST ? listNav.top : -1;
  if (shownTop >= 0 && lastShownTop_ >= 0 && shownTop != lastShownTop_) renderer.markScrollFrame();
  lastShownTop_ = shownTop;
#endif
  renderer.displayBuffer();
}

void WifiSelectionActivity::listScreen(UiScreen& screen, void* user) {
  static_cast<WifiSelectionActivity*>(user)->buildListScreen(screen);
}

void WifiSelectionActivity::buildListScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  // Content below the header + MAC band, above the legend line.
  const bool themed = GUI.hasRowList();
  const int macBandHeight =
      themed ? GUI.rowListMinHeight(renderer) : metrics.tabBarHeight + metrics.verticalSpacing;
  const bool hiddenOnly = onlyHiddenRow();
  const int below = hiddenOnly ? 0
                    : themed   ? radioNoteHeight(renderer, tr(STR_WIFI_RADIO_NOTE))
                               : metrics.verticalSpacing * 2;
  screen.setContentMarginFromScreen(fui::Insets{
      static_cast<int16_t>(hiddenOnly ? bottomRowTop()
                                      : safe.y + metrics.topPadding + metrics.headerHeight + macBandHeight),
      static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
      static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height) + below),
      static_cast<int16_t>(safe.x)});

  if (networks.empty()) {
    screen.centeredText(tr(STR_NO_NETWORKS), screen.theme().bodyText);
    if (mappedInput.hasTouch()) {
      // Touch has no OK button to rescan with; offer the retry on screen instead
      // of the "Press OK" hint renderNetworkList draws for button boards.
      const auto& theme = screen.theme();
      const fui::Rect body = screen.body();
      const int16_t buttonWidth = static_cast<int16_t>(body.width / 2);
      const fui::Rect buttonRect{static_cast<int16_t>(body.x + (body.width - buttonWidth) / 2),
                                 static_cast<int16_t>(body.y + body.height * 2 / 3), buttonWidth, theme.rowHeight};
      fui::ButtonProps scan;
      scan.label = tr(STR_RETRY);
      scan.action = ACTION_SCAN;
      scan.inputMask = fui::InputTouch;
      scan.text = theme.bodyText;
      fui::button(screen.frame(), buttonRect, scan);
    }
    return;
  }

  // networkStatuses/networkRowItems are built once per processWifiScanResults()
  // call (see rebuildNetworkRowItems()) and reused here on every repaint.
  fui::ListProps props;
  props.items = networkRowItems.data();
  props.count = static_cast<uint16_t>(networkRowItems.size());
  props.action = ACTION_ROW;
  // Tap opens; long-press a saved network forgets it (physical buttons stay in loop()).
  props.inputMask = fui::InputTouch | fui::InputLongPress;
  props.valueInset = 8;  // air between the signal bars and the row edge
  // Long SSIDs grow their row to a second line; the trailing value is
  // just the short status glyphs, so skip the balanced 60%-band wrap cap.
  props.labelText = screen.theme().bodyText;
  props.labelText.maxLines = 2;
  props.balanceWrappedLabelWithValue = false;
  listNav.selected = static_cast<int>(selectedNetworkIndex);
  props.partialTrailingRow = true;
  if (!prepareThemedRowList(renderer, props)) {
    screen.syncListViewport(listNav, props, static_cast<int>(networks.size()));
    screen.list(props);
    return;
  }
  // Kaft rows: a leading signal icon (or none for the hidden-network entry)
  // and a trailing lock for encrypted networks, or the triangle for the entry.
  ThemedRowOptions options;
  options.icon = [this](const int index) {
    const auto& network = networks[index];
    return network.isHiddenPlaceholder ? UIIcon::None : signalIcon(network.rssi);
  };
  options.trailingIcon = [this](const int index) {
    const auto& network = networks[index];
    if (network.isHiddenPlaceholder) return UIIcon::Next;
    return network.isEncrypted ? UIIcon::Lock : UIIcon::None;
  };
  options.partialRow = true;
  options.lastDivider = !hiddenOnly;
  screen.syncListViewport(listNav, props, static_cast<int>(networks.size()));
  rowPitch = drawThemedRowList(screen, renderer, props, options);
}

// The radio note in the band that buildListScreen keeps free under the list.
void WifiSelectionActivity::drawListNote(const Rect& screen) {
  if (!GUI.hasRowList() || onlyHiddenRow()) return;
  const int height = radioNoteHeight(renderer, tr(STR_WIFI_RADIO_NOTE));
  drawRadioNote(renderer, Rect{screen.x, screen.y + screen.height - height, screen.width, height},
                tr(STR_WIFI_RADIO_NOTE));
}

void WifiSelectionActivity::renderNetworkList(const Rect* screen, const ThemeMetrics* metrics) {
  renderUi();
  if (onlyHiddenRow()) {
    const int top = belowMacRow(renderer, *metrics);
    const int rowTop = bottomRowTop();
    const int line = designToLogical(renderer, 1);
    kaftGrayFill(renderer, screen->x, rowTop - line, screen->width, line, KaftShade::DIVIDER);
    drawStatusMessage(renderer, Rect{screen->x, top, screen->width, rowTop - line - top},
                      startFailed ? tr(STR_WIFI_START_FAILED) : tr(STR_NO_NETWORKS),
                      startFailed ? tr(STR_WIFI_START_FAILED_HINT) : tr(STR_WIFI_RADIO_NOTE), 0,
                      startFailed ? MessageIcon::WifiFailed : MessageIcon::Wifi);
  }
  drawListNote(*screen);
  if (networks.empty() && !mappedInput.hasTouch()) {
    // Below the centered "no networks" line the app drew. Touch boards get an
    // on-screen Retry button from the screen builder instead of this hint.
    const auto height = renderer.getLineHeight(UI_10_FONT_ID);
    const auto top = screen->y + (screen->height - height) / 2;
    UITheme::drawCenteredText(renderer, *screen, SMALL_FONT_ID, top + height + 10, tr(STR_PRESS_OK_SCAN));
  }

  if (!GUI.hasRowList()) {  // Kaft's rows carry their own meaning; no legend line
    GUI.drawHelpText(renderer,
                     Rect{screen->x, screen->y + screen->height - metrics->contentSidePadding - 15, screen->width, 20},
                     tr(STR_NETWORK_LEGEND));
  }

  const bool hasSavedPassword = !networks.empty() && networks[selectedNetworkIndex].hasSavedPassword;
  const char* forgetLabel = hasSavedPassword ? tr(STR_FORGET_BUTTON) : "";

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_CONNECT), forgetLabel, tr(STR_RETRY));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void WifiSelectionActivity::renderConnecting(const Rect* screen, const ThemeMetrics* metrics) const {
  if (GUI.hasRowList() && state == WifiSelectionState::CONNECTING) {
    // Kaft: the Wi-Fi icon, "Connecting" and the network name, under the header and MAC row.
    const int top = belowMacRow(renderer, *metrics);
    drawStatusMessage(renderer, Rect{screen->x, top, screen->width, screen->y + screen->height - top},
                      tr(STR_CONNECTING), selectedSSID.c_str(), 0, MessageIcon::Wifi);
    return;
  }
  constexpr int MAX_STATUS_LINES = 2;
  const auto height = renderer.getLineHeight(UI_10_FONT_ID);
  const auto top = screen->y + (screen->height - height) / 2;
  const int statusX = screen->x + metrics->contentSidePadding;
  const int statusWidth = screen->width - metrics->contentSidePadding * 2;

  if (state == WifiSelectionState::SCANNING && GUI.hasRowList()) {
    // The status line says it (updateStatusLine).
  } else if (state == WifiSelectionState::SCANNING) {
    const char* statusText = autoConnecting ? tr(STR_FINDING_SAVED_WIFI) : tr(STR_SCANNING);
    const Rect statusBounds{statusX, screen->y, statusWidth, screen->height};
    UITheme::drawCenteredWrappedText(renderer, statusBounds, UI_10_FONT_ID, statusText, MAX_STATUS_LINES);
    if (autoConnecting) {
      const auto labels = mappedInput.mapLabels(tr(STR_CANCEL), tr(STR_SHOW_NETWORKS), "", "");
      GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    }
  } else {
    const char* statusText = autoConnecting ? tr(STR_CONNECTING_SAVED_WIFI) : tr(STR_CONNECTING);
    const Rect statusBounds{statusX, screen->y, statusWidth, top - metrics->verticalSpacing - screen->y};
    UITheme::drawCenteredWrappedText(renderer, statusBounds, UI_12_FONT_ID, statusText, MAX_STATUS_LINES, true,
                                     EpdFontFamily::BOLD, UITheme::TextVerticalAlignment::BOTTOM);

    const std::string ssidInfo =
        renderer.truncatedText(UI_10_FONT_ID, (std::string(tr(STR_TO_PREFIX)) + selectedSSID).c_str(), statusWidth);
    UITheme::drawCenteredText(renderer, *screen, UI_10_FONT_ID, top, ssidInfo.c_str());
    if (autoConnecting) {
      const auto labels = mappedInput.mapLabels(tr(STR_CANCEL), tr(STR_SHOW_NETWORKS), "", "");
      GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    }
  }
}

void WifiSelectionActivity::renderConnected(const Rect* screen, const ThemeMetrics* metrics) const {
  const auto height = renderer.getLineHeight(UI_10_FONT_ID);
  const auto top = screen->y + (screen->height - height * 4) / 2;

  UITheme::drawCenteredText(renderer, *screen, UI_12_FONT_ID, top - 30, tr(STR_CONNECTED), true, EpdFontFamily::BOLD);

  const std::string ssidInfo =
      renderer.truncatedText(UI_10_FONT_ID, (std::string(tr(STR_NETWORK_PREFIX)) + selectedSSID).c_str(),
                             screen->width - metrics->contentSidePadding * 2);
  UITheme::drawCenteredText(renderer, *screen, UI_10_FONT_ID, top + 10, ssidInfo.c_str());

  const std::string ipInfo = std::string(tr(STR_IP_ADDRESS_PREFIX)) + connectedIP;
  UITheme::drawCenteredText(renderer, *screen, UI_10_FONT_ID, top + 40, ipInfo.c_str());

  // Use centralized button hints
  const auto labels = mappedInput.mapLabels("", tr(STR_DONE), "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void WifiSelectionActivity::renderConnectionFailed(const Rect* screen, const ThemeMetrics* metrics) const {
  if (GUI.hasRowList()) {
    // Kaft: the crossed-out Wi-Fi icon, "Connection failed" and the reason, under the header and MAC row.
    const int top = belowMacRow(renderer, *metrics);
    drawStatusMessage(renderer, Rect{screen->x, top, screen->width, screen->y + screen->height - top},
                      tr(STR_CONNECTION_FAILED), connectionError.c_str(), 0, MessageIcon::WifiFailed);
    return;
  }
  const auto height = renderer.getLineHeight(UI_10_FONT_ID);
  const auto top = screen->y + (screen->height - height * 2) / 2;

  UITheme::drawCenteredText(renderer, *screen, UI_12_FONT_ID, top - 20, tr(STR_CONNECTION_FAILED), true,
                            EpdFontFamily::BOLD);
  UITheme::drawCenteredText(renderer, *screen, UI_10_FONT_ID, top + 20, connectionError.c_str());

  // Use centralized button hints
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_DONE), "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void WifiSelectionActivity::onComplete(const bool connected) {
  shownStatus = QuietStatus::None;
  statusline::clear();
  ActivityResult result;
  result.isCancelled = !connected;
  if (connected) {
    result.data = WifiResult{true, selectedSSID, connectedIP};
  }
  setResult(std::move(result));
  finish();
}
