#include "EpdiyDriver.h"

#include <BoardConfig.h>

#if FREEINK_DRIVER_EPDIY
#include <MetalioPlusEpdBoard.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

// Use the firmware serial logger when available; IDF logs may use another console.
#if __has_include(<Logging.h>)
#include <Logging.h>
#else
#define LOG_INF ESP_LOGI
#define LOG_ERR ESP_LOGE
#endif

#include <algorithm>
#include <cstdlib>
#include <cstring>

extern "C" {
#include <epd_display.h>
#include <epd_highlevel.h>
#include <epdiy.h>
#include <waveforms/my_waveform.h>
// EPDiy's built-in waveform that drives no pixel (epd_internals.h).
extern const EpdWaveform epdiy_NULL;
}
#endif

namespace freeink {

#if FREEINK_DRIVER_EPDIY
namespace {

constexpr const char* TAG = "epdiy_drv";

EpdiyHighlevelState g_hl;
bool g_started = false;
bool g_resyncPending = false;
// The glass still holds whatever was on it before begin() (the sleep cover, or
// the last frame before a restart), and a differential frame never drives the
// pixels that stay white. So the first frame after begin() drives every pixel
// whatever the wake reason; skipInitialResync() does not cancel it.
bool g_firstFrameAllPixels = false;
// True from begin() until a frame succeeds: the glass holds a frame this boot
// did not draw.
bool g_glassFromBeforeBoot = false;
// False after a failed draw: the glass then differs from the front buffer, so
// an unchanged next frame must still be drawn.
bool g_glassMatchesFront = false;
// True while the glass holds a Du frame's snapped black/white approximation
// of grey targets (the short DU table has no intermediate levels). The next
// 16-level request must then converge instead of skipping as "already shown";
// any successful whole-panel pass clears it, and with it the strict
// g_glassMatchesFront mismatch below.
bool g_grayApprox = false;
// A grayscale base staged by displayGrayscaleBase() and not drawn yet, and the
// refresh mode it asked for.
bool g_basePending = false;
RefreshMode g_baseMode = RefreshMode::Fast;

// The TPS65185 rails stay up this long after a frame, so frames in quick
// succession (typing, list scrolling) skip the ~85 ms power-up. EPDiy advises
// against holding VCOM on the glass, so the hold is kept short. CrossPoint's
// keyboard draws its clean-up frame just inside it (FLASH_IDLE_MS).
constexpr uint64_t kPowerHoldUs = 1000 * 1000;
bool g_powered = false;
esp_timer_handle_t g_powerOffTimer = nullptr;
SemaphoreHandle_t g_powerLock = nullptr;

void powerOffLocked() {
  if (g_powerOffTimer) esp_timer_stop(g_powerOffTimer);
  if (g_powered) epd_poweroff();
  g_powered = false;
}

void powerOffTimerFired(void*) {
  // A frame in progress holds the lock and re-arms the timer when it ends.
  if (xSemaphoreTake(g_powerLock, 0) != pdTRUE) return;
  powerOffLocked();
  xSemaphoreGive(g_powerLock);
}

// One 1-bpp byte (MSB = leftmost pixel, set = white) as four 4-bpp bytes.
// EPDiy stores the even pixel in the low nibble.
uint32_t g_expand[256];

void buildExpandTable() {
  for (int b = 0; b < 256; ++b) {
    uint32_t out = 0;
    for (int pair = 0; pair < 4; ++pair) {
      const uint8_t even = (b & (0x80 >> (2 * pair))) ? 0x0F : 0x00;
      const uint8_t odd = (b & (0x40 >> (2 * pair))) ? 0xF0 : 0x00;
      out |= static_cast<uint32_t>(even | odd) << (8 * pair);
    }
    g_expand[b] = out;
  }
}

// Returns how many 8-pixel groups differ from the frame EPDiy last drew. The
// front buffer still holds that frame until it is overwritten here.
uint32_t expandFrame(const uint8_t* fb, bool inverted = false) {
  const PanelGeometry geom = epdiyDriver().geometry();
  auto* front = reinterpret_cast<uint32_t*>(epd_hl_get_framebuffer(&g_hl));
  const uint32_t total = geom.bufferSize;
  uint32_t changed = 0;
  for (uint32_t i = 0; i < total; ++i) {
    const uint32_t next = g_expand[fb[i] ^ (inverted ? 0xFF : 0)];
    changed += front[i] != next;
    front[i] = next;
  }
  return changed;
}

// Overlay grey levels on EPDiy's 0 (black) .. 15 (white) scale, and the two
// 1-bpp selector planes the facade sends (PSRAM, allocated on first use).
// A flatbed scan of a 16-level ramp drawn with MY_WAVEFORM's GC16 put level 3
// at about 22% of the way from black to the paper, 5 at 40%, 7 at 62% and 10 at
// 86%. With 0x5/0xA the light grey nearly matched the paper and text looked
// aliased. 3 and 5 are slightly bold; 4 and 7 would split the range evenly, but
// the difference needs a magnifier.
constexpr uint8_t kGrayDark = 0x3;
constexpr uint8_t kGrayLight = 0x5;
// Pictures (setOverlayFullTone): their two grays are dithered for a third and
// two thirds of the way from black to the paper, which the scan puts at levels
// 4 and 8. Text's 3 and 5 leave a picture dark, with nothing between 40% and
// the paper.
constexpr uint8_t kPictureDark = 0x4;
constexpr uint8_t kPictureLight = 0x8;
bool g_pictureTones = false;
uint8_t* g_lsb = nullptr;
uint8_t* g_msb = nullptr;

uint8_t* planeBuffer(GrayPlane plane) {
  uint8_t*& buf = plane == GrayPlane::Lsb ? g_lsb : g_msb;
  if (!buf) {
    buf = static_cast<uint8_t*>(heap_caps_calloc(epdiyDriver().geometry().bufferSize, 1, MALLOC_CAP_SPIRAM));
    if (!buf) LOG_ERR(TAG, "grey plane allocation failed");
  }
  return buf;
}

// Paint the planes' grey pixels over the B/W base the last display() left in
// the front buffer. The facade's framebuffer holds the last plane by now, not
// the page (see LgfxEpdDriver's overlayCanvasGray), so it is not used.
// Returns false when the planes select no pixel.
bool overlayGray() {
  if (!g_lsb || !g_msb) return false;
  bool any = false;
  uint8_t* front = epd_hl_get_framebuffer(&g_hl);
  const uint32_t total = epdiyDriver().geometry().bufferSize;
  const uint8_t dark = g_pictureTones ? kPictureDark : kGrayDark;
  const uint8_t light = g_pictureTones ? kPictureLight : kGrayLight;
  for (uint32_t i = 0; i < total; ++i) {
    const uint8_t l = g_lsb[i];
    const uint8_t m = g_msb[i];
    if ((l | m) == 0) continue;
    any = true;
    uint8_t* px = front + i * 4;
    for (uint8_t bit = 0; bit < 8; ++bit) {
      const uint8_t mask = 0x80 >> bit;
      if (((l | m) & mask) == 0) continue;
      const uint8_t level = (m & mask) && !(l & mask) ? light : dark;
      uint8_t& pair = px[bit / 2];
      pair = (bit & 1) ? static_cast<uint8_t>((pair & 0x0F) | (level << 4)) : static_cast<uint8_t>((pair & 0xF0) | level);
    }
  }
  return any;
}

// A 16-level image's ink (0 white .. 15 darkest, even steps) to the waveform
// level that shows it, interpolated from the ramp scan above (levels 3/5/7/10
// at 22/40/62/86% of the way from black to the paper).
constexpr uint8_t kInkLevel[16] = {15, 13, 10, 9, 8, 8, 7, 6, 6, 5, 4, 4, 3, 2, 1, 0};

// Changed 8-pixel groups at or below this fraction of the panel take the DU
// small-change pass; larger changes keep the whole-panel passes, where DU
// left ghosts.
constexpr uint32_t kLargeChangeDivisor = 4;

// 16-level images are drawn with the calibration table (setGray16Levels),
// built from these numbers.
bool g_tuned = false;
uint8_t g_tunedPaths[16][3] = {};
// The glass holds ink from an every-pixel pass of the built-in table. It is
// driven deeper than the calibration table's clearing reaches, so the next
// calibrated frame starts from a clear.
bool g_deepInk = false;
// The glass holds a frame of a built-in table (every pixel or changed pixels);
// its ink is deeper than the calibration table's clearing reaches.
bool g_builtinInk = false;

#ifdef MY_WAVEFORM_HAS_TUNED
// The calibration table clears every changed pixel to white before drawing it.
// For a black pixel turning into a gray that is itself drawn black first, that
// shows the old ink twice: gone, back, then gray. Such a pixel only needs the
// gray's pull. Rewrites those transitions in the table just built.
void pullBlackToGray(const my_tuned_level_t (&levels)[16]) {
  const EpdWaveformPhases* table = my_waveform_tuned()->mode_data[0]->range_data[0];
  // Built in PSRAM by my_waveform_tuned_set(); epdiy only hands it out const.
  uint8_t* luts = const_cast<uint8_t*>(table->luts);
  // [phase][to][from / 4], two bits per source level, black (0) in the top two.
  const auto fromBlack = [luts](int phase, int to) -> uint8_t& { return luts[phase * 64 + to * 4]; };
  constexpr uint8_t kWhitePush = 0x80;
  // The clearing stage ends with the last white push of black to white.
  int clearEnd = table->phases;
  while (clearEnd > 0 && (fromBlack(clearEnd - 1, 15) & 0xC0) != kWhitePush) --clearEnd;
  for (int to = 1; to < 15; ++to) {
    const int pull = levels[to].pull;
    if (pull == 0 || pull > clearEnd || levels[to].black < levels[0].black) continue;
    for (int f = 0; f < table->phases; ++f) {
      const bool push = f >= clearEnd - pull && f < clearEnd;
      fromBlack(f, to) = static_cast<uint8_t>((fromBlack(f, to) & 0x3F) | (push ? kWhitePush : 0));
    }
  }
}
#endif

#ifdef MY_WAVEFORM_HAS_TUNED
// The calibration table without its second stage. That one draws the grays
// whose pixels were cleared first, and nearly every screen has a few of those
// along its letters, so it doubled the length of nearly every frame. Here such
// a pixel is pushed straight from the level it has to the new one. That is
// less exact, so an image with larger gray areas over ink keeps the full table
// (g_grayOverInk). All other pixels are driven as by the full table.
//
// The menu table does the same for the grays that start from paper, which the
// calibration table pushes to black and back: a menu then comes and goes in
// about two thirds of that time and without a black step. kFlatGray is exact in
// it, over ink too: it lies under the selected items.
constexpr int kDirectMaxPhases = 24;
struct DirectTable {
  alignas(4) uint8_t luts[kDirectMaxPhases][16][4];
  EpdWaveformPhases phases;
};
DirectTable g_directTable = {};
DirectTable g_menuTable = {};
constexpr int kFlatGray = 12;  // KaftShade::SELECTED
// Pushes from paper to each level, in tenths, on the ramp of kQuickGrayLightPushes.
constexpr int8_t kDirectDepth[16] = {40, 33, 30, 28, 25, 20, 18, 16, 14, 12, 10, 9, 7, 5, 3, 0};
constexpr int kNearPaper = 13;  // levels from here on are drawn on like paper

void buildDirectTable(DirectTable& table, const bool menu) {
  table.phases.phases = 0;
  const EpdWaveformPhases* tuned = my_waveform_tuned()->mode_data[0]->range_data[0];
  const auto shift = [](const int from) { return 6 - 2 * (from % 4); };
  const auto action = [&](const int phase, const int to, const int from) {
    return (tuned->luts[phase * 64 + to * 4 + from / 4] >> shift(from)) & 3;
  };
  const auto length = [&](const int to, const int from) {
    int n = tuned->phases;
    while (n > 0 && action(n - 1, to, from) == 0) --n;
    return n;
  };
  const int clearEnd = length(15, 0);
  memset(table.luts, 0, sizeof(table.luts));
  int phases = 0;
  const auto put = [&](const int phase, const int to, const int from, const int what) {
    table.luts[phase][to][from / 4] |= static_cast<uint8_t>(what << shift(from));
    if (what) phases = std::max(phases, phase + 1);
  };
  for (int to = 0; to < 16; ++to) {
    for (int from = 0; from < 16; ++from) {
      const bool gray = to != 0 && to != 15 && to != from;
      const bool exact = !menu || to == kFlatGray;
      const int source = gray && from >= kNearPaper ? 15 : from;
      const int n = length(to, source);
      if (!gray || (exact && (menu || source == 15)) || (!menu && n <= clearEnd)) {
        if (n > kDirectMaxPhases) return;
        for (int f = 0; f < n; ++f) put(f, to, from, action(f, to, source));
        continue;
      }
      const int depth = kDirectDepth[to] - kDirectDepth[from];
      const int pushes = (std::abs(depth) + 5) / 10;
      for (int f = clearEnd - pushes; f < clearEnd; ++f) put(f, to, from, depth > 0 ? 1 : 2);
    }
  }
  constexpr int kHold = 2;  // as MY_TUNED_HOLD
  if (phases + kHold > kDirectMaxPhases) return;
  table.phases.luts = reinterpret_cast<const uint8_t*>(table.luts);
  table.phases.phases = phases + kHold;
}

template <const DirectTable& table>
const EpdWaveform* directWaveform() {
  static const EpdWaveformPhases* const ranges[] = {&table.phases};
  static const EpdWaveformMode mode = {
      .type = MODE_GC16, .temp_ranges = 1, .range_data = const_cast<const EpdWaveformPhases**>(ranges)};
  static const EpdWaveformMode* const modes[] = {&mode};
  static const EpdWaveformTempInterval interval = {.min = 0, .max = 50};
  static const EpdWaveform waveform = {.num_modes = 1,
                                       .num_temp_ranges = 1,
                                       .mode_data = const_cast<const EpdWaveformMode**>(modes),
                                       .temp_intervals = &interval};
  return &waveform;
}
#endif

// How many 8-pixel groups of the last mapped image are mostly gray over old
// ink: an area, where the edges of letters give one or two pixels.
uint32_t g_grayOverInk = 0;
constexpr uint32_t kGrayAreaDivisor = 200;  // of the panel's groups

bool grayOverInk(const uint32_t next, const uint32_t glass) {
  int pixels = 0;
  for (int shift = 0; shift < 32; shift += 4) {
    const uint32_t to = (next >> shift) & 0x0F;
    const uint32_t from = (glass >> shift) & 0x0F;
    pixels += to != from && to != 0 && to != 15 && from < 13;
  }
  return pixels >= 6;
}

// Map a 16-level image into EPDiy's front buffer (see displayGray16Image),
// counting changed 2-pixel bytes and whether any changed pixel holds a
// non-endpoint level, which a Du pass would snap to black or white.
uint32_t mapGray16Image(const uint8_t* levels, bool& approx, bool inverted = false) {
  uint8_t* front = epd_hl_get_framebuffer(&g_hl);
  const uint32_t total = epdiyDriver().geometry().bufferSize * 4;
  uint32_t changed = 0;
  approx = false;
  g_grayOverInk = 0;
  if (g_tuned) {
    // Level 15 - ink with the nibbles swapped is ~byte with the nibbles
    // swapped, four bytes at a time (upstream's bulk path).
    uint32_t* frontWords = reinterpret_cast<uint32_t*>(front);
    for (uint32_t i = 0; i < total / 4; ++i) {
      uint32_t word;
      memcpy(&word, levels + i * 4, 4);
      if (!inverted) word = ~word;
      const uint32_t next = ((word >> 4) & 0x0F0F0F0Fu) | ((word << 4) & 0xF0F0F0F0u);
      const uint32_t diff = frontWords[i] ^ next;
      if (diff) {
        g_grayOverInk += grayOverInk(next, frontWords[i]);
        for (uint32_t b = 0; b < 4; ++b) {
          if (!((diff >> (b * 8)) & 0xFF)) continue;
          ++changed;  // a changed byte is one pixel pair the DU pass would drive
          const uint8_t n = static_cast<uint8_t>(next >> (b * 8));
          approx = approx || ((n & 0x0F) > 0 && (n & 0x0F) < 15) || ((n >> 4) > 0 && (n >> 4) < 15);
        }
      }
      frontWords[i] = next;
    }
    return changed;
  }
  for (uint32_t i = 0; i < total; ++i) {
    const uint8_t ink = levels[i] ^ (inverted ? 0xFF : 0);
    const uint8_t left = ink >> 4, right = ink & 0x0F;
    const uint8_t next = static_cast<uint8_t>(kInkLevel[left] | (kInkLevel[right] << 4));
    if (front[i] != next) {
      changed++;
      approx = approx || (left > 0 && left < 15) || (right > 0 && right < 15);
    }
    front[i] = next;
  }
  return changed;
}

// The quick typing frame. It records a pixel it turned white as this level, not
// as white: the next calibrated image then clears that pixel once more, against
// a ghost of what was there. No flat gray of a keyboard screen has this level.
constexpr uint8_t kQuickWhite = 13;
constexpr int kQuickPhases = 10;
// The two grays a quick frame can draw: those of a pressed control, white (ink
// 5) or black (ink 10). Night mode swaps them. The calibration table draws them with black
// pushes and some back, which shows the control turning black first. Here a
// pixel is only ever driven toward the gray, by a push or a few. The counts are
// estimated from the measured ramp (kGrayUiLevels in GfxRenderer.cpp), not
// measured.
constexpr uint8_t kQuickGrayLight = 10;
constexpr uint8_t kQuickGrayDark = 5;
constexpr bool isQuickGray(const uint8_t level) { return level == kQuickGrayLight || level == kQuickGrayDark; }
// Pushes toward black (positive) or white (negative), from the level on the
// glass (0 black .. 15 white).
constexpr int8_t kQuickGrayLightPushes[16] = {-3, -2, -2, -2, -2, -1, -1, -1, -1, 0, 0, 0, 1, 1, 1, 1};
constexpr int8_t kQuickGrayDarkPushes[16] = {-2, -1, -1, -1, -1, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2};
bool g_quickBuilt = false;
uint8_t g_quickLuts[kQuickPhases][16][4];
const EpdWaveform* quickWaveform() {
  static const EpdWaveformPhases phases = {
      .phases = kQuickPhases, .luts = reinterpret_cast<const uint8_t*>(g_quickLuts), .phase_times = nullptr};
  static const EpdWaveformPhases* const ranges[] = {&phases};
  static const EpdWaveformMode mode = {
      .type = MODE_DU, .temp_ranges = 1, .range_data = const_cast<const EpdWaveformPhases**>(ranges)};
  static const EpdWaveformMode* const modes[] = {&mode};
  static const EpdWaveformTempInterval interval = {.min = 0, .max = 50};
  static const EpdWaveform waveform = {.num_modes = 1,
                                       .num_temp_ranges = 1,
                                       .mode_data = const_cast<const EpdWaveformMode**>(modes),
                                       .temp_intervals = &interval};
  if (!g_quickBuilt) {
    g_quickBuilt = true;
    memset(g_quickLuts, 0, sizeof(g_quickLuts));
    const auto push = [](int phase, int to, int from, uint8_t action) {
      g_quickLuts[phase][to][from / 4] |= static_cast<uint8_t>(action << (6 - 2 * (from % 4)));
    };
    constexpr uint8_t kBlackPush = 1, kWhitePush = 2;
    // White as in the short DU table (short_du_build in my_waveform.c). Black gets
    // the calibrated table's ten pushes: it is recorded as full black, so no later
    // frame would darken it. Black that stays is not pushed: typing would darken it.
    for (int from = 0; from < 16; ++from) {
      for (int f = 0; f < kQuickPhases && from != 0; ++f) push(f, 0, from, kBlackPush);
      for (int f = 0; f < 8 && from != kQuickWhite; ++f) push(f, kQuickWhite, from, kWhitePush);
    }
    for (int f = 0; f < 2; ++f) push(f, 15, 15, kWhitePush);  // white that stays, as MY_SHORT_DU_WHITE_TOP_UP
    for (const uint8_t to : {kQuickGrayLight, kQuickGrayDark}) {
      for (int from = 0; from < 16; ++from) {
        const int pushes = to == kQuickGrayLight ? kQuickGrayLightPushes[from] : kQuickGrayDarkPushes[from];
        for (int f = 0; f < std::abs(pushes); ++f) push(f, to, from, pushes > 0 ? kBlackPush : kWhitePush);
      }
    }
  }
  return &waveform;
}

// The level a pixel holds after a quick frame, from the one on the glass and
// the one asked for.
uint8_t quickLevel(const uint8_t glass, const uint8_t want) {
  if (want == glass) return glass;
  if (isQuickGray(want)) return want;
  if (want < 8) return 0;
  return glass == 15 || glass == kQuickWhite ? glass : kQuickWhite;
}

// Map a part of a 16-level image into the front buffer as a quick frame shows
// it: rows, and 8-pixel groups of each. Counts the changed 2-pixel bytes. The
// front buffer must hold what the glass shows.
uint32_t mapGray16Quick(const uint8_t* levels, const bool inverted, const uint32_t firstRow, const uint32_t rows,
                        const uint32_t firstGroup, const uint32_t groups) {
  uint32_t* front = reinterpret_cast<uint32_t*>(epd_hl_get_framebuffer(&g_hl));
  const uint32_t rowWords = epdiyDriver().geometry().widthBytes;
  uint32_t changed = 0;
  for (uint32_t at = 0; at < rows * groups; ++at) {
    const uint32_t row = firstRow + at / groups;
    const uint32_t i = row * rowWords + firstGroup + at % groups;
    uint32_t word;
    memcpy(&word, levels + i * 4, 4);
    if (!inverted) word = ~word;  // as in mapGray16Image
    const uint32_t want = ((word >> 4) & 0x0F0F0F0Fu) | ((word << 4) & 0xF0F0F0F0u);
    const uint32_t glass = front[i];
    if (want == glass) continue;
    uint32_t next = 0;
    for (int shift = 0; shift < 32; shift += 4) {
      next |= static_cast<uint32_t>(quickLevel((glass >> shift) & 0x0F, (want >> shift) & 0x0F)) << shift;
    }
    for (uint32_t diff = next ^ glass; diff; diff >>= 8) changed += (diff & 0xFF) != 0;
    front[i] = next;
  }
  return changed;
}

// How a frame reaches the glass.
enum class Draw : uint8_t {
  Gc16Reinforced,  // trimmed transitions with gentle black/white same-color reinforcement
  Gc16All,      // every pixel, unchanged ones included: each is driven through black and back
  Gc16Clean,    // every pixel to white with the full table, then every pixel from white
  Tuned,        // calibration table: changed pixels cleared to white, then driven to their level
  TunedDirect,  // the same without the clearing for grays over ink (buildDirectTable), in about half the time
  TunedMenu,    // as TunedDirect, with the grays from paper pushed straight to their level as well
  TunedClean,   // one black/white clear cycle, then every pixel from white with the calibration table
  TunedCleanFromFront,  // one black/white clear cycle, then every pixel from white, except that a pixel
                        // turning white is cleared from its recorded level
  Du,           // changed pixels driven straight to black/white, unchanged black and white topped up: a few
                // frames, grey lands as its nearest tone
  Quick,        // a typing or press frame (mapGray16Quick): changed pixels straight to black, white or the press gray
};

// Which pass a B/W request wants. `changed` counts 8-pixel groups of `total`;
// false when the glass already shows the frame and nothing needs driving.
// Full and Half drive every pixel (driving only the changed ones left traces
// of earlier frames); a small Fast change takes DU on the changed pixels.
bool planDraw(const RefreshMode mode, const uint32_t changed, const uint32_t total, Draw& how) {
  how = mode == RefreshMode::Fast ? Draw::Gc16Reinforced : Draw::Gc16All;
  if (g_firstFrameAllPixels || g_resyncPending) {
    how = g_firstFrameAllPixels ? Draw::Gc16Clean : Draw::Gc16All;
    g_resyncPending = false;
    g_firstFrameAllPixels = false;
    return true;
  }
  if (mode != RefreshMode::Fast) return true;
  if (changed == 0 && g_glassMatchesFront) return false;  // nothing to drive
  if (changed <= total / kLargeChangeDivisor) {
    // A keypress or a list move changes a sliver of the screen; DU drives
    // those pixels in a few frames instead of sweeping the whole panel.
    how = Draw::Du;
  }
  return true;
}

// Which pass a 16-level image wants. `changed` counts 2-pixel bytes; false
// when the glass already shows the image. A window pass that snapped grey
// (g_grayApprox) does not count as shown: the whole-panel pass redraws it.
// Small changes take no DU here: DU snaps grey to black or white until a later
// whole-panel pass, so light greys go missing in the meantime, and its black is
// deeper than the table's, which leaves visible patches.
bool planGray16(const bool fast, const uint32_t changed, Draw& how, const bool menu = false) {
  // With the calibration table a clean (not fast) image is drawn from a
  // cleared screen, so its levels are the table's own.
  how = g_tuned ? (fast ? Draw::Tuned : Draw::TunedClean) : (fast ? Draw::Gc16Reinforced : Draw::Gc16All);
  if (g_firstFrameAllPixels) {
    how = g_tuned ? Draw::TunedClean : Draw::Gc16Clean;
    g_resyncPending = false;
    g_firstFrameAllPixels = false;
  } else if (g_resyncPending) {
    how = Draw::Gc16All;
    g_resyncPending = false;
  } else if (g_tuned && g_builtinInk) {
    // Builtin-table ink (an every-pixel or changed-pixels frame) sits deeper
    // than the calibration table's clearing reaches: clear it from the
    // recorded level when the glass matches, else from a cleared screen.
    how = g_glassMatchesFront ? Draw::TunedCleanFromFront : Draw::TunedClean;
  } else if (g_tuned && !fast && g_grayApprox) {
    // DU left the previous UI on the glass. Give its ink the calibrated
    // white-going frames when the new screen clears those pixels.
    how = Draw::TunedCleanFromFront;
  } else if (fast && changed == 0 && g_glassMatchesFront && !g_grayApprox) {
    return false;  // already on the glass
  }
#ifdef MY_WAVEFORM_HAS_TUNED
  if (how == Draw::Tuned && menu && g_menuTable.phases.phases > 0) {
    how = Draw::TunedMenu;
  } else if (how == Draw::Tuned && g_directTable.phases.phases > 0 &&
      g_grayOverInk <= epdiyDriver().geometry().bufferSize / kGrayAreaDivisor) {
    how = Draw::TunedDirect;
  }
#endif
  return true;
}

// Deferred refresh (see the member displayStart/displayFinish): wait out a
// pass in flight; queuePass (below) stages the next one for the worker task.
void waitPass();

bool drawFront(Draw how, const bool grayApprox = false) {
  const bool clean = how == Draw::Gc16Clean || how == Draw::TunedClean || how == Draw::TunedCleanFromFront;
  if (g_powerLock) xSemaphoreTake(g_powerLock, portMAX_DELAY);
  const int64_t startUs = esp_timer_get_time();
  if (g_powerOffTimer) esp_timer_stop(g_powerOffTimer);
  // Again where the power-up ahead of the frame (powerUpNow) failed.
  if (g_powered && !metalioplus::panelPowerGood()) powerOffLocked();
  if (!g_powered) {
    epd_poweron();
    g_powered = true;
  }
  const int64_t poweredUs = esp_timer_get_time();
  if (!metalioplus::panelPowerGood()) {
    LOG_ERR(TAG, "panel power failed; frame not drawn");
    powerOffLocked();
    // Nothing was driven: the glass still shows the recorded frame, and the next one starts from that. Only a pass
    // over every pixel stays owed.
    if (how == Draw::Gc16All) g_resyncPending = true;
    if (clean) g_firstFrameAllPixels = true;
    g_glassMatchesFront = false;
    if (g_powerLock) xSemaphoreGive(g_powerLock);
    return false;
  }
  const int temperature = static_cast<int>(epd_ambient_temperature());
  // The trimmed table reinforces same-color endpoints; cleanup keeps the full erase/redraw table.
  const EpdWaveform* fast = my_waveform_fast();
  // The stock DU mode sweeps 20 phases (~420 ms measured); the short DU table
  // drives the same black/white endpoints in 8, which interactive edits need.
  const EpdWaveform* shortDu = my_waveform_short_du();
  const EpdWaveform* waveform = how == Draw::Du && shortDu
                                     ? shortDu
                                     : how == Draw::Gc16Reinforced && fast ? fast : &MY_WAVEFORM;
#ifdef MY_WAVEFORM_HAS_TUNED
  if ((how == Draw::Tuned || how == Draw::TunedClean || how == Draw::TunedCleanFromFront) && my_waveform_tuned())
    waveform = my_waveform_tuned();
  if (how == Draw::TunedDirect) waveform = directWaveform<g_directTable>();
  if (how == Draw::TunedMenu) waveform = directWaveform<g_menuTable>();
#endif
  if (how == Draw::Quick) waveform = quickWaveform();
  epd_hl_waveform(&g_hl, waveform);
  // Drive every pixel to white with the full GC16 table, keeping the frame.
  const auto whitePass = [&]() -> enum EpdDrawError {
    const uint32_t n = static_cast<uint32_t>(epd_width()) * epd_height() / 2;
    uint8_t* frame = static_cast<uint8_t*>(heap_caps_malloc(n, MALLOC_CAP_SPIRAM));
    if (!frame) return EPD_DRAW_FAILED_ALLOC;
    memcpy(frame, g_hl.front_fb, n);
    memset(g_hl.front_fb, 0xFF, n);
    epd_hl_waveform(&g_hl, &MY_WAVEFORM);
    const enum EpdDrawError err = epd_hl_update_screen_from_white(&g_hl, MODE_GC16, temperature);
    epd_hl_waveform(&g_hl, waveform);
    memcpy(g_hl.front_fb, frame, n);
    heap_caps_free(frame);
    return err;
  };
  const auto run = [&]() -> enum EpdDrawError {
    switch (how) {
      case Draw::Tuned:
      case Draw::TunedDirect:
      case Draw::TunedMenu:
        return epd_hl_update_screen_full(&g_hl, MODE_GC16, temperature);
      case Draw::TunedClean: {
        // The frame from before the boot (the sleep cover) showed through a
        // clear cycle alone (Metalio E-Ink4-Plus, 12/2026), so it gets the
        // full table's white pass first, as a boot through the splash does.
        if (g_glassFromBeforeBoot) {
          const enum EpdDrawError whiteErr = whitePass();
          if (whiteErr != EPD_DRAW_SUCCESS) return whiteErr;
        }
        const enum EpdDrawError cleared = epd_clear_once_checked();
        return cleared == EPD_DRAW_SUCCESS ? epd_hl_update_screen_from_white(&g_hl, MODE_GC16, temperature) : cleared;
      }
      case Draw::TunedCleanFromFront: {
        const enum EpdDrawError cleared = epd_clear_once_checked();
        if (cleared != EPD_DRAW_SUCCESS) return cleared;
        // The clear cycle left the glass near white, so a pixel with ink to
        // show is drawn from white; one turning white keeps its recorded level
        // as the start, so old ink gets the table's clearing frames as well.
        const uint8_t* fr = g_hl.front_fb;
        uint8_t* bk = g_hl.back_fb;
        const uint32_t n = static_cast<uint32_t>(epd_width()) * epd_height() / 2;
        for (uint32_t i = 0; i < n; ++i) {
          const uint8_t keepLow = (fr[i] & 0x0F) == 0x0F ? (bk[i] & 0x0F) : 0x0F;
          const uint8_t keepHigh = (fr[i] & 0xF0) == 0xF0 ? (bk[i] & 0xF0) : 0xF0;
          bk[i] = keepHigh | keepLow;
        }
        return epd_hl_update_screen_full(&g_hl, MODE_GC16, temperature);
      }
      case Draw::Quick:
      case Draw::Du:
        // Every pixel, so the short table's same-color top-ups reach the ones
        // that did not change: each scanned frame darkens undriven white a
        // little, most along the panel's edges, and the changed-pixels update
        // left that to build up (measured on the Metalio E-Ink4-Plus, 12/2026).
        return epd_hl_update_screen_full(&g_hl, MODE_DU, temperature);
      case Draw::Gc16Reinforced:
        // Only the trimmed table has gentle diagonals; retain differential fallback on allocation failure.
        return fast ? epd_hl_update_screen_full(&g_hl, MODE_GC16, temperature)
                    : epd_hl_update_screen(&g_hl, MODE_GC16, temperature);
      case Draw::Gc16All:
        return epd_hl_update_screen_full(&g_hl, MODE_GC16, temperature);
      case Draw::Gc16Clean: {
        // Drive every pixel to white with the full GC16 table first, as the
        // boot splash does, then draw the frame from white.
        const enum EpdDrawError whiteErr = whitePass();
        if (whiteErr != EPD_DRAW_SUCCESS) return whiteErr;
        return epd_hl_update_screen_from_white(&g_hl, MODE_GC16, temperature);
      }
    }
    return EPD_DRAW_SUCCESS;
  };
  enum EpdDrawError err = run();
  const int64_t drawnUs = esp_timer_get_time();
  if (err & EPD_DRAW_EMPTY_LINE_QUEUE) {
    // A line-stream fault aborts the waveform partway, leaving pixels half
    // driven. EPDiy only records a frame as drawn when it succeeds, so running
    // it again drives the same pixels from their recorded level to the target.
    LOG_ERR(TAG, "line stream fault; redrawing frame");
    err = run();
    // Still failing: pixels are left half driven. Drive every one on the next frame.
    if (err != EPD_DRAW_SUCCESS) {
      g_resyncPending = true;
      if (clean) g_firstFrameAllPixels = true;
    }
  }
  // No memory for the white pass: nothing was drawn, so the next frame still
  // owes the clean pass.
  if (err == EPD_DRAW_FAILED_ALLOC && clean) g_firstFrameAllPixels = true;
  // The rails drop kPowerHoldUs after the last frame (see kPowerHoldUs).
  if (!g_powerOffTimer || esp_timer_start_once(g_powerOffTimer, kPowerHoldUs) != ESP_OK) powerOffLocked();
  static const char* const kDrawNames[] = {"GC16 reinforced", "GC16 all", "GC16 clean", "tuned", "tuned direct", "tuned menu", "tuned clean",
                                           "tuned clean from front", "DU", "quick"};
  const int64_t endUs = esp_timer_get_time();
  const char* waveName = how == Draw::Du || how == Draw::Quick ? "short" : how == Draw::Gc16Reinforced && fast ? "trimmed" : "full";
  LOG_INF(TAG, "%s frame: %lld ms (power on %lld, waveform %lld) waveform=%s skipped=%d+%d result=0x%x",
          kDrawNames[static_cast<uint8_t>(how)],
          static_cast<long long>((endUs - startUs) / 1000),
          static_cast<long long>((poweredUs - startUs) / 1000), static_cast<long long>((drawnUs - poweredUs) / 1000),
          waveName, epd_last_leading_skip(), epd_last_trailing_skip(),
          static_cast<unsigned>(err));
  g_glassMatchesFront = err == EPD_DRAW_SUCCESS;
  // A Du frame that snapped grey targets to their nearest tone left the
  // glass approximating the front buffer; record that (a later unchanged
  // request then converges instead of skipping) and keep the match false.
  if (err == EPD_DRAW_SUCCESS) g_grayApprox = how == Draw::Du && grayApprox;
  if (g_grayApprox) g_glassMatchesFront = false;
  if (err == EPD_DRAW_SUCCESS) {
    g_glassFromBeforeBoot = false;
  }
  // A quick frame draws on what is there: the clearing that is owed for it stays owed.
  if (err == EPD_DRAW_SUCCESS && how != Draw::Quick) {
    g_deepInk = how == Draw::Gc16All || how == Draw::Gc16Clean;
    g_builtinInk = how == Draw::Gc16All || how == Draw::Gc16Clean || how == Draw::Gc16Reinforced;
  }
  if (err != EPD_DRAW_SUCCESS) LOG_ERR(TAG, "EPDiy update failed: 0x%x", static_cast<unsigned>(err));
  if (g_powerLock) xSemaphoreGive(g_powerLock);
  return err == EPD_DRAW_SUCCESS;
}

// One pass in flight at a time: the displayStart()/displayGray16ImageStart()
// entries stage the frame into EPDiy's front buffer inline and hand the
// waveform to this pinned worker, so the UI loop keeps polling input while the
// panel scans; displayFinish() drains the flight. The facade serializes
// display calls, so this task's queue has a single producer.
// The rails' hold/drop is the driver's power-off timer's job (see kPowerHoldUs).
constexpr int kPassStackSize = 4096;
constexpr int kPassTimeoutMs = 10000;
TaskHandle_t g_passTask = nullptr;
SemaphoreHandle_t g_passDone = nullptr;
bool g_passInFlight = false;
Draw g_queuedDraw = Draw::Gc16All;
bool g_queuedGrayApprox = false;
// What the worker is asked for (task notification bits).
constexpr uint32_t kNotifyPass = 1;
constexpr uint32_t kNotifyPowerUp = 2;

// The rails, ahead of a frame. They drop after the usual hold if none comes.
void powerUpNow() {
  if (!g_powerLock || !g_powerOffTimer) return;
  xSemaphoreTake(g_powerLock, portMAX_DELAY);
  esp_timer_stop(g_powerOffTimer);
  if (!g_powered) {
    epd_poweron();
    g_powered = true;
  }
  if (esp_timer_start_once(g_powerOffTimer, kPowerHoldUs) != ESP_OK) powerOffLocked();
  xSemaphoreGive(g_powerLock);
}

void epdiyPassTask(void*) {
  for (;;) {
    uint32_t asked = 0;
    xTaskNotifyWait(0, UINT32_MAX, &asked, portMAX_DELAY);
    if (asked & kNotifyPass) {
      drawFront(g_queuedDraw, g_queuedGrayApprox);
      xSemaphoreGive(g_passDone);
    } else if (asked & kNotifyPowerUp) {
      powerUpNow();
    }
  }
}

bool ensurePassTask() {
  if (g_passTask) return true;
  g_passDone = xSemaphoreCreateBinary();
  if (!g_passDone) return false;
  // Stack in PSRAM, as EPDiy's epd_prep workers have theirs: internal DMA memory
  // is what Wi-Fi needs to join, and 4 KB less of it made joins time out.
  if (xTaskCreatePinnedToCoreWithCaps(epdiyPassTask, "epdiy_pass", kPassStackSize, nullptr, 2, &g_passTask, 0,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS &&
      xTaskCreatePinnedToCore(epdiyPassTask, "epdiy_pass", kPassStackSize, nullptr, 2, &g_passTask, 0) != pdPASS) {
    vSemaphoreDelete(g_passDone);
    g_passDone = nullptr;
    return false;
  }
  return true;
}

// Only the display caller owns this flag. Consume one completion for each queued pass
// before reusing its waveform or framebuffer, even when the worker finished early.
void waitPass() {
  if (!g_passInFlight) return;
  while (xSemaphoreTake(g_passDone, pdMS_TO_TICKS(kPassTimeoutMs)) != pdTRUE) {
    LOG_ERR(TAG, "waiting for deferred pass");
  }
  g_passInFlight = false;
}

// Hand a planned pass to the worker. False (and nothing drawn) when the task
// could not be created; callers then fall back to the blocking path.
bool queuePass(Draw how, bool grayApprox) {
  if (!ensurePassTask()) return false;
  g_queuedDraw = how;
  g_queuedGrayApprox = grayApprox;
  g_passInFlight = true;
  xTaskNotify(g_passTask, kNotifyPass, eSetBits);
  return true;
}

}  // namespace

PanelGeometry EpdiyDriver::geometry() const {
  const uint16_t w = BoardConfig::ACTIVE.displayWidth;
  const uint16_t h = BoardConfig::ACTIVE.displayHeight;
  const uint16_t wb = w / 8;
  return {w, h, wb, static_cast<uint32_t>(wb) * h};
}

// TPS65185 kick-back measurement: frames with EPDiy's NULL waveform scan the
// gates without driving any pixel while the chip samples the VCOM pin. Readings
// outside the range count as failures (0).
static int measureVcomMv() {
  constexpr int kMinMv = 500;
  constexpr int kMaxMv = 3500;
  constexpr int kMaxFrames = 60;
  int mv = 0;
  epd_hl_waveform(&g_hl, &epdiy_NULL);
  epd_poweron();
  if (metalioplus::panelPowerGood() && metalioplus::vcomKickbackStart()) {
    uint8_t* fb = epd_hl_get_framebuffer(&g_hl);
    const size_t n = static_cast<size_t>(epd_width()) * epd_height() / 2;
    for (int i = 0; i < kMaxFrames && mv == 0; ++i) {
      memset(fb, (i & 1) ? 0xFF : 0x00, n);
      epd_hl_update_screen(&g_hl, MODE_DU, 25);
      mv = metalioplus::vcomKickbackRead();
    }
    metalioplus::vcomKickbackStop();
  }
  epd_poweroff();
  epd_hl_waveform(&g_hl, &MY_WAVEFORM);
  LOG_INF(TAG, "VCOM kick-back read %d mV", mv);
  return mv >= kMinMv && mv <= kMaxMv ? mv : 0;
}

void EpdiyDriver::begin(EpdBus& bus) {
  (void)bus;
  if (g_started) return;
  g_started = true;
  buildExpandTable();
  g_powerLock = xSemaphoreCreateMutex();
  const esp_timer_create_args_t timerArgs = {.callback = powerOffTimerFired, .name = "epd_power_off"};
  if (g_powerLock) esp_timer_create(&timerArgs, &g_powerOffTimer);
  // EPD_LUT_64K selects the S31 pixel-pair lookup; the 1K lookup underruns the
  // LCD stream on this panel (see libs/display/Epdiy/NOTICE.md).
  epd_init(&metalioplus::epdBoard(), &E0470A14_AF, EPD_LUT_64K);
  epd_set_vcom(metalioplus::DEFAULT_VCOM_MV);
  epd_set_rotation(EPD_ROT_LANDSCAPE);
  my_waveform_init();
  g_hl = epd_hl_init(&MY_WAVEFORM);
  // Measured on every boot, before phase skipping is on: the
  // measurement needs every (empty) phase clocked through the panel.
  const int vcomMv = measureVcomMv();
  if (vcomMv > 0) epd_set_vcom(vcomMv);
  LOG_INF(TAG, "VCOM -%d mV%s", vcomMv > 0 ? vcomMv : metalioplus::DEFAULT_VCOM_MV, vcomMv > 0 ? " (measured)" : "");
  // Skip leading phases only when none of the selected transitions drive a pixel.
  epd_set_leading_skip(true);
  // The glass is not cleared here: the first frame starts with a clear cycle
  // (see g_firstFrameAllPixels), since the glass may still show the image
  // from before the boot.
  epd_hl_set_all_white(&g_hl);
  if (!ensurePassTask()) LOG_ERR(TAG, "pass task unavailable; refreshes stay blocking");
  g_firstFrameAllPixels = true;
  g_glassFromBeforeBoot = true;
}

void EpdiyDriver::requestResync(uint8_t settlePasses) {
  // One full GC16 pass already drives every pixel to its target here.
  (void)settlePasses;
  waitPass();
  g_resyncPending = true;
}

void EpdiyDriver::skipInitialResync() {
  waitPass();
  g_resyncPending = false;
}

namespace {
// The front buffer is what the glass has shown since before the boot.
void adoptFrontAsGlass() {
  memcpy(g_hl.back_fb, epd_hl_get_framebuffer(&g_hl), static_cast<size_t>(epdiyDriver().geometry().bufferSize) * 4);
  g_firstFrameAllPixels = false;
  g_resyncPending = false;
  g_glassMatchesFront = true;
  g_grayApprox = false;
  g_deepInk = false;
}
}  // namespace

void EpdiyDriver::setGlassFrame(EpdBus& bus, const uint8_t* bw, bool inverted) {
  (void)bus;
  waitPass();
  if (!g_started || !bw) return;
  expandFrame(bw, inverted);
  adoptFrontAsGlass();
  g_builtinInk = true;
}

void EpdiyDriver::setGlassGray16(EpdBus& bus, const uint8_t* levels, bool inverted) {
  (void)bus;
  waitPass();
  if (!g_started || !levels) return;
  bool approx = false;
  mapGray16Image(levels, approx, inverted);
  adoptFrontAsGlass();
  g_builtinInk = !g_tuned;
}

void EpdiyDriver::deepSleep(EpdBus& bus) {
  (void)bus;
  // Redraw the completed sleep image on every pixel, unless it already was.
  waitPass();
  // A frame of the calibration table stays as it is: its levels mean other
  // tones to the built-in table, and the redraw flashes a screen that was meant
  // to change only a little (an icon added to the last screen).
  if (g_started && g_glassMatchesFront && g_builtinInk && !g_deepInk) drawFront(Draw::Gc16All);
  if (!g_started) return;
  if (g_powerLock) xSemaphoreTake(g_powerLock, portMAX_DELAY);
  powerOffLocked();
  if (g_powerLock) xSemaphoreGive(g_powerLock);
}

void EpdiyDriver::display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) {
  (void)bus;
  (void)prev;
  (void)turnOff;  // the timer drops the rails after the hold window
  waitPass();
  if (!g_started || !fb) return;
  const uint32_t changed = expandFrame(fb);
  g_basePending = false;  // a plain frame replaces any staged grayscale base
  Draw how;
  if (!planDraw(mode, changed, geometry().bufferSize, how)) return;
  drawFront(how);
}

bool EpdiyDriver::supportsAsyncDisplay() const { return g_passTask != nullptr; }

bool EpdiyDriver::displayStart(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) {
  (void)prev;
  // A turnOff caller expects the frame complete when the call returns, so it
  // stays on the blocking path.
  if (turnOff) {
    display(bus, fb, prev, mode, turnOff);
    return false;
  }
  waitPass();
  if (!g_started || !fb) return false;
  const uint32_t changed = expandFrame(fb);
  g_basePending = false;  // a plain frame replaces any staged grayscale base
  Draw how;
  if (!planDraw(mode, changed, geometry().bufferSize, how)) return false;
  if (queuePass(how, /*grayApprox=*/false)) return true;
  drawFront(how);  // no worker: complete inline, as a false return promises
  return false;
}

void EpdiyDriver::displayFinish(EpdBus& bus, const uint8_t* fb) {
  (void)bus;
  (void)fb;  // EPDiy keeps its own front buffer; the host frame is not re-read
  waitPass();
}

void EpdiyDriver::copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) {
  (void)bus;
  uint8_t* dst = planeBuffer(GrayPlane::Lsb);
  if (dst && lsb) memcpy(dst, lsb, geometry().bufferSize);
}

