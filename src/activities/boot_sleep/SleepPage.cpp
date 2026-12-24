#include "SleepPage.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "components/UITheme.h"
#include "components/themes/kaft/KaftTheme.h"
#include "fontIds.h"

namespace sleeppage {
namespace {

constexpr char FILE_PATH[] = "/.crosspoint/sleep_frame.bin";
constexpr uint32_t FILE_MAGIC = 0x33504C53;  // "SLP3"

// Design px.
constexpr int SIDE = 16;
constexpr int GAP = 12;
constexpr int FONT = UI_10_FONT_ID;
constexpr auto BOLD = EpdFontFamily::BOLD;

struct FileHeader {
  uint32_t magic;
  uint32_t size;
  uint8_t gray;
  uint8_t orientation;
  uint8_t inverted;
  uint8_t unused;
};

const char* word(const State state) {
  switch (state) {
    case State::Asleep:
      return tr(STR_ASLEEP);
    case State::Off:
      return tr(STR_STATE_OFF);
    default:
      return tr(STR_LOADING_STATE);
  }
}

struct Layout {
  int top;
  int left;
  int right;
  int stateLeft;  // room for the longest of the three words
  int textY;
};

Layout layoutOf(const GfxRenderer& r) {
  int top, right, bottom, left;
  r.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  Layout l;
  const int height = kaftFootLineHeight();
  l.top = r.getScreenHeight() - bottom - height;
  const int side = designToLogical(r, SIDE);
  l.left = left + side;
  l.right = r.getScreenWidth() - right - side;
  int widest = 0;
  for (const State s : {State::Asleep, State::Off, State::Loading}) {
    widest = std::max(widest, r.getTextWidth(FONT, word(s), BOLD));
  }
  l.stateLeft = l.right - widest;
  l.textY = l.top + (height - r.getLineHeight(FONT)) / 2;
  return l;
}

// Runs `draw` so that the grays of the page under it stay as they are.
template <typename Draw>
void inFrame(GfxRenderer& r, Draw&& draw) {
#if CROSSPOINT_GRAY_UI
  const bool gray = !r.isGrayFrame() && r.grayLevelsCurrent() && r.beginGrayFrame();
  draw();
  if (gray) r.endGrayFrame();
#else
  draw();
#endif
}

void drawState(GfxRenderer& r, const Layout& l, const State state) {
  const int x = l.stateLeft - designToLogical(r, 2);
  r.fillRect(x, l.top, r.getScreenWidth() - x, r.getScreenHeight() - l.top, true);
  const char* text = word(state);
  const int width = r.getTextWidth(FONT, text, BOLD);
  r.drawText(FONT, l.right - width, l.textY, text, false, BOLD);
}

}  // namespace

bool wanted(const bool fromTimeout) {
  return SETTINGS.sleepScreen == CrossPointSettings::SLEEP_SCREEN_MODE::QUICK_RESUME ||
         (fromTimeout &&
          SETTINGS.quickResumeSleepScreen == CrossPointSettings::QUICK_RESUME_SLEEP_SCREEN::QUICK_RESUME_AFTER_TIMEOUT);
}

void show(GfxRenderer& r, const std::string& title, const State state) {
  const Layout l = layoutOf(r);
  inFrame(r, [&] {
    // White on black, so that it is not taken for a part of the screen under it.
    r.fillRect(0, l.top, r.getScreenWidth(), r.getScreenHeight() - l.top, true);
    if (!title.empty()) {
      const std::string shown =
          r.truncatedText(FONT, title.c_str(), l.stateLeft - designToLogical(r, GAP) - l.left, BOLD);
      r.drawText(FONT, l.left, l.textY, shown.c_str(), false, BOLD);
    }
    drawState(r, l, state);
    r.displayBuffer(HalDisplay::FAST_REFRESH);
  });
}

void showState(GfxRenderer& r, const State state, const bool wait) {
  const Layout l = layoutOf(r);
  inFrame(r, [&] {
    drawState(r, l, state);
    if (wait) {
      r.displayBuffer(HalDisplay::FAST_REFRESH);
    } else {
      r.displayBufferAsync(HalDisplay::FAST_REFRESH);
    }
  });
}

bool save(const GfxRenderer& r) {
  const unsigned long start = millis();
  const uint8_t* data = nullptr;
  size_t size = 0;
#if CROSSPOINT_GRAY_UI
  data = r.packGrayScreen(size);
#endif
  const bool gray = data != nullptr;
  if (!gray) {
    data = r.getFrameBuffer();
    size = r.getBufferSize();
  }
  if (!data) return false;
  const FileHeader header{FILE_MAGIC,
                          static_cast<uint32_t>(size),
                          static_cast<uint8_t>(gray),
                          static_cast<uint8_t>(r.getOrientation()),
                          static_cast<uint8_t>(display.isInverted()),
                          0};
  HalFile file;
  if (!Storage.openFileForWrite("SLP", FILE_PATH, file)) return false;
  const bool ok = file.write(&header, sizeof(header)) == sizeof(header) && file.write(data, size) == size;
  file.close();
  if (!ok) {
    LOG_ERR("SLP", "Could not save the page");
    Storage.remove(FILE_PATH);
    return false;
  }
  LOG_INF("SLP", "Page saved: %u bytes, %lu ms", static_cast<unsigned>(size), millis() - start);
  return true;
}

void discard() {
  if (Storage.exists(FILE_PATH)) Storage.remove(FILE_PATH);
}

bool restore(GfxRenderer& r) {
  const unsigned long start = millis();
  if (!Storage.exists(FILE_PATH)) return false;
  HalFile file;
  if (!Storage.openFileForRead("SLP", FILE_PATH, file)) return false;
  FileHeader header{};
  bool ok = file.read(&header, sizeof(header)) == static_cast<int>(sizeof(header)) && header.magic == FILE_MAGIC &&
            header.orientation <= GfxRenderer::Orientation::LandscapeCounterClockwise;
  if (ok) {
    uint8_t* into = nullptr;
    size_t size = 0;
#if CROSSPOINT_GRAY_UI
    if (header.gray) into = r.grayScreenStorage(size);
#endif
    if (!header.gray) {
      into = r.getFrameBuffer();
      size = r.getBufferSize();
    }
    ok = into && size == header.size && file.read(into, size) == static_cast<int>(size);
  }
  file.close();
  if (!ok) {
    LOG_ERR("SLP", "The saved page cannot be used");
    return false;
  }
#if CROSSPOINT_GRAY_UI
  if (header.gray) r.unpackGrayScreen();
#endif
  display.setInverted(header.inverted != 0);
  r.setOrientation(static_cast<GfxRenderer::Orientation>(header.orientation));
  r.adoptShownFrame();
  LOG_INF("SLP", "Page restored in %lu ms", millis() - start);
  return true;
}

}  // namespace sleeppage
