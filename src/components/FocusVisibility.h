#pragma once
#include <BoardConfig.h>

#include <atomic>

#include "CrossPointSettings.h"

// Touch boards hide the list cursor until a navigation button is pressed. The
// input loop writes the state, renders read it.
namespace focusvis {

inline std::atomic<bool>& shownCell() {
  static std::atomic<bool> shown{false};
  return shown;
}

// A navigation button shows the cursor; a touch hides it again.
inline void setShown(const bool shown) { shownCell().store(shown, std::memory_order_relaxed); }

inline bool hidden() {
  return BoardConfig::hasTouch() && !shownCell().load(std::memory_order_relaxed);
}

// What the published shared theme tokens were built with
// (refreshSharedUiThemeTokens()).
inline std::atomic<bool>& tokensHiddenCell() {
  static std::atomic<bool> tokensHidden{false};
  return tokensHidden;
}

}  // namespace focusvis
