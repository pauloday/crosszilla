#include "CalibreConnectActivity.h"

#include <ESPmDNS.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <WiFi.h>

#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "WifiSelectionActivity.h"
#include "components/KaftShade.h"
#include "components/MaskIcon.h"
#include "components/StatusLine.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "components/themes/kaft/KaftTheme.h"
#include "fontIds.h"
#include "util/TaskWatchdog.h"

namespace {
constexpr const char* HOSTNAME = "crosspoint";
}  // namespace

void CalibreConnectActivity::onEnter() {
  Activity::onEnter();

  requestUpdate();
  state = CalibreConnectState::WIFI_SELECTION;
  connectedIP.clear();
  connectedSSID.clear();
  lastHandleClientTime = 0;
  lastProgressReceived = 0;
  lastProgressTotal = 0;
  currentUploadName.clear();
  lastCompleteName.clear();
  lastCompleteAt = 0;
  lastProcessedCompleteAt = 0;
  exitRequested = false;

  if (WiFi.status() != WL_CONNECTED) {
    startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                           [this](const ActivityResult& result) {
                             if (!result.isCancelled) {
                               const auto& wifi = std::get<WifiResult>(result.data);
                               connectedIP = wifi.ip;
                               connectedSSID = wifi.ssid;
                             }
                             onWifiSelectionComplete(!result.isCancelled);
                           });
  } else {
    connectedIP = WiFi.localIP().toString().c_str();
    connectedSSID = WiFi.SSID().c_str();
    startWebServer();
  }
}

void CalibreConnectActivity::onExit() {
  Activity::onExit();
  if (ownsStatusLine) statusline::clear();
  ownsStatusLine = false;

  webServer.reset();
  MDNS.end();

  if (WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
    silentRestart();
  }
}

void CalibreConnectActivity::onWifiSelectionComplete(const bool connected) {
  if (!connected) {
    finish();
    return;
  }

  startWebServer();
}

void CalibreConnectActivity::startWebServer() {
  state = CalibreConnectState::SERVER_STARTING;
  requestUpdate();

  MDNS.end();
  if (MDNS.begin(HOSTNAME)) {
    // mDNS is optional for the Calibre plugin but still helpful for users.
    LOG_DBG("CAL", "mDNS started: http://%s.local/", HOSTNAME);
  }

  webServer.reset(new CrossPointWebServer());
  webServer->begin(renderer);

  if (webServer->isRunning()) {
    state = CalibreConnectState::SERVER_RUNNING;
    requestUpdate();
  } else {
    state = CalibreConnectState::ERROR;
    requestUpdate();
  }
}

void CalibreConnectActivity::loop() {
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    exitRequested = true;
  }

  if (webServer && webServer->isRunning()) {
    const unsigned long timeSinceLastHandleClient = millis() - lastHandleClientTime;
    if (lastHandleClientTime > 0 && timeSinceLastHandleClient > 100) {
      LOG_DBG("CAL", "WARNING: %lu ms gap since last handleClient", timeSinceLastHandleClient);
    }

    resetTaskWatchdogIfSubscribed();
    constexpr int MAX_ITERATIONS = 80;
    for (int i = 0; i < MAX_ITERATIONS && webServer->isRunning(); i++) {
      webServer->handleClient();
      if ((i & 0x07) == 0x07) {
        resetTaskWatchdogIfSubscribed();
      }
      if ((i & 0x0F) == 0x0F) {
        yield();
        if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
          exitRequested = true;
          break;
        }
      }
    }
    lastHandleClientTime = millis();

    const auto status = webServer->getWsUploadStatus();
    bool changed = false;
    if (status.inProgress) {
      if (status.received != lastProgressReceived || status.total != lastProgressTotal ||
          status.filename != currentUploadName) {
        lastProgressReceived = status.received;
        lastProgressTotal = status.total;
        currentUploadName = status.filename;
        changed = true;
      }
    } else if (lastProgressReceived != 0 || lastProgressTotal != 0) {
      lastProgressReceived = 0;
      lastProgressTotal = 0;
      currentUploadName.clear();
      changed = true;
    }
    // Only update lastCompleteAt if the server has a NEW value (not one we already processed)
    // This prevents restoring an old value after the 6s timeout clears it
    if (status.lastCompleteAt != 0 && status.lastCompleteAt != lastProcessedCompleteAt) {
      lastCompleteAt = status.lastCompleteAt;
      lastCompleteName = status.lastCompleteName;
      lastProcessedCompleteAt = status.lastCompleteAt;  // Mark this value as processed
      changed = true;
    }
    if (lastCompleteAt > 0 && (millis() - lastCompleteAt) >= 6000) {
      lastCompleteAt = 0;
      lastCompleteName.clear();
      // Note: we DON'T reset lastProcessedCompleteAt here, so we won't re-process the old server value
      changed = true;
    }
    // Upload progress changes on every chunk, and each fast repaint drives the
    // screen's black pixels again; repaint at most every kMinRepaintMs.
    constexpr unsigned long kMinRepaintMs = 5000;
    if (changed) repaintPending = true;
    if (repaintPending && millis() - lastRepaintAt >= kMinRepaintMs) {
      repaintPending = false;
      lastRepaintAt = millis();
      requestUpdate();
    }
  }

  if (exitRequested) {
    finish();
    return;
  }
}

