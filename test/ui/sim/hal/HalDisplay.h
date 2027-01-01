#pragma once
#include <Arduino.h>
#include <BoardConfig.h>
#include <EInkDisplay.h>

// The panel: keeps the last picture for sim::savePicture(). Refresh modes, ghosting and speed are not shown.
class HalDisplay {
 public:
  enum class GrayscaleMode : uint8_t { Overlay, Absolute, Direct };
  enum class GrayscaleEncoding : uint8_t { Unsupported, OverlayMasks, AbsolutePlanes };
  enum class GrayscaleBase : uint8_t { Separate, Combined };
  struct GrayscaleCapabilities {
    GrayscaleEncoding encoding = GrayscaleEncoding::Unsupported;
    GrayscaleBase base = GrayscaleBase::Separate;
    bool stripUploads = false;
    bool asyncBase = false;
    bool stagingWhileBusy = false;
    constexpr bool supported() const { return encoding != GrayscaleEncoding::Unsupported; }
  };
  enum RefreshMode { FULL_REFRESH, HALF_REFRESH, FAST_REFRESH };

  static constexpr float UI_SCALE = BoardConfig::DEFAULT_DEVICE.uiScale;
  static constexpr uint16_t DISPLAY_WIDTH = EInkDisplay::DISPLAY_WIDTH;
  static constexpr uint16_t DISPLAY_HEIGHT = EInkDisplay::DISPLAY_HEIGHT;
  static constexpr uint16_t DISPLAY_WIDTH_BYTES = DISPLAY_WIDTH / 8;
  static constexpr uint32_t BUFFER_SIZE = DISPLAY_WIDTH_BYTES * DISPLAY_HEIGHT;

  void begin(bool = false) {}
  void deepSleep() {}
  void controllerIdle() {}
  void setReaderRefresh(bool) {}
  void setOverlayFullTone(bool) {}

  void clearScreen(uint8_t color = 0xFF) const;
  void displayBuffer(RefreshMode mode = FAST_REFRESH, bool turnOffScreen = false);
  void displayBufferAsync(RefreshMode mode = FAST_REFRESH) { displayBuffer(mode); }
  void displayWindow(int, int, int, int) { displayBuffer(); }
  void refreshDisplay(RefreshMode mode = FAST_REFRESH, bool = false) { displayBuffer(mode); }
  void waitRefreshComplete() {}
  bool supportsAsyncRefresh() const { return false; }

  void setInverted(bool inverted) { inverted_ = inverted; }
  bool isInverted() const { return inverted_; }

  uint8_t* getFrameBuffer() const;
  uint8_t* lendFrameBufferStorage(uint32_t* sizeOut);
  void returnFrameBufferStorage();
  uint16_t getDisplayWidth() const { return DISPLAY_WIDTH; }
  uint16_t getDisplayHeight() const { return DISPLAY_HEIGHT; }
  uint16_t getDisplayWidthBytes() const { return DISPLAY_WIDTH_BYTES; }
  uint32_t getBufferSize() const { return BUFFER_SIZE; }

  GrayscaleCapabilities grayscaleCapabilities(GrayscaleMode mode = GrayscaleMode::Overlay) const;
  bool supportsStripGrayscale() const { return true; }
  bool supportsAsyncGrayscaleBase() const { return false; }
  bool combinesGrayscaleBase() const { return false; }
  void displayGrayscaleBase(RefreshMode fallback = HALF_REFRESH, bool turnOffScreen = false);
  bool displayGrayscaleBase(GrayscaleMode mode, RefreshMode fallback = HALF_REFRESH, bool turnOffScreen = false);
  void copyGrayscaleLsbBuffers(const uint8_t* lsbBuffer);
  void copyGrayscaleMsbBuffers(const uint8_t* msbBuffer);
  void cleanupGrayscaleBuffers(const uint8_t* bwBuffer);
  void writeGrayscalePlaneStrip(bool lsbPlane, const uint8_t* rows, uint16_t yStart, uint16_t numRows);
  void displayGrayBuffer(bool turnOffScreen = false, const unsigned char* lut = nullptr, bool factoryMode = false);
  void imageGrayLevels(uint8_t levels[4]) const { levels[0] = 0, levels[1] = 85, levels[2] = 170, levels[3] = 255; }
  void setGlassFrame(const uint8_t*) {}

  // 4 bits per pixel, 0 = white .. 15 = darkest, left pixel in the high half.
  void setThreeShades(bool on) { threeShades_ = on; }
  bool threeShades() const { return threeShades_; }
  bool supportsGray16Image() const { return true; }
  bool displayGray16Image(const uint8_t* levels, bool fast = false);
  bool displayGray16ImageAsync(const uint8_t* levels, bool fast) { return displayGray16Image(levels, fast); }
  bool setGray16Levels(const uint8_t (*)[3]) { return false; }
  bool getGray16Levels(uint8_t (*)[3]) const { return false; }

 private:
  bool inverted_ = false;
  bool threeShades_ = false;
};

extern HalDisplay display;