void EpdiyDriver::copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) {
  (void)bus;
  uint8_t* dst = planeBuffer(GrayPlane::Msb);
  if (dst && msb) memcpy(dst, msb, geometry().bufferSize);
}

void EpdiyDriver::writeGrayscalePlaneStrip(EpdBus& bus, GrayPlane plane, const uint8_t* rows, uint16_t yStart,
                                           uint16_t numRows) {
  (void)bus;
  uint8_t* dst = planeBuffer(plane);
  if (!dst || !rows) return;
  const PanelGeometry geom = geometry();
  memcpy(dst + static_cast<uint32_t>(yStart) * geom.widthBytes, rows, static_cast<size_t>(numRows) * geom.widthBytes);
}

void EpdiyDriver::displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut,
                              bool factoryMode) {
  (void)bus;
  (void)fb;
  (void)turnOff;
  (void)lut;
  (void)factoryMode;
  waitPass();
  if (!g_started) return;
  const bool grey = overlayGray();
  if (!grey && !g_basePending) return;
  // One waveform for the staged base and grey pixels, using the base refresh mode.
  Draw how = Draw::Gc16Reinforced;
  if (g_basePending) {
    if (g_baseMode != RefreshMode::Fast || g_resyncPending) how = Draw::Gc16All;
    if (g_firstFrameAllPixels) how = Draw::Gc16Clean;
    g_resyncPending = false;
    g_firstFrameAllPixels = false;
    g_basePending = false;
  }
  drawFront(how);
}

