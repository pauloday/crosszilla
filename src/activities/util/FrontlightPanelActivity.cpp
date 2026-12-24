#include "FrontlightPanelActivity.h"

#include <GfxRenderer.h>
#include <HalFrontlight.h>
#include <Logging.h>

#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "components/UITheme.h"

namespace {
// Per press of a side key; both repeat while held.
constexpr int BRIGHTNESS_STEP = 1;
}  // namespace

FrontlightPanelActivity::FrontlightPanelActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("FrontlightPanel", renderer, mappedInput) {}

void FrontlightPanelActivity::onEnter() {
  Activity::onEnter();
  looped_ = false;
  requestUpdate();
}

bool FrontlightPanelActivity::handleHomeGesture() {
  finish();
  return true;
}

bool FrontlightPanelActivity::repeat(const screenstate::Step& step, const std::string&) {
  if (step.kind != screenstate::Step::Kind::Quick) return false;
  QuickSettings::openScreen(*this, static_cast<QuickSettings::Result>(step.index), renderer, mappedInput,
                            [this] { finish(); });
  return true;
}

void FrontlightPanelActivity::loop() {
  using Result = QuickSettings::Result;
  if (!looped_) {
    looped_ = true;  // this pass still sees the swipe that opened the panel
    return;
  }
  const Result result = quick_.handleInput(mappedInput);
  if (result == Result::Redraw) requestUpdate();
  if (QuickSettings::opensScreen(result)) {
    // Back from there closes the panel too, so the screen below repaints whole.
    QuickSettings::openScreen(*this, result, renderer, mappedInput, [this] { finish(); });
  }
  if (result != Result::None) return;

  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y)) {
    Theme::LibraryHeaderLayout strip;
    {
      RenderLock lock(*this);
      strip = stripHits_;
    }
    navstrip::Place place;
    if (strip.placeAt(x, y, place)) {
      haptic_feedback::touchAction();
      activityManager.goToPlace(place);
    } else if (y >= QuickSettings::bottom(renderer)) {
      finish();
    }
    return;
  }
  if (mappedInput.wasSwipe() == MappedInputManager::SwipeDir::Up ||
      mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
    return;
  }
  if (!Frontlight.present()) return;
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    quick_.toggleLight();
    requestUpdate();
    return;
  }
  const auto step = [this](const int delta) {
    quick_.stepBrightness(delta);
    requestUpdate();
  };
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Left}, [&step] { step(-BRIGHTNESS_STEP); });
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Right}, [&step] { step(BRIGHTNESS_STEP); });
}

void FrontlightPanelActivity::render(RenderLock&&) {
  const int top = UITheme::getMetrics().topPadding;
  if (!belowPixels_) {
    const int from = QuickSettings::bottom(renderer, /*lightsOn=*/false);
    below_ = Rect(0, from, renderer.getScreenWidth(), QuickSettings::bottom(renderer, /*lightsOn=*/true) - from);
    const size_t bytes = renderer.getRegionByteSize(below_.x, below_.y, below_.width, below_.height);
    belowPixels_ = HalMemory::allocatePsram(bytes);
    if (belowPixels_) {
      renderer.copyRegionToBuffer(below_.x, below_.y, below_.width, below_.height, belowPixels_.get(), bytes);
    } else {
      LOG_ERR("LIGHT", "OOM: %u bytes", static_cast<unsigned>(bytes));
    }
  } else {
    renderer.copyBufferToRegion(below_.x, below_.y, below_.width, below_.height, belowPixels_.get(),
                                renderer.getRegionByteSize(below_.x, below_.y, below_.width, below_.height));
  }
  const Rect strip{0, top, renderer.getScreenWidth(), GUI.libraryHeaderHeight(renderer)};
  renderer.fillRect(0, 0, strip.width, top + strip.height, false);
  GUI.drawLibraryHeader(renderer, strip, /*divider=*/false, navstrip::NOWHERE, stripHits_);
  quick_.draw();
  renderer.displayBuffer();
}
