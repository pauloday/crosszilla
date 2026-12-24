#pragma once

// The reader menu's actions. The menu itself is the Kaft sheet in
// EpubReaderActivity; this only names what a row can do.
struct EpubReaderMenuActivity {
  enum class MenuAction {
    SELECT_CHAPTER,
    FOOTNOTES,
    NIGHT_MODE,
    FRONTLIGHT,
    BLUETOOTH,
    GO_TO_PERCENT,
    AUTO_PAGE_TURN,
    ROTATE_SCREEN,
    BOOKMARKS,
    SAVE_CLIPPING,
    VIEW_CLIPPINGS,
    TOGGLE_BOOKMARK,
    SCREENSHOT,
    DISPLAY_QR,
    GO_HOME,
    SYNC,
    DELETE_CACHE,
    DICTIONARY,
    TAP_TARGETS,
    XRAY
  };

  static void toggleBluetooth();
};