// Figma "Calibre wireless" (484:27280): three list rows under the header, no hint bar. The network
// name and IP address, the setup steps (bold "Setup", four lines 22 design px apart), then "Status"
// with the transfer progress under it.
void CalibreConnectActivity::renderRunningKaft() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const int pad = D(16);
  const int lineH = renderer.getLineHeight(UI_10_FONT_ID);
  int y = metrics.topPadding + metrics.headerHeight;

  const std::string ip = std::string(tr(STR_IP_ADDRESS_PREFIX)) + connectedIP;
  const BaseTheme::ListRowSpec network{connectedSSID.c_str(), nullptr, ip.c_str()};
  GUI.drawRowListRow(renderer, Rect{safe.x, y, safe.width, GUI.rowListMinHeight(renderer)}, network, false);
  y += GUI.rowListMinHeight(renderer);

  const int setupHeight = D(155);
  const int textX = safe.x + pad;
  const int textW = safe.width - 2 * pad;
  renderer.drawText(UI_10_FONT_ID, textX, y + pad + (D(24) - lineH) / 2,
                    renderer.truncatedText(UI_10_FONT_ID, tr(STR_CALIBRE_SETUP), textW, EpdFontFamily::BOLD).c_str(),
                    true, EpdFontFamily::BOLD);
  const char* steps[] = {tr(STR_CALIBRE_INSTRUCTION_1), tr(STR_CALIBRE_INSTRUCTION_2), tr(STR_CALIBRE_INSTRUCTION_3),
                         tr(STR_CALIBRE_INSTRUCTION_4)};
  int lineY = y + pad + D(24) + D(8);
  for (const char* step : steps) {
    renderer.drawText(UI_10_FONT_ID, textX, lineY + (D(22) - lineH) / 2,
                      renderer.truncatedText(UI_10_FONT_ID, step, textW, EpdFontFamily::REGULAR).c_str());
    lineY += D(22);
  }
  kaftGrayFill(renderer, safe.x, y + setupHeight - D(1), safe.width, D(1), KaftShade::DIVIDER);
  y += setupHeight;

  const BaseTheme::ListRowSpec status{tr(STR_CALIBRE_STATUS)};
  GUI.drawRowListRow(renderer, Rect{safe.x, y, safe.width, GUI.rowListMinHeight(renderer)}, status, false);
  y += GUI.rowListMinHeight(renderer) + pad;

  if (lastProgressTotal > 0 && lastProgressReceived <= lastProgressTotal) {
    std::string label = tr(STR_CALIBRE_RECEIVING);
    label += currentUploadName;  // the string already ends in ": "
    renderer.drawText(UI_10_FONT_ID, textX, y,
                      renderer.truncatedText(UI_10_FONT_ID, label.c_str(), textW, EpdFontFamily::REGULAR).c_str());
    GUI.drawProgressBar(renderer, Rect{textX, y + lineH + pad, textW, metrics.progressBarHeight}, lastProgressReceived,
                        lastProgressTotal);
    y += lineH + 2 * pad + metrics.progressBarHeight;
  }
  if (lastCompleteAt > 0 && (millis() - lastCompleteAt) < 6000) {
    const std::string msg = std::string(tr(STR_CALIBRE_RECEIVED)) + lastCompleteName;
    renderer.drawText(UI_10_FONT_ID, textX, y,
                      renderer.truncatedText(UI_10_FONT_ID, msg.c_str(), textW, EpdFontFamily::REGULAR).c_str());
  }
}

void CalibreConnectActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();

  const bool statusOnly = state == CalibreConnectState::SERVER_RUNNING && serverScreenVisit == activityManager.visit();
  const bool kaft = GUI.hasRowList();
  // Kaft has no "Connecting" screen: the header's status line says it over an empty page.
  if (kaft && state == CalibreConnectState::SERVER_STARTING) {
    statusline::set(tr(STR_CALIBRE_STARTING));
    ownsStatusLine = true;
  } else if (ownsStatusLine) {
    statusline::clear();
    ownsStatusLine = false;
  }
  if (!statusOnly) {
    renderer.clearScreen();
    GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, tr(STR_CALIBRE_WIRELESS));
  }
  const auto height = renderer.getLineHeight(UI_10_FONT_ID);
  const auto top = (pageHeight - height) / 2;

  if (kaft && state == CalibreConnectState::SERVER_STARTING) {
    // Nothing under the header.
  } else if (kaft && state == CalibreConnectState::ERROR) {
    drawMessageScreen(renderer, MessageIcon::Error, tr(STR_CONNECTION_FAILED), tr(STR_CALIBRE_FAILED_BODY), nullptr,
                      /*withHeader=*/true);
  } else if (state == CalibreConnectState::SERVER_STARTING) {
    renderer.drawCenteredText(UI_12_FONT_ID, top, tr(STR_CALIBRE_STARTING));
  } else if (state == CalibreConnectState::ERROR) {
    renderer.drawCenteredText(UI_12_FONT_ID, top, tr(STR_CONNECTION_FAILED), true, EpdFontFamily::BOLD);
  } else if (state == CalibreConnectState::SERVER_RUNNING && GUI.hasRowList()) {
    renderRunningKaft();
  } else if (state == CalibreConnectState::SERVER_RUNNING) {
    const int headingHeight = renderer.getTextHeight(UI_12_FONT_ID) + metrics.verticalSpacing * 2;
    const int setupY = metrics.topPadding + metrics.headerHeight + metrics.tabBarHeight + metrics.verticalSpacing * 4;
    const int instructionsY = setupY + headingHeight;
    const int statusY = instructionsY + height * 3 + metrics.verticalSpacing * 4;
    const int statusTop = statusY + headingHeight;
    int y = statusTop;
    if (statusOnly) {
      renderer.fillRect(0, statusTop, pageWidth, pageHeight - statusTop, false);
    } else {
      GUI.drawSubHeader(renderer, Rect{0, metrics.topPadding + metrics.headerHeight, pageWidth, metrics.tabBarHeight},
                        connectedSSID.c_str(), (std::string(tr(STR_IP_ADDRESS_PREFIX)) + connectedIP).c_str());

      renderer.drawText(UI_12_FONT_ID, metrics.contentSidePadding, setupY, tr(STR_CALIBRE_SETUP), true,
                        EpdFontFamily::BOLD);

      renderer.drawText(SMALL_FONT_ID, metrics.contentSidePadding, instructionsY, tr(STR_CALIBRE_INSTRUCTION_1));
      renderer.drawText(SMALL_FONT_ID, metrics.contentSidePadding, instructionsY + height,
                        tr(STR_CALIBRE_INSTRUCTION_2));
      renderer.drawText(SMALL_FONT_ID, metrics.contentSidePadding, instructionsY + height * 2,
                        tr(STR_CALIBRE_INSTRUCTION_3));
      renderer.drawText(SMALL_FONT_ID, metrics.contentSidePadding, instructionsY + height * 3,
                        tr(STR_CALIBRE_INSTRUCTION_4));

      renderer.drawText(UI_12_FONT_ID, metrics.contentSidePadding, statusY, tr(STR_CALIBRE_STATUS), true,
                        EpdFontFamily::BOLD);
    }

    if (lastProgressTotal > 0 && lastProgressReceived <= lastProgressTotal) {
      std::string label = tr(STR_CALIBRE_RECEIVING);
      if (!currentUploadName.empty()) {
        label += ": " + currentUploadName;
        label = renderer.truncatedText(SMALL_FONT_ID, label.c_str(), pageWidth - metrics.contentSidePadding * 2,
                                       EpdFontFamily::REGULAR);
      }
      renderer.drawText(SMALL_FONT_ID, metrics.contentSidePadding, y, label.c_str());
      GUI.drawProgressBar(renderer,
                          Rect{metrics.contentSidePadding, y + height + metrics.verticalSpacing,
                               pageWidth - metrics.contentSidePadding * 2, metrics.progressBarHeight},
                          lastProgressReceived, lastProgressTotal);
      y += height + metrics.verticalSpacing * 2 + metrics.progressBarHeight;
    }

    if (lastCompleteAt > 0 && (millis() - lastCompleteAt) < 6000) {
      std::string msg = std::string(tr(STR_CALIBRE_RECEIVED)) + lastCompleteName;
      msg = renderer.truncatedText(SMALL_FONT_ID, msg.c_str(), pageWidth - metrics.contentSidePadding * 2,
                                   EpdFontFamily::REGULAR);
      renderer.drawText(SMALL_FONT_ID, metrics.contentSidePadding, y, msg.c_str());
    }

    const auto labels = mappedInput.mapLabels(tr(STR_EXIT), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    if (statusOnly) {
      renderer.displayWindow(0, statusTop, pageWidth, pageHeight - statusTop);
      return;
    }
  }
  serverScreenVisit = state == CalibreConnectState::SERVER_RUNNING ? activityManager.visit() : 0;
  renderer.displayBuffer();
}