void EpdiyDriver::setOverlayFullTone(bool fullTone) { g_pictureTones = fullTone; }

void EpdiyDriver::displayGrayscaleBase(EpdBus& bus, const uint8_t* fb, RefreshMode fallback, bool turnOff) {
  (void)bus;
  (void)turnOff;
  waitPass();
  if (!g_started || !fb) return;
  expandFrame(fb);
  g_basePending = true;
  g_baseMode = fallback;
  // Until displayGray() draws it, the glass no longer matches the front buffer.
  g_glassMatchesFront = false;
}

bool EpdiyDriver::setGray16Levels(EpdBus& bus, const uint8_t (*paths)[3]) {
  (void)bus;
#ifdef MY_WAVEFORM_HAS_TUNED
  if (!g_started) return false;
  waitPass();  // never rebuild a table a queued pass may read
  if (!paths) {
    g_tuned = false;
    return true;
  }
  // The image's level l is EPDiy level 15 - l.
  my_tuned_level_t levels[16];
  for (int ink = 0; ink < 16; ++ink) levels[15 - ink] = {paths[ink][0], paths[ink][1], paths[ink][2]};
  if (my_waveform_tuned_set(levels) == 0) return false;
  pullBlackToGray(levels);
  buildDirectTable(g_directTable, false);
  buildDirectTable(g_menuTable, true);
  memcpy(g_tunedPaths, paths, sizeof(g_tunedPaths));
  g_tuned = true;
  return true;
#else
  (void)paths;
  return false;
#endif
}

