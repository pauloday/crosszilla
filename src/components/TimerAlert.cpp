#include "TimerAlert.h"

#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalMemory.h>
#include <HalPowerManager.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>

#include "CrossPointSettings.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "UiFontIds.h"
#include "activities/ActivityManager.h"
#include "activities/RenderLock.h"
#include "components/DragLine.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/SideMark.h"
#include "components/icons/controlCenterIcons.h"
#include "components/theme/Theme.h"
#include "fontIds.h"
#include "timers/Timers.h"

namespace timeralert {
namespace {
constexpr auto BOLD = EpdFontFamily::BOLD;
constexpr int TITLE_FONT = UI_12_FONT_ID;
constexpr int FONT = UI_10_FONT_ID;

// Design px.
constexpr int HEIGHT = 112;
constexpr int TITLE_TOP = 6;
constexpr int ROW = 48;
constexpr int SIDE = 16;
constexpr int BUTTON_WIDTH = 88;
constexpr int GAP = 12;

constexpr int MOST_MINUTES = 30;

struct Layout {
  Rect bar, title, button, minus, track, plus;
};

// Under the render lock.
bool allowed = false;
int foot = 0;
bool visible = false;
uint16_t shownId = 0;
int minutes = 0;  // more time
uint32_t shownSeconds = 0;
Rect secondsRect;
bool drawn = false;  // on the framebuffer, over the page `page`
uint32_t page = 0;
GfxRenderer::Orientation orientation = GfxRenderer::Portrait;
struct {
  HalMemory::PsramBuffer pixels;
  size_t bytes = 0;
  Rect rect;
} saved;

// Loop task.
bool touching = false;
bool dragging = false;
bool inverted = false;  // the panel shows the flash

bool contains(const Rect& r, const int x, const int y) {
  return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

Layout layout(const GfxRenderer& r) {
  const auto D = [&r](const int px) { return designToLogical(r, px); };
  const int width = r.getScreenWidth();
  const int top = r.getScreenHeight() - foot - D(HEIGHT);
  Layout at;
  at.bar = Rect(0, top, width, D(HEIGHT));
  at.button = Rect(width - D(BUTTON_WIDTH), top + D(TITLE_TOP), D(BUTTON_WIDTH), D(ROW));
  at.title = Rect(D(SIDE), at.button.y, at.button.x - D(SIDE), D(ROW));
  themeSliderCells(r, Rect(0, at.button.y + D(ROW), width, D(ROW)), at.minus, at.track, at.plus);
  return at;
}

void drawSeconds(const GfxRenderer& r, const uint32_t seconds) {
  char text[16] = "+";
  timers::formatSeconds(text + 1, sizeof(text) - 1, seconds);
  themeCell(r, secondsRect);
  if (r.getTextWidth(FONT, text) <= secondsRect.width) {
    r.drawText(FONT, secondsRect.x, secondsRect.y + (secondsRect.height - r.getLineHeight(FONT)) / 2, text);
  }
  shownSeconds = seconds;
}

void drawBar(const GfxRenderer& r) {
  const auto D = [&r](const int px) { return designToLogical(r, px); };
  const timers::Snapshot timers = timers::snapshot();
  const Layout at = layout(r);
  themeCell(r, at.bar);
  themeDottedHLine(r, at.bar.x, at.bar.y, at.bar.width, D(1));

  char text[48];
  if (timers.ended.minutes == 1) {
    snprintf(text, sizeof(text), "%s", tr(STR_TIMER_UP_ONE));
  } else {
    snprintf(text, sizeof(text), tr(STR_TIMER_UP_FORMAT), timers.ended.minutes);
  }
  const int titleWidth = r.getTextWidth(TITLE_FONT, text, BOLD);
  r.drawText(TITLE_FONT, at.title.x, at.title.y + (at.title.height - r.getLineHeight(TITLE_FONT)) / 2, text, true,
             BOLD);
  const int x = at.title.x + titleWidth + D(GAP);
  secondsRect = Rect(x, at.title.y + D(8), std::max(0, at.button.x - x), at.title.height - D(16));
  drawSeconds(r, static_cast<uint32_t>(std::max(0, -static_cast<int>(timers.ended.left))));

  const char* const label = minutes > 0 ? tr(STR_TIMER_START) : tr(STR_TIMER_STOP);
  themeTextButton(r, at.button, label, TITLE_FONT);
  themeUnderline(r, at.button, r.getTextWidth(TITLE_FONT, label, BOLD));

  char left[24];
  char right[16] = "";
  if (minutes > 0) {
    timers::formatMinutes(left, sizeof(left), minutes);
    timers::formatClock(right, sizeof(right), minutes * 60);
  } else {
    snprintf(left, sizeof(left), "%s", tr(STR_TIMER_MORE_TIME));
  }
  themeSlider(r, themeSliderTrack(r, at.track), FONT, left, right, minutes * 1000 / MOST_MINUTES);
  const int icon = D(24);
  for (const bool plus : {false, true}) {
    const Rect& cell = plus ? at.plus : at.minus;
    drawMaskArt(r, plus ? icon_cc_plus : icon_cc_minus, CC_ICON_SRC, cell.x + (cell.width - icon) / 2,
                cell.y + (cell.height - icon) / 2, icon, true);
  }
  for (const Rect& rect : {at.button, at.minus, at.plus}) inputfeedback::target(r, rect);
}

void savePage(const GfxRenderer& r, const Rect& rect) {
  saved.rect = rect;
  saved.bytes = r.getRegionByteSize(rect.x, rect.y, rect.width, rect.height);
  saved.pixels = HalMemory::allocatePsram(saved.bytes);
  if (!saved.pixels) {
    LOG_ERR("TMR", "OOM: %u bytes", static_cast<unsigned>(saved.bytes));
  } else if (!r.copyRegionToBuffer(rect.x, rect.y, rect.width, rect.height, saved.pixels.get(), saved.bytes)) {
    saved.pixels.reset();
  }
}

bool onPage(const GfxRenderer& r) { return drawn && page == r.inkResetCount() && orientation == r.getOrientation(); }

// The renderer's overlay: the bar goes over the frame that is about to be shown.
void overlay(const GfxRenderer& r) {
  if (!visible || !allowed || onPage(r)) return;
  const auto clip = r.getClipRect();
  r.setClipRect(0, 0, r.getScreenWidth(), r.getScreenHeight());
  savePage(r, layout(r).bar);
  inputfeedback::coverTargets(layout(r).bar);
  drawBar(r);
  r.setClipRect(clip[0], clip[1], clip[2], clip[3]);
  drawn = true;
  page = r.inkResetCount();
  orientation = r.getOrientation();
}

void takeOff(const GfxRenderer& r) {
  if (onPage(r) && saved.pixels) {
    const bool ownGrayFrame = !r.isGrayFrame() && r.grayLevelsCurrent() && r.beginGrayFrame();
    const Rect& rect = saved.rect;
    r.copyBufferToRegion(rect.x, rect.y, rect.width, rect.height, saved.pixels.get(), saved.bytes);
    if (ownGrayFrame) r.endGrayFrame();
  }
  saved.pixels.reset();
  drawn = false;
}

// Loop task, under the render lock: draws a part of the bar that is on the page, or all of it. False where only a whole
// frame can.
template <typename Paint>
bool update(const GfxRenderer& r, const Rect* const part, const Paint& paint) {
  if (!onPage(r) || !r.hasFrameBuffer() || !r.grayLevelsCurrent()) return false;
  HalPowerManager::Lock powerLock;
  dragline::restorePage(r);
  sidemark::restorePage(r);
  if (!part) inputfeedback::restorePage(r);
  if (!r.beginGrayFrame()) return false;
  paint();
  const Rect rect = part ? *part : layout(r).bar;
  const bool shown = r.displayPress(rect.x, rect.y, rect.width, rect.height);
  if (!shown) r.displayMenu();
  r.endGrayFrame();
  return true;
}

void redraw(const GfxRenderer& r) {
  RenderLock lock;
  if (!update(r, nullptr, [&r] { drawBar(r); })) activityManager.requestUpdate();
}

void setMinutes(const int value) {
  RenderLock lock;
  minutes = std::clamp(value, 0, MOST_MINUTES);
}

int minutesAt(const GfxRenderer& r, const Rect& track, const int x) {
  const Rect line = themeSliderTrack(r, track);
  return std::clamp(((x - line.x) * MOST_MINUTES + line.width / 2) / std::max(1, line.width), 0, MOST_MINUTES);
}

// Turns the colors of what is on the panel, without drawing it again.
void flash(const GfxRenderer& r) {
  const bool turned = timers::flashed();
  if (turned == inverted) return;
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock() || !r.hasFrameBuffer()) return;
  HalPowerManager::Lock powerLock;
  inverted = turned;
  display.setInverted((SETTINGS.screenInverted != 0) != turned);
  const bool grayFrame = r.beginGrayFrame();
  r.displayBuffer();
  if (grayFrame) r.endGrayFrame();
}
}  // namespace

void begin(GfxRenderer& renderer) {
  renderer.setOverlay(&overlay, [](const GfxRenderer& r) {
    sidemark::restorePage(r);
    takeOff(r);
  });
}

void beforeRender(const GfxRenderer& renderer, const bool isAllowed, const int newFoot) {
  takeOff(renderer);
  allowed = isAllowed;
  foot = newFoot;
}

void afterRender(const GfxRenderer& renderer) {
  if (!visible || !allowed || onPage(renderer) || !renderer.hasFrameBuffer()) return;
  const bool grayFrame = renderer.beginGrayFrame();
  renderer.displayBuffer();
  if (grayFrame) renderer.endGrayFrame();
}

void hide(const GfxRenderer& renderer) {
  RenderLock lock;
  beforeRender(renderer, false, 0);
}

void tick(const GfxRenderer& r) {
  const timers::Snapshot timers = timers::snapshot();
  if (allowed || inverted) flash(r);
  if (timers.up != visible || (timers.up && timers.ended.id != shownId)) {
    bool whole = true;
    {
      RenderLock lock(RenderLock::Mode::Try);
      if (!lock.ownsLock()) return;
      const bool appears = timers.up && !visible;
      visible = timers.up;
      shownId = timers.ended.id;
      minutes = 0;
      if (!allowed) return;
      if (appears && r.hasFrameBuffer()) {
        HalPowerManager::Lock powerLock;
        inputfeedback::restorePage(r);
        dragline::restorePage(r);
        sidemark::restorePage(r);
        if (r.beginGrayFrame()) {
          r.displayMenu();  // with the overlay
          r.endGrayFrame();
          whole = !onPage(r);
        }
      }
    }
    if (whole) activityManager.requestUpdate();
    return;
  }
  if (!visible || !allowed || touching) return;
  const auto seconds = static_cast<uint32_t>(std::max(0, -static_cast<int>(timers.ended.left)));
  // After ten minutes the seconds say nothing any more, and each is a frame.
  if (seconds == shownSeconds || (seconds > 600 && seconds % 60 != 0)) return;
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return;
  update(r, &secondsRect, [&] { drawSeconds(r, seconds); });
  r.powerDownSoon();
}

bool handleTouch(const GfxRenderer& r, const MappedInputManager& input) {
  int x = 0;
  int y = 0;
  Layout at;
  const bool pressed = input.wasScreenTouchPressed(x, y);
  if (!touching) {
    if (!pressed) return false;
    {
      RenderLock lock;
      if (!visible || !allowed || !onPage(r)) return false;
      at = layout(r);
    }
    if (!contains(at.bar, x, y)) return false;
    touching = true;
    timers::silence();
    flash(r);
    dragging = contains(at.track, x, y);
    if (dragging) {
      dragline::begin(r, themeSliderTrack(r, at.track), minutes * 1000 / MOST_MINUTES);
      setMinutes(minutesAt(r, at.track, x));
    }
    return true;
  }
  {
    RenderLock lock;
    at = layout(r);
  }
  if (input.isScreenTouchHeld(x, y)) {
    if (dragging) {
      setMinutes(minutesAt(r, at.track, x));
      dragline::moveTo(minutes * 1000 / MOST_MINUTES);
    }
    return true;
  }
  touching = false;
  const bool wasDragging = dragging;
  dragging = false;
  const bool tapped = input.wasScreenTapped(x, y);
  input.discardBufferedTouch();
  if (wasDragging) {
    redraw(r);
  } else if (tapped && contains(at.button, x, y)) {
    haptic_feedback::touchAction();
    if (minutes > 0) {
      timers::more(minutes);
    } else {
      timers::dismiss();
    }
  } else if (tapped && (contains(at.minus, x, y) || contains(at.plus, x, y))) {
    haptic_feedback::touchAction();
    setMinutes(minutes + (contains(at.plus, x, y) ? 1 : -1));
    redraw(r);
  }
  return true;
}

}  // namespace timeralert
