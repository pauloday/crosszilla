#pragma once
#include <string>
#include <utility>

#include "activities/Activity.h"

class Bitmap;
class HalFile;

class SleepActivity final : public Activity {
 public:
  // Runs its own grayscale passes over a full-screen image.
  bool wantsGrayFrame() const override { return false; }
  explicit SleepActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string title,
                         bool fromTimeout = false)
      : Activity("Sleep", renderer, mappedInput),
        title(std::move(title)),
        orientation(renderer.getOrientation()),
        fromTimeout(fromTimeout) {}
  void onEnter() override;
  mutable bool drewGray16Image = false;

 private:
  void renderDefaultSleepScreen() const;
  void renderCustomSleepScreen() const;
  bool renderCustomSleepBmp(const std::string& path) const;
  void renderCoverSleepScreen() const;
  void renderBitmapSleepScreen(const Bitmap& bitmap, bool preserveBackground = false) const;
  bool renderSleepOverlayFile(HalFile& file, const char* pathForLog) const;
  bool renderTransparentOverlayPng(const std::string& path) const;
  bool renderSleepOverlayPath(const std::string& path) const;
  void renderTransparentCustomSleepScreen() const;
  void renderBlankSleepScreen() const;

  // Of what was on screen. A book turns the renderer back to portrait as it closes.
  std::string title;
  GfxRenderer::Orientation orientation;
  bool fromTimeout = false;
  // Set once onEnter has cleaned the panel to white for an image sleep screen.
  bool cleanedToWhite = false;
  // Cover + Transparent: the cover under the overlay, and the same cover while its gray planes are redrawn.
  mutable const Bitmap* overlayCover = nullptr;
  mutable const Bitmap* overlayGrayCover = nullptr;
};
