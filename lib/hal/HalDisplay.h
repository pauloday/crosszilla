#pragma once
#include <Arduino.h>
#include <BoardConfig.h>
#include <EInkDisplay.h>

// Gray UI: screens that ask for it are drawn as a 16-level image, with anti-aliased text, icons and corners.

class HalDisplay {
 public:

  using GrayscaleMode = freeink::GrayscaleMode;
  using GrayscaleCapabilities = freeink::GrayscaleCapabilities;
  using GrayscaleBase = freeink::GrayscaleBase;
  using GrayscaleEncoding = freeink::GrayscaleEncoding;

  // When checking stripUploads, pass the grayscale mode used for the planes.
  GrayscaleCapabilities grayscaleCapabilities(GrayscaleMode mode = GrayscaleMode::Overlay) const;
  // True while book pages are presented; panels with a reading waveform use it.
  void setReaderRefresh(bool reading) { einkDisplay.setReaderRefresh(reading); }
  // True asks text-overlay gray passes for every gray level (image pages).
  void setOverlayFullTone(bool fullTone) { einkDisplay.setOverlayFullTone(fullTone); }

  // Constructor with pin configuration
  HalDisplay();

  // Destructor
  ~HalDisplay();

  // Refresh modes
  enum RefreshMode {
    FULL_REFRESH,  // Full refresh with complete waveform
    HALF_REFRESH,  // Half refresh (1720ms) - balanced quality and speed
    FAST_REFRESH   // Fast refresh using custom LUT
  };

  // Pass seamless=true on any path where the panel already shows the
  // content it should after begin() returns (silent reboot's popup,
  // sleep-wake with a restored buffer). Skips the wakeup-gated
  // requestResync(), which would make the first paints full refreshes.
  void begin(bool seamless = false);

  static constexpr float UI_SCALE = BoardConfig::DEFAULT_DEVICE.uiScale;

  // Display dimensions
  static constexpr uint16_t DISPLAY_WIDTH = EInkDisplay::DISPLAY_WIDTH;
  static constexpr uint16_t DISPLAY_HEIGHT = EInkDisplay::DISPLAY_HEIGHT;
  static constexpr uint16_t DISPLAY_WIDTH_BYTES = DISPLAY_WIDTH / 8;
  static constexpr uint32_t BUFFER_SIZE = DISPLAY_WIDTH_BYTES * DISPLAY_HEIGHT;

  // Frame buffer operations
  void clearScreen(uint8_t color = 0xFF) const;

  void displayBuffer(RefreshMode mode = RefreshMode::FAST_REFRESH);
  // Non-blocking refresh (shadow-free): starts the panel waveform and returns
  // while the panel refreshes on its own. The framebuffer must stay untouched
  // until waitRefreshComplete(), and the caller must rebuild the differential
  // baseline before the next differential update (the tiled grayscale cleanup
  // does). Panels without deferral fall back to a blocking refresh.
  void displayBufferAsync(RefreshMode mode = RefreshMode::FAST_REFRESH);
  // Block until a pending deferred refresh completes (no-op when none is).
  void waitRefreshComplete();
  // True when displayBufferAsync() genuinely overlaps (panel driver defers);
  // false where it falls back to a blocking refresh.
  bool supportsAsyncRefresh() const;

  // Output polarity. The framebuffer remains in normal polarity; inversion is
  // applied by the display driver while sending it to the panel.
  void setInverted(bool inverted);
  bool isInverted() const;

  // Power management
  void deepSleep();
  // How light the panel's four image gray levels look (black, dark, light, white; 0-255).
  void imageGrayLevels(uint8_t levels[4]) const { einkDisplay.imageGrayLevels(levels); }
  // Power the panel down between frames, keeping its image; the next paint wakes it.
  void controllerIdle();

  // Access to frame buffer
  uint8_t* getFrameBuffer() const;

  // Lend the framebuffer's ~48 KB STORAGE to a memory-hungry phase (chapter
  // builds) without freeing it: the allocation never moves, so repeated loans
  // cannot fragment the heap (free+realloc measurably did). No display calls
  // between lend and return; the panel keeps its last refreshed image. The
  // buffer comes back white — redraw fully. Returns nullptr if already lent.
  uint8_t* lendFrameBufferStorage(uint32_t* sizeOut);
  void returnFrameBufferStorage();

