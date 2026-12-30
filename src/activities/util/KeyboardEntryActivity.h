#pragma once
#include <FreeInkUIGfxRenderer.h>
#include <GfxRenderer.h>
#include <I18n.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "activities/Activity.h"
#include "components/theme/Theme.h"
#include "util/ButtonNavigator.h"

enum class InputType { Text, Password, Url };

// Text entry on the FreeInkUI keyboard component: the SDK layout tables and
// Theme::drawKeyboard() do the key rendering and hit-rect registration, and this
// activity owns the touches, the text field, cursor
// editing, and the URL snippet layouts.
class KeyboardEntryActivity : public Activity {
 public:
  explicit KeyboardEntryActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                 std::string title = "Enter text", std::string initialText = "",
                                 const size_t maxLength = 0, InputType inputType = InputType::Text)
      : Activity("KeyboardEntry", renderer, mappedInput),
        title(std::move(title)),
        text(std::move(initialText)),
        maxLength(maxLength),
        inputType(inputType) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return !embedded_; }
  // All but a dictation, which ends with the screen.
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;

  // A secondary value at the right of the header, e.g. the quoted name being renamed.
  // (Landscape has no header: the value follows the title in the small line above the field.)
  void setHeaderValue(std::string value) { headerValue = std::move(value); }
  // What can be typed: in the empty line, and more about it above the keys.
  void setPrompt(std::string line, std::string more) {
    placeholder_ = std::move(line);
    prompt_ = std::move(more);
  }

  // A row above the keys, not sideways: a name and its value, which a tap changes on a screen of its own.
  void setRow(std::string name, std::function<std::string()> value, std::function<std::unique_ptr<Activity>()> open) {
    rowName_ = std::move(name);
    rowValue_ = std::move(value);
    rowOpen_ = std::move(open);
  }

  int keyboardHeight() const override { return keysOpen_ ? renderer.getScreenHeight() - keyboardRect().y : 0; }

 protected:
  // For a screen that has a line to type in and the keys around content of its own: WikiActivity, WritingActivity. It
  // draws and handles everything else. The keys can be closed with Done, and a tap on the line opens them.
  KeyboardEntryActivity(std::string name, GfxRenderer& renderer, MappedInputManager& mappedInput,
                        const size_t maxLength)
      : Activity(std::move(name), renderer, mappedInput), maxLength(maxLength), embedded_(true) {}
  // Render task: all but the search line and the keys, on a white frame.
  virtual void drawAround() {}
  // Loop task, before the keys. True: the input was for something outside of them.
  virtual bool handleAround() { return false; }
  virtual void onBackButton() {}
  // Loop task: the keys were opened, closed or turned. The next frame is asked for already.
  virtual void onKeysMoved() {}
  bool keysOpen() const { return keysOpen_; }
  void openKeys(bool open);
  // The keys and the line go upright, and the panel back to its usual quick frames: before another screen opens.
  void leaveKeys();
  // Where the typed text goes, without the space around it. With `lines` it wraps, and has no dotted line under it.
  struct Entry {
    Rect area;
    bool lines = false;
  };
  virtual Entry entry() const;
  // The last key of the keyboard, and what it does.
  virtual const char* doneLabel() const { return tr(STR_DONE); }
  virtual void onDone() { openKeys(false); }
  // The caller holds the render lock for this one.
  void setPlaceholder(std::string value) { placeholder_ = std::move(value); }
  const std::string& typed() const { return text; }
  void setTyped(std::string value);
  // A whole frame, also when a key asks for a quick one before it is drawn. It lets go of the pressed key.
  void requestWholeFrame();
  bool inLandscape() const;
  freeink::ui::Rect keyboardRect() const;

 private:
  const bool embedded_ = false;
  std::atomic<bool> keysOpen_{true};
  std::atomic<bool> wholeFrameOwed_{false};
  std::string placeholder_;
  std::string prompt_;
  std::string rowName_;
  std::function<std::string()> rowValue_;
  std::function<std::unique_ptr<Activity>()> rowOpen_;
  // Empty where there is none.
  Rect rowRect() const;
  // After typing has gone quiet: the frame that lets go of the pressed key.
  void releaseWhenQuiet();
  const char* voiceLine(char* buffer, size_t size) const;

  std::string title;
  std::string headerValue;
  std::string text;
  // Held for a change of `text` (main task) and while a frame is drawn from it
  // (render task), but not while the panel refreshes: a key must not wait for that. Taken after the
  // render lock where both are needed.
  std::mutex textMutex;
  size_t maxLength;
  InputType inputType = InputType::Text;
  bool passwordVisible = false;

  ButtonNavigator buttonNavigator;

  // Keyboard layers. The letter/symbol layers come from the SDK's builtin
  // layouts (with the always-visible number row); the URL layers are
  // app-defined tables in the .cpp.
  freeink::ui::KeyboardLayoutId layoutId = freeink::ui::KeyboardLayoutId::QwertyEn;
  // Asks for a layout variant with the language key. Only the Latin
  // layouts honour it; the Cyrillic, Hebrew and Arabic tables carry the key
  // either way.
  // Resolved once in onEnter(): the set cannot change while a keyboard is on
  // screen, and currentLayout() runs on every loop pass.
  bool showLangKey = false;
  bool shifted = false;
  bool symbols = false;
  bool urlPanel = false;  // URL snippet panel replaces the letter layer

  // Key hit rects registered by the keyboard component during render(); loop()
  // routes touch snapshots against them. The 5-row EN layout registers 41 keys,
  // Cyrillic's wider rows (12/11/11 against 10/9/9) exactly 48, so 56 restores
  // the headroom. Two generations of 16-byte entries: 256 bytes for the eight
  // extra slots, no heap.
  freeink::ui::InteractionBuffer<56> interactions;

  // GPIO selection over the current layout grid (row/col in layout terms;
  // the bottom action row is just the last row).
  int selRow = 0;
  int selCol = 0;

  bool confirmHeld = false;
  bool confirmLongHandled = false;

  bool cursorMode = false;
  bool togglePos = false;
  size_t cursorPos = 0;  // byte offset into text (always on a code point boundary)
  bool upHeld = false;
  bool upLongHandled = false;
  bool downHeld = false;
  bool downLongHandled = false;
  bool rightHeld = false;
  bool rightLongHandled = false;
  size_t savedCursorPos = 0;
  size_t rightStartCursorPos = 0;

  // loop() runs on the main task while render() rebuilds the interaction
  // table on the render task; render() opts `interactions` into the SDK's
  // double-buffered publish cycle (beginPublishCycle()/publish()) so
  // the publishedData() reads in loop() always see a
  // complete, previously-published table, never one mid-rebuild. interactionsReady itself gates only
  // before the very first publish (nothing registered yet). Do not clear it
  // for later renders: the point of retaining the published generation is
  // that loop() can keep typing while the next frame is built.
  // atomic (not volatile) so the flag also orders the first table publication
  // on dual-core targets.
  std::atomic<bool> interactionsReady{false};

  // Tap feedback: loop() stores the accepted tap's key; the next render draws
  // it pressed (exchange clears it). INT16_MIN, not -1: -1 is the shift key.
  static constexpr int16_t NO_FLASH_KEY = INT16_MIN;
  // int32 because Xtensa has no 16-bit compare-and-swap; the value still holds an int16 key.
  std::atomic<int32_t> flashKey{NO_FLASH_KEY};
  // The key still drawn pressed. Render task only; a rendered frame keeps it
  // until the clear frame, so unrelated redraws do not drop it.
  int16_t flashShown = NO_FLASH_KEY;
  // Set by render() after a typing frame is on the panel; loop() turns it into
  // flashClearDue once no key has been pressed for FLASH_IDLE_MS. That frame clears the
  // pressed key and draws the grays the typing frames left out.
  std::atomic<bool> flashPending{false};
  std::atomic<unsigned long> flashShownAt{0};
  std::atomic<bool> flashClearDue{false};

  // Typing frames: only the field and the changed keys are drawn, and the panel shows them quickly
  // (GfxRenderer::displayBufferQuick).
  std::atomic<bool> quickWanted{false};
  void requestQuickUpdate();
  // What the last frame showed besides the text and the pressed key. While it is the same, a typing
  // frame is drawn over it. Render task only.
  struct FrameBase {
    const freeink::ui::KeyboardLayout* layout = nullptr;
    uint32_t inkResets = 0;
    uint32_t visit = 0;
    GfxRenderer::Orientation orientation = GfxRenderer::Orientation::Portrait;
    bool shifted = false;
    bool symbols = false;
    bool clearButton = false;
    bool plain = false;  // no button cursor or voice line
    bool operator==(const FrameBase&) const = default;
  };
  FrameBase shownBase;
  FrameBase currentBase() const;
  void labelKeys(Theme::KeyboardDrawSpec& spec) const;
  // Points `spec` at the microphone and turn keys, in `tools`.
  void addTools(Theme::KeyboardDrawSpec& spec, Theme::KeyboardTool* tools) const;

  // The key under the finger that is on the screen. It acted when the finger landed; held, it repeats.
  struct Landed {
    bool down = false;
    int16_t value = 0;
    int16_t shownAs = 0;        // its value in the layout that is shown after it acted
    freeink::ui::Rect rect{};   // the finger is still on it
    const char* alt = nullptr;  // typed instead when it is held, see heldOutput()
    std::string typed;          // what it put into the text
    size_t cursorAfter = 0;     // where that left the cursor
    unsigned long since = 0;    // when it acted last
    unsigned long wait = TOUCH_HOLD_MS;
  };
  Landed landed;
  // The layout whose keys can be touched now. It lags behind currentLayout() until the next frame, which
  // lost the letter after a capital.
  std::atomic<const freeink::ui::KeyboardLayout*> shownLayout{nullptr};
  // The key at the same place in the current layout, for a touch on the one still shown.
  int16_t keyInCurrentLayout(int16_t value) const;
  // What only a hold of this key can type: letters of the other languages that have no key of their own.
  const char* heldOutput(int16_t value) const;
  void typeOnLanding(int x, int y);
  void holdLanded();
  void takeBackLanded();
  // After a key acted: its angles and the frame.
  void showKey(int16_t value);
  void keyFeedback(bool longPress);

  // The two keys beside the space key: speak instead of type, and turn the screen sideways.
  // Touch only; designed keyboards only.
  static constexpr uint8_t TOOLS_MAX = 2;
  bool hasTools() const;
  bool hasVoice() const;
  // The orientation this keyboard was opened in, put back when it closes.
  GfxRenderer::Orientation entryOrientation = GfxRenderer::Orientation::Portrait;
  // The next frame is the first one after a turn. Under the render lock.
  bool justTurned = false;
  // The next keyboard opens the way the last one was left, until a restart.
  static bool openInLandscape;
  void toggleLandscape();

  // Speaking: the line above the keys says what is going on.
  enum class VoiceView : uint8_t { Off, Starting, Listening, Writing, Message };
  std::atomic<VoiceView> voiceView{VoiceView::Off};
  std::atomic<int> voicePercent{0};
  std::atomic<StrId> voiceMessage{StrId::STR_NONE_OPT};
  unsigned long voiceMessageAt = 0;
  bool voiceBusy() const;
  void toggleVoice();
  // Follows a running dictation. True when the screen needs a repaint.
  bool pollVoice();
  void showVoiceMessage(StrId message);
  // Puts spoken words at the cursor, with spaces around them, cut at a word when the field is full.
  void insertSpoken(const std::string& spoken);

  int delPressCount = 0;
  bool hintVisible = false;
  unsigned long hintShowTime = 0;

  void onComplete(std::string text);
  void onCancel();
  bool cursorPositionFromPoint(int x, int y, size_t& position) const;
  std::string displayTextForCurrentState() const;
  // Advance of s[start, end) measured in place by temporarily null-terminating
  // at `end` — avoids a substr temporary per measurement.
  int measureRange(std::string& s, int start, int end) const;
  bool rangeIsRtl(std::string& s, int start, int end) const;
  // Largest line end in (start, s.length()] whose advance fits maxWidth.
  // Binary search over the monotonic prefix advance; always advances at least
  // one byte so an oversized glyph cannot stall the wrap loop.
  int lineBreakEnd(std::string& s, int start, int maxWidth) const;

  const freeink::ui::KeyboardLayout& currentLayout() const;
  const freeink::ui::KeyboardKey* selectedKey() const;
  int selectedLogicalIndex() const;
  void clampSelection();
  void moveSelectionRow(int delta);
  void moveSelectionCol(int delta);
  bool syncSelectionToValue(int16_t value);
  // Handles one key activation (by stable key id). Returns true when the
  // screen needs a repaint; OK/cancel finish the activity instead.
  bool activateValue(int16_t value);
  bool clearAllOrAltOnSelected();

  // The field has a clear button (Figma "Rename"): shown while there is text, not for passwords.
  bool showsClearButton() const;
  freeink::ui::Rect clearButtonRect() const;
  // The one-line field (Figma "Rename file"): geometry shared by drawing and hit testing.
  struct FieldLayout {
    freeink::ui::Rect box;
    freeink::ui::Rect clear;
    int textLeft = 0;
    int textRight = 0;
    int toggleWidth = 0;
    bool lines = false;
  };
  struct FieldView {
    int start = 0;
    int end = 0;
    int width = 0;
    bool rtl = false;
  };
  FieldLayout fieldLayout() const;
  FieldView fieldView(std::string& s, const FieldLayout& g) const;
  // Text that wraps: its lines, of which those from `first` on fit and have the cursor among them.
  std::vector<FieldView> textLines(std::string& s, const FieldLayout& g, int& first) const;
  int textLineHeight() const;
  void drawTextLines(std::string& displayText, const FieldLayout& g);
  size_t cursorAt(std::string& displayText, const FieldView& v, int left, int x) const;
  bool fieldCursorFromPoint(int x, int y, size_t& position) const;
  void drawField(std::string& displayText);
  // True when the panel draws the English tables of this activity (see currentLayout()).
  bool usesDesignedEnglish() const;
  void insertUtf8(const char* out);
  bool backspaceUtf8();
  void clearText();
  static size_t utf8Prev(const std::string& s, size_t pos);
  static size_t utf8Next(const std::string& s, size_t pos);

  static constexpr uint16_t LONG_PRESS_MS = 500;
  static constexpr uint16_t DEL_LONG_PRESS_MS = 1500;
  static constexpr uint16_t TOUCH_HOLD_MS = 440;   // before a held key repeats
  static constexpr uint16_t TOUCH_REPEAT_MS = 120;  // between the repeats
  // Quiet time after a typing frame before the normal frame that releases the pressed key. That one
  // is slower, so it must not run between taps. Shorter than the second the panel's power stays on
  // (kPowerHoldUs in EpdiyDriver.cpp), so it does not wait for a power-up.
  static constexpr uint16_t FLASH_IDLE_MS = 900;

  // App-specific key id: toggles the URL snippet panel (URL fields only).
  static constexpr int16_t URL_PANEL_KEY = -3;
  static constexpr int16_t VOICE_KEY = -5;
  static constexpr int16_t ROTATE_KEY = -6;
  // E-ink: a new number only every so many percent.
  static constexpr int VOICE_PERCENT_STEP = 10;
  static constexpr uint16_t VOICE_MESSAGE_MS = 5000;
  // A field is not a note: listening ends by itself after this long.
  static constexpr uint32_t VOICE_MAX_MS = 60000;
};
