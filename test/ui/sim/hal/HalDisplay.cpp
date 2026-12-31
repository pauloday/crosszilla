#include "HalDisplay.h"

#include <GfxRenderer.h>

#include <array>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "Sim.h"

HalDisplay display;

extern GfxRenderer renderer;  // main.cpp

namespace {

constexpr int W = HalDisplay::DISPLAY_WIDTH;
constexpr int H = HalDisplay::DISPLAY_HEIGHT;

std::array<uint8_t, HalDisplay::BUFFER_SIZE> frameBuffer{};
bool frameBufferLent = false;

// What the panel shows, a byte of gray per pixel. The render task writes it, the main one saves it.
std::vector<uint8_t> glass(static_cast<size_t>(W) * H, 255);
std::mutex glassMutex;

using Plane = std::array<uint8_t, HalDisplay::BUFFER_SIZE>;
Plane base, lsb, msb;
bool absolute = false;

bool bit(const Plane& plane, const int x, const int y) { return plane[(y * W + x) / 8] & (0x80 >> (x % 8)); }

template <typename Gray>
void paint(const Gray& grayAt) {
  const std::lock_guard<std::mutex> lock(glassMutex);
  const uint8_t flip = display.isInverted() ? 255 : 0;
  for (int y = 0; y < H; ++y) {
    for (int x = 0; x < W; ++x) glass[static_cast<size_t>(y) * W + x] = grayAt(x, y) ^ flip;
  }
  sim::framePainted();
}

void keepBase(const uint8_t* from) {
  memcpy(base.data(), from, base.size());
  lsb.fill(0);
  msb.fill(0);
}

}  // namespace

bool sim::savePicture(const std::string& path) {
  const auto turn = renderer.getOrientation();
  const bool upright = turn == GfxRenderer::Portrait || turn == GfxRenderer::PortraitInverted;
  const int width = upright ? H : W;
  const int height = upright ? W : H;
  std::vector<uint8_t> out(glass.size());
  {
    const std::lock_guard<std::mutex> lock(glassMutex);
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        int px = x, py = y;
        if (turn == GfxRenderer::Portrait) px = y, py = H - 1 - x;
        if (turn == GfxRenderer::PortraitInverted) px = W - 1 - y, py = x;
        if (turn == GfxRenderer::LandscapeClockwise) px = W - 1 - x, py = H - 1 - y;
        out[static_cast<size_t>(y) * width + x] = glass[static_cast<size_t>(py) * W + px];
      }
    }
  }
  FILE* file = fopen(path.c_str(), "wb");
  if (!file) return false;
  fprintf(file, "P5\n%d %d\n255\n", width, height);
  const bool good = fwrite(out.data(), 1, out.size(), file) == out.size();
  return fclose(file) == 0 && good;
}

void HalDisplay::clearScreen(const uint8_t color) const { frameBuffer.fill(color); }

void HalDisplay::displayBuffer(RefreshMode, bool) {
  keepBase(frameBuffer.data());
  paint([](const int x, const int y) -> uint8_t { return bit(base, x, y) ? 255 : 0; });
}

uint8_t* HalDisplay::getFrameBuffer() const { return frameBufferLent ? nullptr : frameBuffer.data(); }

uint8_t* HalDisplay::lendFrameBufferStorage(uint32_t* sizeOut) {
  if (sizeOut) *sizeOut = frameBufferLent ? 0 : BUFFER_SIZE;
  if (frameBufferLent) return nullptr;
  frameBufferLent = true;
  return frameBuffer.data();
}

void HalDisplay::returnFrameBufferStorage() {
  if (!frameBufferLent) return;
  frameBuffer.fill(0xFF);
  frameBufferLent = false;
}

HalDisplay::GrayscaleCapabilities HalDisplay::grayscaleCapabilities(const GrayscaleMode mode) const {
  if (mode == GrayscaleMode::Overlay) {
    return {GrayscaleEncoding::OverlayMasks, GrayscaleBase::Separate, true, false, false};
  }
  return {GrayscaleEncoding::AbsolutePlanes,
          mode == GrayscaleMode::Direct ? GrayscaleBase::Combined : GrayscaleBase::Separate, true, false, false};
}

void HalDisplay::displayGrayscaleBase(const RefreshMode fallback, bool) {
  absolute = false;
  displayBuffer(fallback);
}

bool HalDisplay::displayGrayscaleBase(const GrayscaleMode mode, const RefreshMode fallback, bool) {
  absolute = mode != GrayscaleMode::Overlay;
  displayBuffer(fallback);
  return true;
}

void HalDisplay::copyGrayscaleLsbBuffers(const uint8_t* from) {
  from ? void(memcpy(lsb.data(), from, lsb.size())) : lsb.fill(0);
}
void HalDisplay::copyGrayscaleMsbBuffers(const uint8_t* from) {
  from ? void(memcpy(msb.data(), from, msb.size())) : msb.fill(0);
}
void HalDisplay::cleanupGrayscaleBuffers(const uint8_t* from) { keepBase(from ? from : frameBuffer.data()); }

void HalDisplay::writeGrayscalePlaneStrip(const bool lsbPlane, const uint8_t* rows, const uint16_t yStart,
                                          const uint16_t numRows) {
  if (!rows || yStart >= H) return;
  const size_t count = std::min<size_t>(numRows, H - yStart) * DISPLAY_WIDTH_BYTES;
  memcpy((lsbPlane ? lsb : msb).data() + size_t(yStart) * DISPLAY_WIDTH_BYTES, rows, count);
}

void HalDisplay::displayGrayBuffer(bool, const unsigned char*, bool) {
  paint([](const int x, const int y) -> uint8_t {
    static constexpr uint8_t LEVELS[] = {0, 96, 200, 255};  // black, dark, light, white
    const bool low = bit(lsb, x, y), high = bit(msb, x, y);
    if (absolute) return LEVELS[(low ? 1 : 0) + (high ? 2 : 0)];
    if (bit(base, x, y)) return LEVELS[3];
    return LEVELS[low ? 1 : high ? 2 : 0];
  });
}

bool HalDisplay::displayGray16Image(const uint8_t* levels, bool) {
  if (!levels) return false;
  paint([levels, this](const int x, const int y) -> uint8_t {
    const uint8_t pair = levels[size_t(y) * (W / 2) + x / 2];
    int ink = x % 2 ? pair & 15 : pair >> 4;
    // As ThreeShades.h maps the inks, with the gray in about the tone it has on the panel.
    if (threeShades_) ink = ink < 3 ? 0 : ink < 10 ? 5 : 15;
    return static_cast<uint8_t>(255 - ink * 17);
  });
  return true;
}
