#pragma once

#include <functional>
#include <string>

#include "MappedInputManager.h"
#include "activities/Activity.h"
#include "components/OptionPopup.h"

class BmpViewerActivity final : public Activity {
 public:
  // Runs its own grayscale passes over a full-screen image.
  bool wantsGrayFrame() const override { return false; }
  BmpViewerActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string filePath);

  void onEnter() override;
  void saveState(JsonObject state) const override { state["path"] = filePath; }
  bool repeat(const screenstate::Step& step, const std::string& child) override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&& lock) override;

 private:
  void askSleepCover();
  void loadSiblingImages();
  void doSetSleepCover();
  bool canSetSleepCover() const;
  bool renderImage();
  bool saveJpegSleepCover();

  std::string filePath;
  std::vector<std::string> siblingImages;
  int currentImageIndex = -1;
  OptionPopup popup_;      // asks before the image becomes the sleep cover
  bool setCover_ = false;  // its answer
};
