#pragma once
#include <Logging.h>

#include <cassert>
#include <memory>
#include <string>
#include <utility>

#include "ActivityManager.h"  // for using the ActivityManager singleton
#include "ActivityResult.h"
#include "GfxRenderer.h"
#include "MappedInputManager.h"
#include "components/NavStrip.h"
#include "components/SideSpans.h"
#include "RenderLock.h"
#include "ScreenState.h"
#include "util/ScreenshotInfo.h"

class Activity {
  friend class ActivityManager;

 protected:
  std::string name;
  GfxRenderer& renderer;
  MappedInputManager& mappedInput;

  ActivityResultHandler resultHandler;
  ActivityResult result;

 private:
  // How the sheet or the screen over this one was opened (see ScreenState.h).
  screenstate::Steps steps_;

 public:
  explicit Activity(std::string name, GfxRenderer& renderer, MappedInputManager& mappedInput)
      : name(std::move(name)), renderer(renderer), mappedInput(mappedInput) {}
  virtual ~Activity() = default;
  virtual void onEnter();
  virtual void onExit();
  // Last chance to queue activity-owned state before sleep events are drained.
  virtual void prepareForSleep() {}
  virtual void loop() {}

  virtual void render(RenderLock&&) {}

  // If immediate is true, the update will be triggered immediately.
  // Otherwise, it will be deferred until the end of the current loop iteration.
  virtual void requestUpdate(bool immediate = false);

  // Request an immediate render and block until it completes.
  virtual void requestUpdateAndWait();

  virtual bool skipLoopDelay() { return false; }
  virtual bool preventAutoSleep() { return false; }
  // Exclusive storage activities suspend global controls and normal activity
  // transitions so no filesystem code races a raw SD-card owner.
  virtual bool requiresExclusiveStorageLoop() const { return false; }
  virtual bool isReaderActivity() const { return false; }
  virtual bool acceptsRemoteInput() const { return false; }
  // Returns true when the activity schedules its own forced refresh.
  virtual bool handleForcedRefresh() { return false; }
  // Every screen's displayBuffer() frames go out as a 16-level image on panels
  // that take one (see GfxRenderer::beginGrayFrame). Book pages and screens
  // that run their own grayscale passes over a full-screen image opt out.
  virtual bool wantsGrayFrame() const { return !isReaderActivity(); }
  // Loop task. True while a page to read is on show with nothing over it: the finger then has its lines at the sides
  // (SideMark.h). `turns` says which swipes turn the page.
  virtual bool showsSideMark(sidemark::Turns& turns) const { return false; }
  virtual bool handleHomeGesture() { return false; }
  // A swipe down from the top edge. True where the screen's own menu has the quick settings.
  virtual bool handleLightPanelGesture() { return false; }
  // How much of the foot of the screen the keys of a keyboard take, for what lies over every screen (TimerAlert).
  virtual int keyboardHeight() const { return 0; }
  // The part of the reader this screen belongs to, for the mark on the icon strip; NOWHERE takes it from the screen
  // under it.
  virtual navstrip::Place place() const { return navstrip::NOWHERE; }
  // What this screen uses Wi-Fi for, for the quick settings; null when it does not.
  virtual const char* wifiUse() const { return nullptr; }
  // A tap on the icon strip above the title row.
  virtual void leaveFor(navstrip::Place place);
  // The name of the book, area or sound on screen, for the title line of a sleeping reader; empty when the screen's own
  // title row, which stays visible under it, already shows it.
  virtual std::string contentTitle() const { return {}; }
  virtual ScreenshotInfo getScreenshotInfo() const { return {}; }

  // --- the state kept while the reader is off (ScreenState.h) ---
  // The render lock is held.
  virtual void saveState(JsonObject state) const {}
  // After onEnter, before the first frame is shown. False: the content is not the one that was open, so this screen is
  // left out. Takes the render lock itself, as the two below.
  virtual bool restoreState(JsonObjectConst state) { return true; }
  // For content that loads over several passes: does one part of the work. True once there is something to open menus on.
  virtual bool settle() { return true; }
  // Opens the menu this screen draws itself, once settle() is done.
  virtual void restoreMenu(JsonObjectConst state) {}
  // Takes a step again. `child` is the screen it led to, empty for a sheet. Nothing may be changed or started by it.
  virtual bool repeat(const screenstate::Step& step, const std::string& child) { return false; }
  // Loop task: called where a sheet or a screen is opened, with what repeat() needs to do the same. A choice adds to the
  // steps, everything else starts them anew.
  void noteStep(screenstate::Step step);
  bool stepNoted() const { return !steps_.empty(); }

  // Start a new activity without destroying the current one
  // Note: requestUpdate() will be invoked automatically once resultHandler finishes
  void startActivityForResult(std::unique_ptr<Activity>&& activity, ActivityResultHandler resultHandler);

  // Set the result to be passed back to the previous activity when this activity finishes
  void setResult(ActivityResult&& result);

  // Finish this activity and return to the previous one on the stack (if any)
  static void finish();

  // Convenience method to facilitate API transition to ActivityManager
  // TODO: remove this in near future
  static void onGoHome();
  static void onSelectBook(const std::string& path);
};
