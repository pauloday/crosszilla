#include "DragLine.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalMemory.h>
#include <Logging.h>

#include <atomic>

#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "activities/RenderLock.h"
#include "components/MaskIcon.h"
#include "components/theme/Theme.h"

namespace dragline {
namespace {
constexpr int LEAST = 12;  // design px; a finger that moves less is a tap

// A little more than the panel needs for a quick frame. One that comes sooner waits for the last, and the loop with it:
// the light would lag behind the finger.
constexpr uint32_t FRAME_MS = 230;
// The same for one that only makes the line longer, which takes fewer scans (themeSliderFill()).
constexpr uint32_t LONGER_FRAME_MS = 110;
// The frame of the lift takes the fill off. Without one by then, the slider has asked for none.
constexpr uint32_t UNANSWERED_MS = 1000;

// Loop task.
enum class Phase : uint8_t { None, Landed, Dragging, Lifted };
Phase phase = Phase::None;
Rect track;
int from = 0;
int to = 0;
int drawnTo = 0;
int startX = -1;  // where the finger landed; -1: not seen yet
int startY = 0;
uint32_t visit = 0;
uint32_t shownAt = 0;
uint32_t frameMs = FRAME_MS;  // that the last one takes
bool refused = false;  // the panel cannot draw it alone

// The line without the fill. Under the render lock.
struct Saved {
  HalMemory::PsramBuffer pixels;
  size_t bytes = 0;
  Rect rect;
  uint32_t page = 0;  // GfxRenderer::inkResetCount() when it was drawn
  GfxRenderer::Orientation orientation = GfxRenderer::Portrait;
  bool inverted = false;
} saved;
std::atomic<bool> painted{false};

// Where the sliders of the page on show have their knobs. Under the render lock.
struct Knobs {
  static constexpr int MAX = 4;
  Rect track[MAX];
  int permille[MAX] = {};
  int count = 0;
  uint32_t page = 0;  // GfxRenderer::inkResetCount() when they were drawn
} knobs;

bool sameRect(const Rect& a, const Rect& b) {
  return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

int drawnKnob(const GfxRenderer& renderer, const Rect& sliderTrack, const int otherwise) {
  if (knobs.page != renderer.inkResetCount()) return otherwise;
  for (int i = 0; i < knobs.count; ++i) {
    if (sameRect(knobs.track[i], sliderTrack)) return knobs.permille[i];
  }
  return otherwise;
}

// In a gray frame.
void putBack(const GfxRenderer& renderer) {
  painted.store(false, std::memory_order_release);
  if (!saved.pixels) return;
  // Not over a page that was drawn since.
  if (saved.page == renderer.inkResetCount() && saved.orientation == renderer.getOrientation() &&
      saved.inverted == display.isInverted()) {
    const Rect& r = saved.rect;
    renderer.copyBufferToRegion(r.x, r.y, r.width, r.height, saved.pixels.get(), saved.bytes);
  }
  saved.pixels.reset();
}

bool save(const GfxRenderer& renderer, const Rect& rect) {
  saved.bytes = renderer.getRegionByteSize(rect.x, rect.y, rect.width, rect.height);
  if (saved.bytes == 0) return false;
  saved.pixels = HalMemory::allocatePsram(saved.bytes);
  if (!saved.pixels) {
    LOG_ERR("DRAG", "OOM: %u bytes", static_cast<unsigned>(saved.bytes));
    return false;
  }
  if (!renderer.copyRegionToBuffer(rect.x, rect.y, rect.width, rect.height, saved.pixels.get(), saved.bytes)) {
    saved.pixels.reset();
    return false;
  }
  saved.rect = rect;
  saved.page = renderer.inkResetCount();
  saved.orientation = renderer.getOrientation();
  saved.inverted = display.isInverted();
  return true;
}

// Under the render lock.
void draw(const GfxRenderer& renderer) {
  const bool ownGrayFrame = !renderer.isGrayFrame() && renderer.beginGrayFrame();
  if (!renderer.isGrayFrame()) {
    refused = true;
    return;
  }
  const auto clip = renderer.getClipRect();
  renderer.setClipRect(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight());
  // The line that is there already, if any, is within the new one.
  const bool longer = !shown() || (from <= drawnTo ? to >= drawnTo : to <= drawnTo);
  frameMs = longer && !display.isInverted() ? LONGER_FRAME_MS : FRAME_MS;
  putBack(renderer);
  const Rect line = themeSliderLine(renderer, track);
  if (save(renderer, line)) {
    themeSliderFill(renderer, track, from, to);
    painted.store(true, std::memory_order_release);
  }
  // Where the panel cannot draw it alone, no whole frame is drawn for it.
  if (!renderer.displayPress(line.x, line.y, line.width, line.height)) {
    putBack(renderer);
    refused = true;
  }
  renderer.setClipRect(clip[0], clip[1], clip[2], clip[3]);
  drawnTo = to;
  shownAt = millis();
  if (ownGrayFrame) renderer.endGrayFrame();
}
}  // namespace

void begin(const GfxRenderer& renderer, const Rect& sliderTrack, const int permille) {
  if (phase == Phase::Landed || phase == Phase::Dragging) return;
  phase = Phase::Landed;
  track = sliderTrack;
  from = to = permille;
  startX = -1;
  visit = activityManager.visit();
  refused = false;
  renderer.powerUpSoon();
}

void moveTo(const int permille) { to = permille; }

bool shown() { return painted.load(std::memory_order_acquire); }

void follow(const GfxRenderer& renderer, const MappedInputManager& input) {
  if (phase == Phase::None) return;
  if (visit != activityManager.visit()) {
    phase = Phase::None;
    return;
  }
  if (phase == Phase::Lifted) {
    if (shown()) {
      if (millis() - shownAt < UNANSWERED_MS) return;
      activityManager.requestUpdate();
    }
    phase = Phase::None;
    return;
  }
  int x = 0;
  int y = 0;
  const bool held = input.isScreenTouchHeld(x, y);
  if (held && phase == Phase::Landed) {
    if (startX < 0) {
      startX = x;
      startY = y;
    }
    const int least = designToLogical(renderer, LEAST);
    const int dx = x - startX;
    const int dy = y - startY;
    if (dx * dx + dy * dy >= least * least) phase = Phase::Dragging;
  }
  const bool due = phase == Phase::Dragging && !refused && (!held || millis() - shownAt >= frameMs);
  if (!held) phase = Phase::Lifted;
  if (!due) return;
  // A frame in progress takes the fill off anyway, and the next pass draws it again.
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return;
  // A frame drawn since the finger landed, such as the one of the drag before, has moved the knob.
  from = drawnKnob(renderer, track, from);
  if (shown() ? to != drawnTo : to != from) draw(renderer);
}

void knobDrawn(const GfxRenderer& renderer, const Rect& sliderTrack, const int permille) {
  if (knobs.page != renderer.inkResetCount()) knobs.count = 0;
  knobs.page = renderer.inkResetCount();
  int i = 0;
  while (i < knobs.count && !sameRect(knobs.track[i], sliderTrack)) ++i;
  if (i == Knobs::MAX) return;
  if (i == knobs.count) ++knobs.count;
  knobs.track[i] = sliderTrack;
  knobs.permille[i] = permille;
}

void restorePage(const GfxRenderer& renderer) {
  if (!saved.pixels) return;
  // Outside a gray frame the copy would drop the gray levels of the whole page.
  const bool ownGrayFrame = !renderer.isGrayFrame() && renderer.beginGrayFrame();
  putBack(renderer);
  if (ownGrayFrame) renderer.endGrayFrame();
}
}  // namespace dragline
