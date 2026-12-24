#include "StatusLine.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <esp_heap_caps.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "components/UITheme.h"

namespace statusline {
namespace {
// #5c5b59, text/secondary: the same level on both panels.
constexpr int WORKING_LEVEL = 10;

char message[64];
bool active = false;
bool drawn = false;
Tone currentTone = Tone::Working;
uint32_t until = 0;  // millis() when a held note ends; 0 = held until clear()
Slot currentReaderSlot;
uint8_t* keptScreen = nullptr;
uint32_t keptLoans = 0;  // frameBufferLoanCount() when the copy last matched the framebuffer

bool expired() { return active && until != 0 && static_cast<int32_t>(millis() - until) >= 0; }
}  // namespace

void set(const char* text, const Tone tone, const uint32_t holdMs) {
  if (!text || !text[0]) {
    clear();
    return;
  }
  snprintf(message, sizeof(message), "%s", text);
  active = true;
  drawn = false;
  currentTone = tone;
  until = holdMs ? millis() + holdMs : 0;
  if (holdMs && until == 0) until = 1;  // 0 means "held"
}

void clear() {
  active = false;
  drawn = false;
}

const char* text() {
  if (expired()) active = false;
  return active ? message : nullptr;
}

Tone tone() { return currentTone; }

void markDrawn() {
  if (active) drawn = true;
}

bool expiredSinceDrawn() {
  if (!expired()) return false;
  active = false;
  const bool wasDrawn = drawn;
  drawn = false;
  return wasDrawn;
}

void keepScreen(GfxRenderer& renderer) {
  dropScreen();
  if (!UITheme::getInstance().isKaft() || !renderer.hasFrameBuffer()) return;
  keptScreen = static_cast<uint8_t*>(heap_caps_malloc(renderer.getBufferSize(), MALLOC_CAP_SPIRAM));
  if (!keptScreen) return;
  memcpy(keptScreen, renderer.getFrameBuffer(), renderer.getBufferSize());
  keptLoans = renderer.frameBufferLoanCount();
}

void dropScreen() {
  heap_caps_free(keptScreen);
  keptScreen = nullptr;
}

void setReaderSlot(const Slot& slot) { currentReaderSlot = slot; }
void clearReaderSlot() { currentReaderSlot = Slot(); }  // Slot{} fails on Apple clang
const Slot& readerSlot() { return currentReaderSlot; }

void drawText(const GfxRenderer& renderer, const Rect& rect, const int fontId, const char* text, const Tone tone) {
  if (!text || !text[0] || rect.width <= 0 || rect.height <= 0) return;
  const std::string shown = renderer.truncatedText(fontId, text, rect.width);
  const int w = renderer.getTextWidth(fontId, shown.c_str());
  if (w > rect.width) return;  // even "…" does not fit
  const int x = rect.x + (rect.width - w) / 2;
  const int y = rect.y + (rect.height - renderer.getLineHeight(fontId)) / 2;
  renderer.drawText(fontId, x, y, shown.c_str(), true);
#if CROSSPOINT_GRAY_UI
  if (tone == Tone::Working && renderer.isGrayFrame()) renderer.tintGray(x, rect.y, w, rect.height, WORKING_LEVEL);
#else
  (void)tone;
#endif
}

void show(GfxRenderer& renderer, const char* text, const Tone tone, const Where where) {
  set(text, tone);
  if (!UITheme::getInstance().isKaft()) {
    GUI.drawPopup(renderer, text);
    return;
  }
  if (!renderer.hasFrameBuffer()) return;  // lent to a chapter build: nothing may draw
  if (keptScreen && renderer.frameBufferLoanCount() != keptLoans) {
    memcpy(renderer.getFrameBuffer(), keptScreen, renderer.getBufferSize());
    keptLoans = renderer.frameBufferLoanCount();
  }

  Slot slot;
  if (where == Where::Reader && currentReaderSlot.fontId != 0) {
    slot = currentReaderSlot;
  } else {
    slot.rect = GUI.statusLineSlot(renderer);
    slot.fontId = GUI.statusLineFont();
  }
  if (slot.rect.width <= 0 || slot.rect.height <= 0) {
    GUI.drawPopup(renderer, text);
    return;
  }

#if CROSSPOINT_GRAY_UI
  // Keep the levels of the screen underneath (text edges, covers) when the panel still shows
  // them; otherwise this frame goes out in black and white, as the pill did.
  const bool ownGrayFrame = !renderer.isGrayFrame() && renderer.grayLevelsCurrent() && renderer.beginGrayFrame();
#endif
  renderer.fillRect(slot.rect.x, slot.rect.y, slot.rect.width, slot.rect.height, false);
  drawText(renderer, slot.rect, slot.fontId, text, tone);
  markDrawn();
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
#if CROSSPOINT_GRAY_UI
  if (ownGrayFrame) renderer.endGrayFrame();
#endif
}

}  // namespace statusline