bool EpdiyDriver::getGray16Levels(uint8_t (*paths)[3]) const {
#ifdef MY_WAVEFORM_HAS_TUNED
  if (!g_started || !paths) return false;
  if (!g_tuned) {
    my_tuned_level_t levels[16];
    my_waveform_tuned_defaults(levels);
    for (int ink = 0; ink < 16; ++ink) {
      paths[ink][0] = levels[15 - ink].black;
      paths[ink][1] = levels[15 - ink].pull;
      paths[ink][2] = levels[15 - ink].clear;
    }
    return true;
  }
  memcpy(paths, g_tunedPaths, sizeof(g_tunedPaths));
  return true;
#else
  (void)paths;
  return false;
#endif
}

bool EpdiyDriver::displayGray16Image(EpdBus& bus, const uint8_t* levels, bool turnOff, bool fast, bool inverted) {
  (void)bus;
  (void)turnOff;  // the rails are always dropped after a frame
  waitPass();
  if (!g_started || !levels) return false;
  bool approx = false;
  const uint32_t changed = mapGray16Image(levels, approx, inverted);
  g_basePending = false;  // the image replaces any staged grayscale base
  Draw how;
  if (!planGray16(fast, changed, how)) return true;
  const bool duApprox = how == Draw::Du && approx;
  // The renderer falls back to its B/W frame on false, which would draw over a
  // gray image the glass already shows exactly or as an accepted approximation.
  const bool shown = drawFront(how, duApprox);
  return shown && (g_glassMatchesFront || duApprox);
}

