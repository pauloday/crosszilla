#include "Activity.h"

#include "ActivityManager.h"
#include "components/QuickSettings.h"

void Activity::onEnter() { LOG_DBG("ACT", "Entering activity: %s", name.c_str()); }

void Activity::onExit() { LOG_DBG("ACT", "Exiting activity: %s", name.c_str()); }

void Activity::requestUpdate(bool immediate) { activityManager.requestUpdate(immediate); }

void Activity::requestUpdateAndWait() { activityManager.requestUpdateAndWait(); }

void Activity::onGoHome() { activityManager.goHome(); }

void Activity::onSelectBook(const std::string& path) { activityManager.goToReader(path); }

void Activity::startActivityForResult(std::unique_ptr<Activity>&& activity, ActivityResultHandler resultHandler) {
  this->resultHandler = std::move(resultHandler);
  activityManager.pushActivity(std::move(activity));
}

void Activity::setResult(ActivityResult&& result) { this->result = std::move(result); }

void Activity::leaveFor(const navstrip::Place place) { activityManager.leaveFor(place); }

void Activity::finish() { activityManager.popActivity(); }

void Activity::noteStep(screenstate::Step step) {
  if (step.kind != screenstate::Step::Kind::Choice) steps_.clear();
  steps_.push_back(std::move(step));
}

bool Activity::repeat(const screenstate::Step& step, const std::string& child) {
  if (step.kind != screenstate::Step::Kind::Quick) return false;
  QuickSettings::openScreen(*this, static_cast<QuickSettings::Result>(step.index), renderer, mappedInput);
  return true;
}
