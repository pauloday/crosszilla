#pragma once
#include <atomic>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "activities/Activity.h"
#include "components/OptionPopup.h"
#include "components/UiAppHost.h"
#include "util/ButtonNavigator.h"

struct Rect;
struct ThemeMetrics;
struct WifiCredential;

// Structure to hold WiFi network information
struct WifiNetworkInfo {
  std::string ssid;
  int32_t rssi;
  bool isEncrypted;
  bool hasSavedPassword;             // Whether we have saved credentials for this network
  bool isHiddenPlaceholder = false;  // Synthetic "Add hidden network..." list entry
};

// WiFi selection states
enum class WifiSelectionState {
  AUTO_CONNECTING,    // Trying to connect to the last known network
  SCANNING,           // Scanning for networks
  NETWORK_LIST,       // Displaying available networks
  HIDDEN_SSID_ENTRY,  // Entering SSID for a hidden network
  PASSWORD_ENTRY,     // Entering password for selected network
  CONNECTING,         // Attempting to connect
  CONNECTED,          // Successfully connected
  SAVE_PROMPT,        // Asking user if they want to save the password
  CONNECTION_FAILED,  // Connection failed
  FORGET_PROMPT       // Asking user if they want to forget the network
};

/**
 * WifiSelectionActivity is responsible for scanning WiFi APs and connecting to them.
 * It will:
 * - Enter scanning mode on entry
 * - List available WiFi networks
 * - Allow selection and launch KeyboardEntryActivity for password if needed
 * - Save the password if requested
 * - Call onComplete callback when connected or cancelled
 *
 * The onComplete callback receives true if connected successfully, false if cancelled.
 */
class WifiSelectionActivity final : public Activity, private UiAppHost {
  ButtonNavigator buttonNavigator;

  WifiSelectionState state = WifiSelectionState::SCANNING;
  size_t selectedNetworkIndex = 0;
  std::vector<WifiNetworkInfo> networks;
  // Number of real (scanned) networks, excluding the synthetic hidden-network entry
  size_t realNetworkCount = 0;
  std::string connectedSsid;  // SSID the radio was joined to at the last scan, if any

  // Row buffers derived from `networks`, rebuilt only when it changes
  // (processWifiScanResults()) instead of on every repaint — buildListScreen()
  // used to re-derive a "+ * ||||" status string per network on every render
  // (cursor move, tap flash, ...).
  std::vector<std::string> networkStatuses;
  std::vector<freeink::ui::ListItem> networkRowItems;
  void rebuildNetworkRowItems();

  // Selected network for connection
  std::string selectedSSID;
  bool selectedRequiresPassword = false;

  // Connection result
  std::string connectedIP;
  std::string connectionError;

  // Password to potentially save (from keyboard or saved credentials)
  std::string enteredPassword;

  // Station MAC: the bare address, and the "MAC address <mac>" label for the
  // non-Kaft sub-header.
  std::string cachedMacAddress;
  std::string cachedMacLabel;

  // Whether network was connected using a saved password (skip save prompt)
  bool usedSavedPassword = false;

  // Whether to attempt auto-connect on entry
  const bool allowAutoConnect;

  // Whether we are attempting to auto-connect or auto-scan saved networks.
  bool autoConnecting = false;

  // Auto-connecting draws no screen of its own: a status line goes over what is on the panel
  // (the reader's page when statusOverReader, else the header row). A full screen only comes
  // when the user has to act or something failed.
  const bool statusOverReader;
  enum class QuietStatus : uint8_t { None, Finding, Connecting };
  QuietStatus shownStatus = QuietStatus::None;
  bool quietPhase() const {
    return autoConnecting && (state == WifiSelectionState::AUTO_CONNECTING || state == WifiSelectionState::SCANNING);
  }
  void updateStatusLine();

  // True from the Confirm press that stops auto-connect until that button is released.
  bool manualNetworkListRequested = false;

  // Saved SSIDs already attempted during the current auto-connect session.
  std::vector<std::string> autoAttemptedSsids;

  // Save/forget prompts: an OptionPopup over the list. promptPending is set
  // while the popup is open and no choice has been taken from it.
  OptionPopup prompt;
  bool promptPending = false;

  // Connection timeout
  static constexpr unsigned long CONNECTION_TIMEOUT_MS = 15000;
  static constexpr unsigned long AUTO_CONNECTION_TIMEOUT_MS = 7000;
  unsigned long connectionStartTime = 0;

  // A scan that fails is asked for again this many times before the list is shown without it.
  static constexpr uint8_t SCAN_RETRIES = 3;
  static constexpr unsigned long SCAN_RETRY_DELAY_MS = 500;
  static constexpr unsigned long SCAN_REFUSED_WITHIN_MS = 5000;
  uint8_t scanRetriesLeft = 0;
  bool startFailed = false;  // the radio did not start, so there was no scan
  bool startRadio();
  unsigned long scanRequestedAt = 0;

  // The UiAppHost app hosts the network list and the save/forget prompts
  // (themed rows and dialogs, touch routing); every other state keeps its
  // legacy centered-text rendering.
  // Viewport memory (top/visibleRows) for the network list; `selected` is
  // mirrored from selectedNetworkIndex at build/move time.
  freeink::ui::ListNav listNav;
#if CROSSPOINT_GRAY_UI_4TONE
  int lastShownTop_ = -1;  // listNav.top in the last frame shown, -1 off the list
#endif
  std::atomic<int> rowPitch{0};  // height of one drawn row (render task writes)

  static void listScreen(UiScreen& screen, void* user);
  static void onRowEvent(const freeink::ui::ActionEvent& event, void* user);
  static void onScanEvent(const freeink::ui::ActionEvent& event, void* user);
  void buildListScreen(UiScreen& screen);
  bool onlyHiddenRow() const;
  int bottomRowTop() const;
  void openSavePrompt();
  void openForgetPrompt();
  void onPromptDismissed();

  void renderNetworkList(const Rect* screen, const ThemeMetrics* metrics);
  void drawListNote(const Rect& screen);
  void renderPasswordEntry(const Rect* screen, const ThemeMetrics* metrics) const;
  void renderConnecting(const Rect* screen, const ThemeMetrics* metrics) const;
  void renderConnected(const Rect* screen, const ThemeMetrics* metrics) const;
  void renderConnectionFailed(const Rect* screen, const ThemeMetrics* metrics) const;

  void startWifiScan(bool autoScan = false);
  void requestScan();
  void processWifiScanResults();
  void appendHiddenNetworkEntry();
  void selectNetwork(int index);
  void promptHiddenSsid();
  void promptPasswordEntry();
  void attemptConnection();
  void checkConnectionStatus();
  bool tryAutoConnectCredential(const WifiCredential& cred);
  bool tryNextSavedNetworkFromScan();
  void handleAutoConnectFailure();
  void showNetworkListFromAutoConnect();
  bool hasAttemptedAutoSsid(const std::string& ssid) const;
  static std::string getSignalStrengthIndicator(int32_t rssi);

  void onComplete(bool connected);

 public:
  // statusOverReader: the screen below is a book page, so auto-connect status goes in the reader's slot.
  explicit WifiSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, bool autoConnect = true,
                                 bool statusOverReader = false);
  void onEnter() override;
  void onExit() override;
  void leaveFor(navstrip::Place place) override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return true; }
  // The quiet auto-connect phase draws nothing, so the screen below must stay as it is.
  bool wantsGrayFrame() const override { return !quietPhase(); }
};