bool EpdiyDriver::displayGray16Menu(EpdBus& bus, const uint8_t* levels, bool inverted) {
  (void)bus;
  waitPass();
  if (!g_started || !levels) return false;
  bool approx = false;
  const uint32_t changed = mapGray16Image(levels, approx, inverted);
  g_basePending = false;  // the image replaces any staged grayscale base
  Draw how;
  if (!planGray16(/*fast=*/true, changed, how, /*menu=*/true)) return true;
  return drawFront(how);
}

bool EpdiyDriver::displayGray16ImageStart(EpdBus& bus, const uint8_t* levels, bool turnOff, bool fast, bool* consumed) {
  (void)bus;
  // The power-off timer drops the rails after every frame (see the blocking
  // variant), so turnOff needs no caller-side sequencing and never blocks
  // deferral.
  (void)turnOff;
  waitPass();
  if (!g_started || !levels) {
    if (consumed) *consumed = false;
    return false;
  }
  bool approx = false;
  const uint32_t changed = mapGray16Image(levels, approx);
  g_basePending = false;  // the image replaces any staged grayscale base
  Draw how;
  if (!planGray16(fast, changed, how)) {
    if (consumed) *consumed = true;  // the glass already shows it
    return false;
  }
  const bool duApprox = how == Draw::Du && approx;
  if (queuePass(how, duApprox)) {
    if (consumed) *consumed = true;
    return true;
  }
  const bool shown = drawFront(how, duApprox);  // no worker: complete inline, as a false return promises
  if (consumed) *consumed = shown && (g_glassMatchesFront || duApprox);
  return false;
}