  // Display the framebuffer as the base frame for a grayscale overlay that
  // follows.
  void displayGrayscaleBase(RefreshMode fallback = HALF_REFRESH);
  bool displayGrayscaleBase(GrayscaleMode mode, RefreshMode fallback = HALF_REFRESH);

  void copyGrayscaleLsbBuffers(const uint8_t* lsbBuffer);
  void copyGrayscaleMsbBuffers(const uint8_t* msbBuffer);
  void cleanupGrayscaleBuffers(const uint8_t* bwBuffer);
  // The glass shows this frame; drivers that track it draw the next frame from it.
  void setGlassFrame(const uint8_t* bwBuffer);
  // The same for a 16-level image, as displayGray16Image() takes it.
  void setGlassGray16(const uint8_t* levels) { einkDisplay.setGlassGray16(levels); }

  void displayGrayBuffer();

  // Tiled grayscale: stream one band of a plane (lsbPlane selects LSB/MSB RAM)
  // straight to the controller. Check grayscaleCapabilities(mode).stripUploads
  // with the same grayscale mode used for the planes.
  void writeGrayscalePlaneStrip(bool lsbPlane, const uint8_t* rows, uint16_t yStart, uint16_t numRows);

  // A frame is on its way: power the panel in the background meanwhile. Never blocks.
  void powerUpSoon() { einkDisplay.powerUpSoon(); }
  // Nothing follows the frame just asked for: the panel's power drops once it is drawn. Never blocks.
  void powerDownSoon() { einkDisplay.powerDownSoon(); }

  // 16-level image: 4 bpp, 0 = white .. 15 = darkest, left pixel in the high
  // nibble, getDisplayWidth() / 2 bytes per panel row. fast drives only the
  // pixels that change.
  bool displayGray16Image(const uint8_t* levels, bool fast) {
    return einkDisplay.displayGray16Image(levels, true, fast);
  }
  // For a menu over a page: a shorter frame, whose grays may be less exact.
  bool displayGray16Menu(const uint8_t* levels) { return einkDisplay.displayGray16Menu(levels); }
  // For typing: changed pixels go straight to black or white in a few frames.
  // False when the panel cannot now; nothing was drawn.
  bool displayGray16Quick(const uint8_t* levels) { return einkDisplay.displayGray16Quick(levels); }
  // For a pressed control: the pixels in one rectangle, or two, without waiting for the panel.
  bool displayGray16Press(const uint8_t* levels, uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t x2 = 0,
                          uint16_t y2 = 0, uint16_t w2 = 0, uint16_t h2 = 0) {
    return einkDisplay.displayGray16Press(levels, x, y, w, h, x2, y2, w2, h2);
  }
  // Black, one light gray and white only, in shorter frames. Inks from 3 to 9 are the gray.
  void setThreeShades(const bool on) {
    threeShades_ = on;
#ifndef SIMULATOR
    einkDisplay.setThreeShades(on);
#endif
  }
  bool threeShades() const { return threeShades_; }
  // False while someone types: both of the above are then a phase shorter, and a normal image settles the pixels.
  void setQuickSettles(bool settles) { einkDisplay.setQuickSettles(settles); }
  bool displayGray16ImageAsync(const uint8_t* levels, bool fast) {
    return einkDisplay.displayGray16ImageAsync(levels, true, fast);
  }
  // Three numbers per level (0 = white .. 15 = darkest) that say how the panel
  // drives it; nullptr returns to the built-in levels. See the SDK's driver
  // for their meaning.
  bool setGray16Levels(const uint8_t (*paths)[3]) { return einkDisplay.setGray16Levels(paths); }
  bool getGray16Levels(uint8_t (*paths)[3]) const { return einkDisplay.getGray16Levels(paths); }

  // Runtime geometry passthrough
  uint16_t getDisplayWidth() const;
  uint16_t getDisplayHeight() const;
  uint16_t getDisplayWidthBytes() const;
  uint32_t getBufferSize() const;

 private:
  bool threeShades_ = false;
  EInkDisplay einkDisplay;
};

extern HalDisplay display;
