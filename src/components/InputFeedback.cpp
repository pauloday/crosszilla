#include "InputFeedback.h"

#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalMemory.h>
#include <Logging.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "activities/RenderLock.h"
#include "components/theme/Shade.h"
#include "components/theme/Theme.h"

namespace inputfeedback {
namespace {
FeedbackState state;
const GfxRenderer* shownRenderer = nullptr;
Rect shownRect{};
bool shownActing = false;  // filled
bool shownKey = false;     // a key of the keyboard: right angles instead

// Loop task: where the finger landed, and since when it is gone from the control it landed on.
int landedX = 0;
int landedY = 0;
bool gone = false;
unsigned long goneAt = 0;
constexpr unsigned long WIPE_AFTER_MS = 200;

// Design px.
constexpr int INSET = 4;
constexpr int RADIUS = 8;
constexpr int LINE = 2;
constexpr int LEAVE_MARGIN = 20;  // a finger rolls a little during a tap
constexpr int LEAVE_TRAVEL = 52;

// What the press covered. Under the render lock.
struct Saved {
  HalMemory::PsramBuffer pixels;
  size_t bytes = 0;
  Rect rect;
  uint32_t page = 0;  // GfxRenderer::inkResetCount() when it was painted
  GfxRenderer::Orientation orientation = GfxRenderer::Portrait;
  bool inverted = false;
} saved;

constexpr int MAX_TARGETS = 64;  // the grid of ListPager has the most
struct Targets {
  Rect rect[MAX_TARGETS];
  Rect marked[MAX_TARGETS];  // where the mark goes
  int count = 0;
  Rect icon[MAX_TARGETS];  // of circle()
  int circles = 0;
  uint32_t page = 0;
} targets;

bool sameRect(const Rect& a, const Rect& b) {
  return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

bool contains(const Rect& r, const int x, const int y) {
  return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

// Where the mark of the control at `rect` go.
Rect markedPart(const Rect& rect) {
  for (int i = 0; i < targets.count; ++i) {
    if (sameRect(targets.rect[i], rect)) return targets.marked[i];
  }
  return rect;
}

// Freed when it is put back: a press lasts a moment, and a wide control takes up to 100 KB. Without the memory the
// angles stay until the next full frame.
void savePage(const GfxRenderer& renderer, const Rect& rect) {
  const size_t bytes = renderer.getRegionByteSize(rect.x, rect.y, rect.width, rect.height);
  if (bytes == 0) return;
  saved.pixels = HalMemory::allocatePsram(bytes);
  if (!saved.pixels) {
    LOG_ERR("PRESS", "OOM: %u bytes", static_cast<unsigned>(bytes));
    return;
  }
  if (!renderer.copyRegionToBuffer(rect.x, rect.y, rect.width, rect.height, saved.pixels.get(), bytes)) {
    saved.pixels.reset();
    return;
  }
  saved.bytes = bytes;
  saved.rect = rect;
  saved.page = renderer.inkResetCount();
  saved.orientation = renderer.getOrientation();
  saved.inverted = display.isInverted();
}

void putBack(const GfxRenderer& renderer) {
  if (!saved.pixels) return;
  // Not over a page that was drawn since.
  if (saved.page == renderer.inkResetCount() && saved.orientation == renderer.getOrientation() &&
      saved.inverted == display.isInverted()) {
    const Rect& r = saved.rect;
    // Outside a gray frame the copy would drop the gray levels of the whole page.
    const bool ownGrayFrame = !renderer.isGrayFrame() && renderer.beginGrayFrame();
    renderer.copyBufferToRegion(r.x, r.y, r.width, r.height, saved.pixels.get(), saved.bytes);
    if (ownGrayFrame) renderer.endGrayFrame();
  }
  saved.pixels.reset();
}

bool isDark(const GfxRenderer& renderer, const Rect& rect) {
  int dark = 0;
  for (const int x : {rect.x + rect.width / 8, rect.x + rect.width * 7 / 8}) {
    for (const int y : {rect.y + rect.height / 8, rect.y + rect.height * 7 / 8}) dark += renderer.grayAt(x, y) >= 12;
  }
  return dark >= 3;
}

// The outline of a mark, in panel pixels: a rounded box, or a circle.
struct Shape {
  Rect box;
  int radius = 0;
  bool ring = false;  // of an icon: turns gray when it is there already
};

// The circle of the icon on `control`, else the whole control.
Shape shapeOf(const GfxRenderer& renderer, const Rect& control) {
  if (targets.page == renderer.inkResetCount()) {
    for (int i = targets.circles - 1; i >= 0; --i) {
      const Rect& icon = targets.icon[i];
      if (!contains(control, icon.x + icon.width / 2, icon.y + icon.height / 2)) continue;
      const Rect ring = themeRingPixels(renderer, icon);
      return {ring, ring.width / 2, true};
    }
  }
  const Rect part = markedPart(control);
  const int inset = designToLogical(renderer, INSET);
  int x = part.x + inset, y = part.y + inset, width = part.width - 2 * inset, height = part.height - 2 * inset;
  int left = 0, top = 0, radius = designToLogical(renderer, RADIUS), other = radius;
  renderer.physicalRect(x, y, width, height);
  renderer.physicalRect(left, top, radius, other);
  return {Rect(x, y, width, height), std::max(0, std::min({radius, width / 2, height / 2})), false};
}

// All that a mark of this shape can change, in the units of the controls.
Rect areaOf(const GfxRenderer& renderer, const Shape& shape) {
  const float scale = renderer.uiScale();
  const int left = std::max(0, static_cast<int>(std::floor(shape.box.x / scale)) - 1);
  const int top = std::max(0, static_cast<int>(std::floor(shape.box.y / scale)) - 1);
  const int right = std::min(renderer.getScreenWidth(),
                             static_cast<int>(std::ceil((shape.box.x + shape.box.width) / scale)) + 1);
  const int bottom = std::min(renderer.getScreenHeight(),
                              static_cast<int>(std::ceil((shape.box.y + shape.box.height) / scale)) + 1);
  return Rect(left, top, right - left, bottom - top);
}

// How far the edge of a shape is from the side of its box in the row `row`.
int indentAt(const int row, const int height, const int radius) {
  const float fromEdge = std::min(row, height - 1 - row) + 0.5f;
  if (fromEdge >= radius) return 0;
  const float up = radius - fromEdge;
  return static_cast<int>(std::lround(radius - std::sqrt(radius * radius - up * up)));
}

// Turns the black ring of a chosen icon gray, with its soft edge, which goes a pixel beyond the line on both sides.
void grayRing(const GfxRenderer& renderer, const Rect& ring, const int line) {
  uint8_t lut[16];
  for (int ink = 0; ink < 16; ++ink) lut[ink] = std::min(ink, Shade::INTERACTION_PRESS);
  const Rect box(ring.x - 1, ring.y - 1, ring.width + 2, ring.height + 2);
  const int wide = line + 2;
  for (int row = 0; row < box.height; ++row) {
    const int indent = indentAt(row, box.height, box.width / 2);
    const int inner = row - wide;
    const bool whole = inner < 0 || inner >= box.height - 2 * wide;
    const int side = whole ? box.width - 2 * indent
                           : wide + indentAt(inner, box.height - 2 * wide, box.width / 2 - wide) - indent;
    renderer.remapGray(box.x + indent, box.y + row, side, 1, lut);
    if (!whole) renderer.remapGray(box.x + box.width - indent - side, box.y + row, side, 1, lut);
  }
}

// Under the render lock. Saves what the control looks like, then draws the gray outline, or once it is `acting` the
// whole shape in the same gray. Only paper turns gray, or only ink on a black control: what is drawn on it stays.
void mark(const GfxRenderer& renderer, const Rect& control, const Shape& shape, const Rect& area, const bool acting) {
  const auto clip = renderer.getClipRect();
  renderer.setClipRect(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight());
  savePage(renderer, area);
  const bool dark = isDark(renderer, markedPart(control));
  if (shownKey) {
    themeCornerAngles(renderer, markedPart(control), !dark);
  } else {
    uint8_t lut[16];
    // With three shades there is one gray, for paper and for ink.
    const int onInk = display.threeShades() ? Shade::INTERACTION_PRESS : Shade::INK - Shade::INTERACTION_PRESS;
    for (int ink = 0; ink < 16; ++ink) {
      lut[ink] = dark ? std::min(ink, onInk) : std::max(ink, Shade::INTERACTION_PRESS);
    }
    int left = 0, top = 0, line = designToLogical(renderer, LINE), other = line;
    renderer.physicalRect(left, top, line, other);
    const GfxRenderer::PhysicalScope physical(renderer);
    if (shape.ring) grayRing(renderer, shape.box, line);
    const Rect& box = shape.box;
    for (int row = 0; row < box.height; ++row) {
      const int indent = indentAt(row, box.height, shape.radius);
      const int y = box.y + row;
      const int inner = row - line;
      if (acting || inner < 0 || inner >= box.height - 2 * line) {
        renderer.remapGray(box.x + indent, y, box.width - 2 * indent, 1, lut);
        continue;
      }
      const int side = line + indentAt(inner, box.height - 2 * line, std::max(0, shape.radius - line)) - indent;
      renderer.remapGray(box.x + indent, y, side, 1, lut);
      renderer.remapGray(box.x + box.width - indent - side, y, side, 1, lut);
    }
  }
  state.painted();
  renderer.setClipRect(clip[0], clip[1], clip[2], clip[3]);
}

// The finger is off the control, or went so far on it that its lift is no tap (InputManager::TOUCH_TAP_RELEASE_SLOP_PX).
bool leftControl(const GfxRenderer& renderer, const int x, const int y) {
  const int margin = designToLogical(renderer, LEAVE_MARGIN);
  const int travel = designToLogical(renderer, LEAVE_TRAVEL);
  return x < shownRect.x - margin || x >= shownRect.x + shownRect.width + margin || y < shownRect.y - margin ||
         y >= shownRect.y + shownRect.height + margin || std::abs(x - landedX) > travel || std::abs(y - landedY) > travel;
}

// Takes the mark of a press that the finger left off the panel. Most swipes ask for a frame of their own, which does it
// without a quick frame before it.
void wipeLeft(const GfxRenderer& renderer) {
  if (!gone) return;
  if (state.visible()) {
    if (millis() - goneAt < WIPE_AFTER_MS) return;
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock()) return;
    if (state.visible()) {
      const Rect rect = saved.rect;
      const bool restored = saved.pixels != nullptr;
      const bool ownGrayFrame = !renderer.isGrayFrame() && renderer.beginGrayFrame();
      putBack(renderer);
      const bool shown = restored && renderer.displayPress(rect.x, rect.y, rect.width, rect.height);
      if (ownGrayFrame) renderer.endGrayFrame();
      state.drawn();
      if (!shown) activityManager.requestUpdate();
    }
  }
  gone = false;
}

Token showPress(const GfxRenderer& renderer, const Rect& rect, bool acting, const bool key) {
  if (rect.width <= 0 || rect.height <= 0) return 0;
  acting = acting || !state.touching();
  const Token current = state.current();
  const bool same = current != 0 && !state.held() && shownRenderer == &renderer && sameRect(shownRect, rect);
  if (same && state.visible() && (shownActing || !acting)) return current;
  gone = false;
  renderer.powerUpSoon();
  RenderLock lock;
  shownRenderer = &renderer;
  shownRect = rect;
  shownActing = acting;
  shownKey = key;
  const Token token = same ? current : state.begin();
  const bool ownGrayFrame = !renderer.isGrayFrame() && renderer.beginGrayFrame();
  const bool replaces = saved.pixels != nullptr;
  const Rect old = saved.rect;
  putBack(renderer);
  const Shape shape = shapeOf(renderer, rect);
  const Rect area = key ? markedPart(rect) : areaOf(renderer, shape);
  Rect changed = area;
  if (replaces) {
    changed.x = std::min(area.x, old.x);
    changed.y = std::min(area.y, old.y);
    changed.width = std::max(area.x + area.width, old.x + old.width) - changed.x;
    changed.height = std::max(area.y + area.height, old.y + old.height) - changed.y;
  }
  mark(renderer, rect, shape, area, acting);
  // The panel draws it while the action already runs. Where it cannot, no whole frame is drawn for the press alone. A mark
  // that is on the panel already still needs the frame that takes it off.
  if (!renderer.displayPress(changed.x, changed.y, changed.width, changed.height) && !same) {
    putBack(renderer);
    state.drawn();
  }
  if (ownGrayFrame) renderer.endGrayFrame();
  return token;
}
}  // namespace

Token show(const GfxRenderer& renderer, const Rect& rect, const bool acting) {
  return showPress(renderer, rect, acting, /*key=*/false);
}

Token showKey(const GfxRenderer& renderer, const Rect& rect) {
  return showPress(renderer, rect, /*acting=*/true, /*key=*/true);
}

Token hold() { return state.hold(); }

void complete(const Token token) {
  if (state.complete(token)) activityManager.requestUpdate();
}

void cancel() {
  if (state.cancel()) activityManager.requestUpdate();
}

void settle() { state.finish(state.current()); }

void reset() { state.reset(); }

Pass::Pass(const bool touching) { state.beginPass(touching); }

Pass::~Pass() { end(); }

void Pass::end() {
  if (ended_) return;
  ended_ = true;
  if (state.endPass()) activityManager.requestUpdate();
}

bool working() { return state.working(); }

bool framesWait() { return state.framesWait(); }

void restorePage(const GfxRenderer& renderer) {
  state.drawn();
  putBack(renderer);
}

void redrawn(const GfxRenderer& renderer, const Rect& rect) {
  // Once in a frame: restorePage() has emptied `saved`.
  if (state.current() == 0 || saved.pixels || shownRenderer != &renderer || !sameRect(shownRect, rect)) return;
  const Shape shape = shapeOf(renderer, rect);
  mark(renderer, rect, shape, shownKey ? markedPart(rect) : areaOf(renderer, shape), shownActing);
}

void target(const GfxRenderer& renderer, const Rect& rect) { target(renderer, rect, rect); }

void target(const GfxRenderer& renderer, const Rect& rect, const Rect& marked) {
  if (rect.width <= 0 || rect.height <= 0) return;
  if (targets.page != renderer.inkResetCount()) clearTargets();
  targets.page = renderer.inkResetCount();
  int i = 0;
  while (i < targets.count && !sameRect(targets.rect[i], rect)) ++i;
  if (i < MAX_TARGETS) {
    targets.rect[i] = rect;
    targets.marked[i] = marked;
    targets.count = std::max(targets.count, i + 1);
  }
  redrawn(renderer, rect);
}

void circle(const GfxRenderer& renderer, const Rect& icon) {
  if (targets.page != renderer.inkResetCount()) clearTargets();
  targets.page = renderer.inkResetCount();
  int i = 0;
  while (i < targets.circles && !sameRect(targets.icon[i], icon)) ++i;
  if (i >= MAX_TARGETS) return;
  targets.icon[i] = icon;
  targets.circles = std::max(targets.circles, i + 1);
}

void clearTargets() { targets.count = targets.circles = 0; }

void coverTargets(const Rect& r) {
  int kept = 0;
  for (int i = 0; i < targets.count; ++i) {
    const Rect& t = targets.rect[i];
    if (t.x < r.x + r.width && t.x + t.width > r.x && t.y < r.y + r.height && t.y + t.height > r.y) continue;
    targets.rect[kept] = targets.rect[i];
    targets.marked[kept++] = targets.marked[i];
  }
  targets.count = kept;
  kept = 0;
  for (int i = 0; i < targets.circles; ++i) {
    const Rect& c = targets.icon[i];
    if (!contains(r, c.x + c.width / 2, c.y + c.height / 2)) targets.icon[kept++] = c;
  }
  targets.circles = kept;
}

void pressTarget(const GfxRenderer& renderer, const MappedInputManager& input) {
  static bool fingerDown = false;
  wipeLeft(renderer);
  int x = 0;
  int y = 0;
  if (!input.wasScreenTouchPressed(x, y)) {
    if (fingerDown && state.current() != 0 && !state.held() && input.lastScreenTouch(x, y) &&
        leftControl(renderer, x, y)) {
      input.cancelTap();
      state.drop();
      gone = true;
      goneAt = millis();
    }
    if (!fingerDown || input.isScreenTouchHeld(x, y)) return;
    fingerDown = false;
    if (state.held() || state.current() == 0) return;
    if (input.wasScreenTapped(x, y) && contains(shownRect, x, y)) {
      show(renderer, shownRect, /*acting=*/true);
      return;
    }
    // Lifted somewhere else: nothing was asked for. In a loop that blocks a pass, the press would stay on.
    cancel();
    return;
  }
  fingerDown = true;
  landedX = x;
  landedY = y;
  Rect hit;
  {
    // A frame in progress is about to change the screen: do not wait for it.
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock() || targets.page != renderer.inkResetCount()) return;
    for (int i = targets.count - 1; i >= 0; --i) {  // the one drawn last lies on top
      const Rect& r = targets.rect[i];
      if (!contains(r, x, y)) continue;
      hit = r;
      break;
    }
  }
  show(renderer, hit);
}
}  // namespace inputfeedback
