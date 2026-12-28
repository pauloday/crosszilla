#pragma once

// The reader menu's actions. The menu itself is the sheet in
// EpubReaderActivity; this only names what a row can do.
struct EpubReaderMenuActivity {
  enum class MenuAction {
    NAVIGATION,
    FOOTNOTES,
    NIGHT_MODE,
    FRONTLIGHT,
    BLUETOOTH,
    AUTO_PAGE_TURN,
    ROTATE_SCREEN,
    SAVE_CLIPPING,
    TOGGLE_BOOKMARK,
    SCREENSHOT,
    DISPLAY_QR,
    GO_HOME,
    DELETE_CACHE,
    DICTIONARY,
    XRAY
  };
};