bool EpdiyDriver::displayGray16Quick(EpdBus& bus, const uint8_t* levels, bool inverted) {
  (void)bus;
  waitPass();
  if (!g_started || !levels) return false;
  // Only over a finished image of the calibration table: everything else owes
  // the glass a pass of its own first.
  if (!g_tuned || !g_glassMatchesFront || g_firstFrameAllPixels || g_resyncPending || g_builtinInk || g_grayApprox ||
      g_basePending) {
    return false;
  }
  const PanelGeometry geom = geometry();
  if (mapGray16Quick(levels, inverted, 0, geom.height, 0, geom.widthBytes) == 0) return true;  // already on the glass
  return drawFront(Draw::Quick);
}

bool EpdiyDriver::displayGray16Press(EpdBus& bus, const uint8_t* levels, bool inverted, uint16_t x, uint16_t y,
                                     uint16_t w, uint16_t h) {
  (void)bus;
  const PanelGeometry geom = geometry();
  if (!g_started || !levels || w == 0 || h == 0 || x % 8 || w % 8 || x + w > geom.width || y + h > geom.height) {
    return false;
  }
  waitPass();
  // As above. Ink of a built-in table is fine here: the clearing it needs stays owed.
  if (!g_tuned || !g_glassMatchesFront || g_firstFrameAllPixels || g_resyncPending || g_grayApprox || g_basePending) {
    return false;
  }
  if (mapGray16Quick(levels, inverted, y, h, x / 8, w / 8) == 0) return true;
  return queuePass(Draw::Quick, /*grayApprox=*/false) || drawFront(Draw::Quick);
}

void EpdiyDriver::powerUpSoon() {
  if (g_started && g_passTask) xTaskNotify(g_passTask, kNotifyPowerUp, eSetBits);
}

PanelDriver& epdiyDriver() {
  static EpdiyDriver instance;
  return instance;
}

#endif  // FREEINK_DRIVER_EPDIY

}  // namespace freeink
