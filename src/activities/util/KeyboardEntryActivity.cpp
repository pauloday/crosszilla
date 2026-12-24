#include "KeyboardEntryActivity.h"

#include <BidiUtils.h>
#include <BoardConfig.h>
#include <HalGPIO.h>
#include <I18n.h>
#include <ObfuscationUtils.h>

#include <algorithm>
#include <cstring>

#include "HapticFeedback.h"
#include "KeyboardLayoutSet.h"
#include "MappedInputManager.h"
#include "UiFontIds.h"
#include "activities/ActivityManager.h"
#include "components/HeaderBackTapTarget.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "components/icons/kaftIcons.h"
#include "fontIds.h"
#if CROSSPOINT_VOICE_NOTES
#include "voice/Dictation.h"
#include "voice/NoteRecorder.h"
#endif

namespace fui = freeink::ui;

namespace {

constexpr fui::ActionId ACTION_KEY = 1;
constexpr int KEYBOARD_MIN_GAP = 6;
constexpr int KEYBOARD_PANEL_PADDING = 4;
constexpr int BUTTON_KEY_HEIGHT = 42;
constexpr int BUTTON_KEYBOARD_HINT_GAP = 4;

int keyboardGap(const ThemeMetrics& metrics) { return std::max(metrics.keyboardKeySpacing, KEYBOARD_MIN_GAP); }

int keyboardKeysHeight(const ThemeMetrics& metrics, const int rows, const bool hasTouch) {
  const int keyHeight = hasTouch ? metrics.keyboardKeyHeight : BUTTON_KEY_HEIGHT;
  return rows * keyHeight + (rows > 1 ? (rows - 1) * keyboardGap(metrics) : 0) + KEYBOARD_PANEL_PADDING * 2;
}

// ---------------------------------------------------------------------------
// URL layers. The SDK builtin layouts have no URL variant (":", "/", ".", the
// snippet panel), so these are app-defined tables over the same public
// KeyboardLayout structs. URLs are ASCII, so the letter rows are EN-arranged
// regardless of UI language.
// ---------------------------------------------------------------------------

constexpr uint8_t URL_KEY_WIDTH = 2;
constexpr uint8_t URL_WIDE_CONTROL_WIDTH = 3;

#define UK(label, output, value) \
  fui::KeyboardKey { label, output, fui::KeyKind::Normal, fui::StateNormal, value, URL_KEY_WIDTH, true, nullptr }
#define UKA(label, output, value, alt) \
  fui::KeyboardKey { label, output, fui::KeyKind::Normal, fui::StateNormal, value, URL_KEY_WIDTH, true, alt }
#define UKW(label, output, value, units) \
  fui::KeyboardKey { label, output, fui::KeyKind::Normal, fui::StateNormal, value, units *URL_KEY_WIDTH, true, nullptr }
#define UKS(label, kind, value, units) \
  fui::KeyboardKey { label, nullptr, kind, fui::StateNormal, value, units *URL_KEY_WIDTH, true, nullptr }
#define UK15(label, kind, value) \
  fui::KeyboardKey { label, nullptr, kind, fui::StateNormal, value, URL_WIDE_CONTROL_WIDTH, true, nullptr }

constexpr int16_t URL_PANEL_VALUE = -3;  // mirrors KeyboardEntryActivity::URL_PANEL_KEY

const fui::KeyboardKey URL_NUM_ROW[] = {UKA("1", "1", '1', "!"), UKA("2", "2", '2', "@"), UKA("3", "3", '3', "#"),
                                        UKA("4", "4", '4', "$"), UKA("5", "5", '5', "%"), UKA("6", "6", '6', "^"),
                                        UKA("7", "7", '7', "&"), UKA("8", "8", '8', "*"), UKA("9", "9", '9', "("),
                                        UKA("0", "0", '0', ")")};

const fui::KeyboardKey URL_ROW1[] = {UK("q", "q", 'q'), UK("w", "w", 'w'), UK("e", "e", 'e'), UK("r", "r", 'r'),
                                     UK("t", "t", 't'), UK("y", "y", 'y'), UK("u", "u", 'u'), UK("i", "i", 'i'),
                                     UK("o", "o", 'o'), UK("p", "p", 'p')};
const fui::KeyboardKey URL_ROW2[] = {UK("a", "a", 'a'), UK("s", "s", 's'), UK("d", "d", 'd'),
                                     UK("f", "f", 'f'), UK("g", "g", 'g'), UK("h", "h", 'h'),
                                     UK("j", "j", 'j'), UK("k", "k", 'k'), UK("l", "l", 'l')};
const fui::KeyboardKey URL_ROW3[] = {UK15(nullptr, fui::KeyKind::Shift, fui::QWERTY_KEY_SHIFT),
                                     UK("z", "z", 'z'),
                                     UK("x", "x", 'x'),
                                     UK("c", "c", 'c'),
                                     UK("v", "v", 'v'),
                                     UK("b", "b", 'b'),
                                     UK("n", "n", 'n'),
                                     UK("m", "m", 'm'),
                                     UK15("Del", fui::KeyKind::Delete, fui::QWERTY_KEY_BACKSPACE)};
// URLs have no spaces, so the URL bottom row spends the space slot on ":",
// "/", "." and the snippet-panel toggle instead (the legacy keyboard did the
// same with its "URL" key).
const fui::KeyboardKey URL_BOTTOM[] = {UKS("?123", fui::KeyKind::Mode, fui::QWERTY_KEY_MODE, 2),
                                       UK(":", ":", ':'),
                                       UK("/", "/", '/'),
                                       UK(".", ".", '.'),
                                       UKW("URL", nullptr, URL_PANEL_VALUE, 3),
                                       UKS("OK", fui::KeyKind::Ok, fui::QWERTY_KEY_ENTER, 2)};

const fui::KeyboardKey URL_SHIFT_ROW1[] = {UK("Q", "Q", 'Q'), UK("W", "W", 'W'), UK("E", "E", 'E'), UK("R", "R", 'R'),
                                           UK("T", "T", 'T'), UK("Y", "Y", 'Y'), UK("U", "U", 'U'), UK("I", "I", 'I'),
                                           UK("O", "O", 'O'), UK("P", "P", 'P')};
const fui::KeyboardKey URL_SHIFT_ROW2[] = {UK("A", "A", 'A'), UK("S", "S", 'S'), UK("D", "D", 'D'),
                                           UK("F", "F", 'F'), UK("G", "G", 'G'), UK("H", "H", 'H'),
                                           UK("J", "J", 'J'), UK("K", "K", 'K'), UK("L", "L", 'L')};
const fui::KeyboardKey URL_SHIFT_ROW3[] = {UK15(nullptr, fui::KeyKind::Shift, fui::QWERTY_KEY_SHIFT),
                                           UK("Z", "Z", 'Z'),
                                           UK("X", "X", 'X'),
                                           UK("C", "C", 'C'),
                                           UK("V", "V", 'V'),
                                           UK("B", "B", 'B'),
                                           UK("N", "N", 'N'),
                                           UK("M", "M", 'M'),
                                           UK15("Del", fui::KeyKind::Delete, fui::QWERTY_KEY_BACKSPACE)};

// Snippet keys: multi-character outputs, stable ids above the localized-key
// range so they never collide with layout key ids.
const fui::KeyboardKey URL_SNIP_ROW1[] = {UK("https://", "https://", 2001), UK("www.", "www.", 2002),
                                          UK(".com", ".com", 2003)};
const fui::KeyboardKey URL_SNIP_ROW2[] = {UK("http://", "http://", 2004), UK("192.168.", "192.168.", 2005),
                                          UK(".org", ".org", 2006)};
const fui::KeyboardKey URL_SNIP_ROW3[] = {UK("/opds", "/opds", 2007), UK(":8080", ":8080", 2008),
                                          UK(".net", ".net", 2009)};
const fui::KeyboardKey URL_SNIP_BOTTOM[] = {UKS("abc", fui::KeyKind::Mode, fui::QWERTY_KEY_MODE, 2),
                                            UKW("URL", nullptr, URL_PANEL_VALUE, 3),
                                            UK15("Del", fui::KeyKind::Delete, fui::QWERTY_KEY_BACKSPACE),
                                            UKS("OK", fui::KeyKind::Ok, fui::QWERTY_KEY_ENTER, 2)};

#undef UK
#undef UKA
#undef UKW
#undef UKS
#undef UK15

const fui::KeyboardRow URL_ROWS[] = {
    {URL_NUM_ROW, 10, 0}, {URL_ROW1, 10, 0}, {URL_ROW2, 9, 1}, {URL_ROW3, 9, 0}, {URL_BOTTOM, 6, 0}};
const fui::KeyboardRow URL_SHIFT_ROWS[] = {
    {URL_NUM_ROW, 10, 0}, {URL_SHIFT_ROW1, 10, 0}, {URL_SHIFT_ROW2, 9, 1}, {URL_SHIFT_ROW3, 9, 0}, {URL_BOTTOM, 6, 0}};
const fui::KeyboardRow URL_SNIP_ROWS[] = {
    {URL_SNIP_ROW1, 3, 0}, {URL_SNIP_ROW2, 3, 0}, {URL_SNIP_ROW3, 3, 0}, {URL_SNIP_BOTTOM, 4, 0}};

const fui::KeyboardLayout URL_LAYOUT{URL_ROWS, 5};
const fui::KeyboardLayout URL_SHIFT_LAYOUT{URL_SHIFT_ROWS, 5};
const fui::KeyboardLayout URL_SNIPPET_LAYOUT{URL_SNIP_ROWS, 4};

// ---------------------------------------------------------------------------
// Kaft English layers, from the Figma keyboard: no number row, on a 20-column
// grid. A row's insetUnits are its empty leading columns, and each key spans
// widthUnits. The bottom row is shared by every layer.
// ---------------------------------------------------------------------------

constexpr int KAFT_COLUMNS = 20;

#define KC(label, value) \
  fui::KeyboardKey { label, label, fui::KeyKind::Normal, fui::StateNormal, value, 2, true, nullptr }
#define KCTL(label, kind, value, units) \
  fui::KeyboardKey { label, nullptr, kind, fui::StateNormal, value, units, true, nullptr }

const fui::KeyboardKey KAFT_LOWER_R1[] = {KC("q", 'q'), KC("w", 'w'), KC("e", 'e'), KC("r", 'r'), KC("t", 't'),
                                          KC("y", 'y'), KC("u", 'u'), KC("i", 'i'), KC("o", 'o'), KC("p", 'p')};
const fui::KeyboardKey KAFT_LOWER_R2[] = {KC("a", 'a'), KC("s", 's'), KC("d", 'd'), KC("f", 'f'), KC("g", 'g'),
                                          KC("h", 'h'), KC("j", 'j'), KC("k", 'k'), KC("l", 'l')};
const fui::KeyboardKey KAFT_LOWER_R3[] = {KCTL(nullptr, fui::KeyKind::Shift, fui::QWERTY_KEY_SHIFT, 3),
                                          KC("z", 'z'),
                                          KC("x", 'x'),
                                          KC("c", 'c'),
                                          KC("v", 'v'),
                                          KC("b", 'b'),
                                          KC("n", 'n'),
                                          KC("m", 'm'),
                                          KCTL(nullptr, fui::KeyKind::Delete, fui::QWERTY_KEY_BACKSPACE, 3)};

const fui::KeyboardKey KAFT_CAPS_R1[] = {KC("Q", 'Q'), KC("W", 'W'), KC("E", 'E'), KC("R", 'R'), KC("T", 'T'),
                                         KC("Y", 'Y'), KC("U", 'U'), KC("I", 'I'), KC("O", 'O'), KC("P", 'P')};
const fui::KeyboardKey KAFT_CAPS_R2[] = {KC("A", 'A'), KC("S", 'S'), KC("D", 'D'), KC("F", 'F'), KC("G", 'G'),
                                         KC("H", 'H'), KC("J", 'J'), KC("K", 'K'), KC("L", 'L')};
const fui::KeyboardKey KAFT_CAPS_R3[] = {KCTL(nullptr, fui::KeyKind::Shift, fui::QWERTY_KEY_SHIFT, 3),
                                         KC("Z", 'Z'),
                                         KC("X", 'X'),
                                         KC("C", 'C'),
                                         KC("V", 'V'),
                                         KC("B", 'B'),
                                         KC("N", 'N'),
                                         KC("M", 'M'),
                                         KCTL(nullptr, fui::KeyKind::Delete, fui::QWERTY_KEY_BACKSPACE, 3)};

const fui::KeyboardKey KAFT_SYM1_R1[] = {KC("1", '1'), KC("2", '2'), KC("3", '3'), KC("4", '4'), KC("5", '5'),
                                         KC("6", '6'), KC("7", '7'), KC("8", '8'), KC("9", '9'), KC("0", '0')};
const fui::KeyboardKey KAFT_SYM1_R2[] = {KC("@", '@'), KC("#", '#'), KC("$", '$'), KC("%", '%'), KC("&", '&'),
                                         KC("*", '*'), KC("-", '-'), KC("+", '+'), KC("=", '=')};
const fui::KeyboardKey KAFT_SYM1_R3[] = {KCTL("#+=", fui::KeyKind::Shift, fui::QWERTY_KEY_SHIFT, 3),
                                         KC(".", '.'),
                                         KC("_", '_'),
                                         KC("/", '/'),
                                         KC(":", ':'),
                                         KC("!", '!'),
                                         KC("?", '?'),
                                         KC("~", '~'),
                                         KCTL(nullptr, fui::KeyKind::Delete, fui::QWERTY_KEY_BACKSPACE, 3)};

const fui::KeyboardKey KAFT_SYM2_R1[] = {KC("1", '1'), KC("2", '2'), KC("3", '3'), KC("4", '4'), KC("5", '5'),
                                         KC("6", '6'), KC("7", '7'), KC("8", '8'), KC("9", '9'), KC("0", '0')};
const fui::KeyboardKey KAFT_SYM2_R2[] = {KC("(", '('), KC(")", ')'), KC("[", '['), KC("]", ']'), KC("{", '{'),
                                         KC("}", '}'), KC("<", '<'), KC(">", '>'), KC("/", '/')};
const fui::KeyboardKey KAFT_SYM2_R3[] = {KCTL("#+=", fui::KeyKind::Shift, fui::QWERTY_KEY_SHIFT, 3),
                                         KC(",", ','),
                                         KC("‘", 0x2018),
                                         KC("“", 0x201C),
                                         KC("`", '`'),
                                         KC("^", '^'),
                                         KC(";", ';'),
                                         KC("|", '|'),
                                         KCTL(nullptr, fui::KeyKind::Delete, fui::QWERTY_KEY_BACKSPACE, 3)};

const fui::KeyboardKey KAFT_BOTTOM[] = {KCTL("123", fui::KeyKind::Mode, fui::QWERTY_KEY_MODE, 4),
                                        KCTL("", fui::KeyKind::Space, fui::QWERTY_KEY_SPACE, 12),
                                        KCTL("Done", fui::KeyKind::Ok, fui::QWERTY_KEY_ENTER, 4)};

#undef KC
#undef KCTL

const fui::KeyboardRow KAFT_LOWER_ROWS[] = {
    {KAFT_LOWER_R1, 10, 0}, {KAFT_LOWER_R2, 9, 1}, {KAFT_LOWER_R3, 9, 0}, {KAFT_BOTTOM, 3, 0}};
const fui::KeyboardRow KAFT_CAPS_ROWS[] = {
    {KAFT_CAPS_R1, 10, 0}, {KAFT_CAPS_R2, 9, 1}, {KAFT_CAPS_R3, 9, 0}, {KAFT_BOTTOM, 3, 0}};
const fui::KeyboardRow KAFT_SYM1_ROWS[] = {
    {KAFT_SYM1_R1, 10, 0}, {KAFT_SYM1_R2, 9, 1}, {KAFT_SYM1_R3, 9, 0}, {KAFT_BOTTOM, 3, 0}};
const fui::KeyboardRow KAFT_SYM2_ROWS[] = {
    {KAFT_SYM2_R1, 10, 0}, {KAFT_SYM2_R2, 9, 1}, {KAFT_SYM2_R3, 9, 0}, {KAFT_BOTTOM, 3, 0}};

const fui::KeyboardLayout KAFT_LOWER_LAYOUT{KAFT_LOWER_ROWS, 4};
const fui::KeyboardLayout KAFT_CAPS_LAYOUT{KAFT_CAPS_ROWS, 4};
const fui::KeyboardLayout KAFT_SYM1_LAYOUT{KAFT_SYM1_ROWS, 4};
const fui::KeyboardLayout KAFT_SYM2_LAYOUT{KAFT_SYM2_ROWS, 4};

// Long-press variants of the Kaft English letters. The capital sets are the
// capitals of the lowercase set; the sharp s has no capital in the UI font.
struct AccentSet {
  int16_t letter;
  const char* lower;
  const char* upper;
};
const AccentSet KAFT_ACCENTS[] = {
    {'a', "àáâäæãåā", "ÀÁÂÄÆÃÅĀ"},
    {'c', "çćč", "ÇĆČ"},
    {'e', "éèêëēęėě", "ÉÈÊËĒĘĖĚ"},
    {'i', "îïíīįì", "ÎÏÍĪĮÌ"},
    {'l', "ł", "Ł"},
    {'n', "ñń", "ÑŃ"},
    {'o', "ôöòóœøōõ", "ÔÖÒÓŒØŌÕ"},
    {'s', "ßśš", "ŚŠ"},
    {'u', "ûüùúū", "ÛÜÙÚŪ"},
    {'y', "ÿý", "ŸÝ"},
    {'z', "žźż", "ŽŹŻ"},
};

// Variant text for a letter key, or nullptr. Capital keys get the capital set.
const char* accentVariants(const int16_t value) {
  const bool capital = value >= 'A' && value <= 'Z';
  const int16_t lower = capital ? static_cast<int16_t>(value + ('a' - 'A')) : value;
  for (const AccentSet& set : KAFT_ACCENTS) {
    if (set.letter == lower) return capital ? set.upper : set.lower;
  }
  return nullptr;
}

// Short codes shown on the Lang key, in keyboard_layouts::ALL order.
const char* const LAYOUT_CODES[] = {"EN", "FR", "DE", "ES", "RU", "UK", "BE", "KK", "HE", "AR"};
static_assert(sizeof(LAYOUT_CODES) / sizeof(LAYOUT_CODES[0]) == keyboard_layouts::COUNT,
              "one short code per keyboard layout");

const char* layoutCode(const fui::KeyboardLayoutId id) {
  for (uint8_t i = 0; i < keyboard_layouts::COUNT; ++i) {
    if (keyboard_layouts::ALL[i].id == id) return LAYOUT_CODES[i];
  }
  return nullptr;
}

}  // namespace

void KeyboardEntryActivity::onEnter() {
  Activity::onEnter();
#if CROSSPOINT_VOICE_NOTES
  if (hasVoice()) voice::recorder::prepare();
#endif
  cursorPos = text.length();
  // URL layers are EN-arranged app tables; everything else opens on the UI
  // language's layout, or on an enabled one if the user switched that off.
  layoutId = inputType == InputType::Url ? fui::KeyboardLayoutId::QwertyEn : keyboard_layouts::startingLayout();
  // The key only earns its slot in the bottom row with somewhere to go.
  const uint16_t enabledLayouts = keyboard_layouts::enabled();
  showLangKey = (enabledLayouts & (enabledLayouts - 1)) != 0;
  shifted = false;
  symbols = false;
  urlPanel = false;
  cursorMode = false;
  togglePos = false;
  passwordVisible = false;
  selRow = 0;
  selCol = 0;
  delPressCount = 0;
  hintVisible = false;
  hintShowTime = 0;
  rightHeld = false;
  rightLongHandled = false;
  savedCursorPos = 0;
  rightStartCursorPos = 0;
  closeAccent();
  landed = {};
  shownLayout = nullptr;
  quickWanted = false;
  {
    RenderLock lock(*this);
    shownBase = {};
    entryOrientation = renderer.getOrientation();
    if (openInLandscape && hasTools() && !inLandscape()) {
      renderer.setOrientation(GfxRenderer::Orientation::LandscapeCounterClockwise);
    }
  }
  voiceView = VoiceView::Off;
  touchRouter.reset();
  touchRouter.holdMs = TOUCH_LONG_PRESS_MS - MappedInputManager::TOUCH_DOWN_SELECT_DELAY_MS;
  touchRouter.overrideHoldMs = TOUCH_DEL_LONG_PRESS_MS - MappedInputManager::TOUCH_DOWN_SELECT_DELAY_MS;
  interactionsReady = false;
  requestUpdate();
}

void KeyboardEntryActivity::onExit() {
#if CROSSPOINT_VOICE_NOTES
  if (voiceBusy()) voice::dictation::cancel();
#endif
  // The caller holds the render lock (ActivityManager::exitActivity).
  renderer.setOrientation(entryOrientation);
  Activity::onExit();
}

void KeyboardEntryActivity::saveState(const JsonObject state) const {
  state["title"] = title;
  // A hidden password goes to the card the way the saved ones do.
  if (inputType == InputType::Password) {
    state["hidden"] = obfuscation::obfuscateToBase64(text);
    state["visible"] = passwordVisible;
  } else {
    state["text"] = text;
  }
  state["at"] = cursorPos;
  state["layout"] = static_cast<int>(layoutId);
  state["shift"] = shifted;
  state["symbols"] = symbols;
  state["urls"] = urlPanel;
  state["cursor"] = cursorMode;
  state["toggle"] = togglePos;
  state["row"] = selRow;
  state["col"] = selCol;
  state["landscape"] = inLandscape();
  if (accentOpen) {
    state["accent"] = accentBase;
    state["variant"] = accentSel;
  }
}

bool KeyboardEntryActivity::restoreState(const JsonObjectConst state) {
  if (title != (state["title"] | "")) return false;
  RenderLock lock(*this);
  bool ok = true;
  text = inputType == InputType::Password ? obfuscation::deobfuscateFromBase64(state["hidden"] | "", &ok)
                                          : std::string(state["text"] | "");
  passwordVisible = state["visible"] | false;
  cursorPos = std::min<size_t>(state["at"] | text.length(), text.length());
  if (const int id = state["layout"] | -1; id >= 0 && (keyboard_layouts::enabled() & (1u << id))) {
    layoutId = static_cast<fui::KeyboardLayoutId>(id);
  }
  shifted = state["shift"] | false;
  symbols = state["symbols"] | false;
  urlPanel = inputType == InputType::Url && (state["urls"] | false);
  cursorMode = state["cursor"] | false;
  togglePos = state["toggle"] | false;
  if (const bool landscape = state["landscape"] | false; hasTools() && landscape != inLandscape()) {
    renderer.setOrientation(landscape ? GfxRenderer::Orientation::LandscapeCounterClockwise
                                      : GfxRenderer::Orientation::Portrait);
    openInLandscape = landscape;
  }
  if (!state["accent"].isNull() && openAccent(state["accent"] | 0)) {
    accentSel = std::clamp(state["variant"] | 0, 0, accentCount - 1);
  }
  selRow = std::max(0, state["row"] | 0);
  selCol = std::max(0, state["col"] | 0);
  clampSelection();
  return true;
}

bool KeyboardEntryActivity::openInLandscape = false;

bool KeyboardEntryActivity::hasTools() const { return GUI.hasKeyboard() && mappedInput.hasTouch(); }

// Not for hidden passwords and addresses: the text comes back as plain English words.
// The Wi-Fi and catalog passwords are typed in the open (InputType::Text) and do have it.
bool KeyboardEntryActivity::hasVoice() const {
#if CROSSPOINT_VOICE_NOTES
  return hasTools() && inputType == InputType::Text && voice::dictation::available();
#else
  return false;
#endif
}

namespace {
bool isLandscape(const GfxRenderer::Orientation o) {
  return o == GfxRenderer::Orientation::LandscapeClockwise || o == GfxRenderer::Orientation::LandscapeCounterClockwise;
}
}  // namespace

bool KeyboardEntryActivity::inLandscape() const { return isLandscape(renderer.getOrientation()); }

int KeyboardEntryActivity::panelRows() const {
  return currentLayout().rowCount + (hasTools() && !inLandscape() ? 1 : 0);
}

void KeyboardEntryActivity::toggleLandscape() {
  // Waits for a frame being drawn, so no frame mixes the two layouts.
  RenderLock lock(*this);
  const bool landscape = !inLandscape();
  if (landscape == isLandscape(entryOrientation)) {
    renderer.setOrientation(entryOrientation);
  } else {
    renderer.setOrientation(landscape ? GfxRenderer::Orientation::LandscapeCounterClockwise
                                      : GfxRenderer::Orientation::Portrait);
  }
  openInLandscape = landscape;
  // Until the turned keyboard is on the panel, a tap would be matched with keys that are not there.
  justTurned = true;
  interactionsReady = false;
  HeaderBackTapTarget::clear();
  touchRouter.reset();
}

bool KeyboardEntryActivity::voiceBusy() const {
  const VoiceView v = voiceView.load();
  return v == VoiceView::Starting || v == VoiceView::Listening || v == VoiceView::Writing;
}

void KeyboardEntryActivity::showVoiceMessage(const StrId message) {
  voiceMessage = message;
  voiceMessageAt = millis();
  voiceView = VoiceView::Message;
}

void KeyboardEntryActivity::insertSpoken(const std::string& spoken) {
  if (spoken.empty()) return;
  if (cursorPos > text.length()) cursorPos = text.length();
  std::string words = spoken;
  if (cursorPos > 0 && text[cursorPos - 1] != ' ') words.insert(0, 1, ' ');
  if (cursorPos < text.length() && text[cursorPos] != ' ') words += ' ';
  if (maxLength != 0) {
    const size_t room = maxLength > text.length() ? maxLength - text.length() : 0;
    if (words.length() > room) {
      const size_t space = words.rfind(' ', room);
      words.resize(space == std::string::npos ? 0 : space);
    }
  }
  insertUtf8(words.c_str());
}

#if CROSSPOINT_VOICE_NOTES
namespace {
StrId voiceProblem(const voice::dictation::Result result) {
  switch (result) {
    case voice::dictation::Result::NoMicrophone:
      return StrId::STR_NOTES_NO_MICROPHONE;
    case voice::dictation::Result::NoSpeechFiles:
      return StrId::STR_NOTES_NO_SPEECH_FILES;
    case voice::dictation::Result::Memory:
      return StrId::STR_DICT_LOW_MEMORY;
    case voice::dictation::Result::Card:
      return StrId::STR_SD_CARD_ERROR;
    default:
      return StrId::STR_NOTES_NO_WORDS;
  }
}
}  // namespace

void KeyboardEntryActivity::toggleVoice() {
  switch (voiceView.load()) {
    case VoiceView::Starting:
    case VoiceView::Listening:
      voice::dictation::stop();
      return;
    case VoiceView::Writing:
      voice::dictation::cancel();
      voiceView = VoiceView::Off;
      return;
    case VoiceView::Off:
    case VoiceView::Message:
      break;
  }
  voice::dictation::Result why;
  if (voice::dictation::start(why)) {
    voicePercent = 0;
    voiceView = VoiceView::Starting;
  } else if (why != voice::dictation::Result::Busy) {
    showVoiceMessage(voiceProblem(why));
  }
}

bool KeyboardEntryActivity::pollVoice() {
  if (voiceView == VoiceView::Message && millis() - voiceMessageAt > VOICE_MESSAGE_MS) {
    voiceView = VoiceView::Off;
    return true;
  }
  if (!voiceBusy()) return false;
  std::string spoken;
  const voice::dictation::Result result = voice::dictation::poll(spoken);
  if (result == voice::dictation::Result::Text) {
    voiceView = VoiceView::Off;
    {
      RenderLock lock(*this);  // render() reads the text, and a long insertion moves it
      insertSpoken(spoken);
    }
    return true;
  }
  if (result != voice::dictation::Result::Busy) {
    showVoiceMessage(voiceProblem(result));
    return true;
  }
  if (voiceView == VoiceView::Listening && voice::dictation::lengthMs() >= VOICE_MAX_MS) voice::dictation::stop();
  VoiceView view = VoiceView::Starting;
  if (voice::dictation::state() == voice::dictation::State::Recording) view = VoiceView::Listening;
  if (voice::dictation::state() == voice::dictation::State::Writing) view = VoiceView::Writing;
  const int percent = voice::dictation::percent() / VOICE_PERCENT_STEP * VOICE_PERCENT_STEP;
  if (view == voiceView && percent == voicePercent) return false;
  voiceView = view;
  voicePercent = percent;
  return true;
}
#else
void KeyboardEntryActivity::toggleVoice() {}
bool KeyboardEntryActivity::pollVoice() { return false; }
#endif

// Kaft English draws the tables above. A user with several layouts enabled
// needs the Lang key, which those tables have no slot for, so that case keeps
// the SDK tables, restyled.
bool KeyboardEntryActivity::usesKaftEnglish() const {
  return GUI.hasKeyboard() && inputType != InputType::Url && layoutId == fui::KeyboardLayoutId::QwertyEn &&
         !showLangKey;
}

int KeyboardEntryActivity::keysHeightFor(const int rows, const bool hasTouch) const {
  if (GUI.hasKeyboard()) return GUI.keyboardPanelHeight(renderer, rows);
  return keyboardKeysHeight(UITheme::getInstance().getMetrics(), rows, hasTouch);
}

bool KeyboardEntryActivity::openAccent(const int16_t value) {
  const char* variants = accentVariants(value);
  if (!variants) return false;
  const std::lock_guard<std::mutex> guard(textMutex);
  accentCount = 0;
  for (const char* p = variants; *p && accentCount < ACCENT_MAX;) {
    const char* start = p;
    ++p;
    while ((static_cast<uint8_t>(*p) & 0xC0) == 0x80) ++p;
    char* text = accentText[accentCount];
    const size_t len = std::min<size_t>(static_cast<size_t>(p - start), sizeof(accentText[0]) - 1);
    memcpy(text, start, len);
    text[len] = '\0';
    accentKeys[accentCount] = fui::KeyboardKey{
        text, text,   fui::KeyKind::Normal, fui::StateNormal, static_cast<int16_t>(ACCENT_VALUE_BASE + accentCount), 2,
        true, nullptr};
    ++accentCount;
  }
  // Centred on the same 20-column grid as the keyboard above it.
  accentRow.keys = accentKeys;
  accentRow.count = accentCount;
  accentRow.insetUnits = static_cast<uint8_t>((KAFT_COLUMNS - 2 * accentCount) / 2);
  accentRow.independentKeyWidth = false;
  accentLayout.rows = &accentRow;
  accentLayout.rowCount = 1;
  accentBase = value;
  accentSel = 0;
  accentSwallowRelease = false;
  accentOpen = true;
  return true;
}

void KeyboardEntryActivity::closeAccent() {
  const std::lock_guard<std::mutex> guard(textMutex);
  accentOpen = false;
  accentSel = 0;
  accentSwallowRelease = false;
}

void KeyboardEntryActivity::insertAccent(const int index) {
  if (index >= 0 && index < accentCount) {
    insertUtf8(accentKeys[index].output);
    if (shifted && !symbols) {
      shifted = false;  // one-shot shift ends after a variant, as after a letter
      clampSelection();
    }
  }
  closeAccent();
}

const fui::KeyboardLayout& KeyboardEntryActivity::currentLayout() const {
  if (usesKaftEnglish()) {
    if (symbols) return shifted ? KAFT_SYM2_LAYOUT : KAFT_SYM1_LAYOUT;
    return shifted ? KAFT_CAPS_LAYOUT : KAFT_LOWER_LAYOUT;
  }
  if (symbols) return fui::builtinKeyboardLayout(layoutId, shifted, true);
  if (inputType == InputType::Url) {
    if (urlPanel) return URL_SNIPPET_LAYOUT;
    return shifted ? URL_SHIFT_LAYOUT : URL_LAYOUT;
  }
  return fui::builtinKeyboardLayout(layoutId, shifted, false, /*numberRow=*/true, showLangKey);
}

const fui::KeyboardKey* KeyboardEntryActivity::selectedKey() const {
  const fui::KeyboardLayout& layout = currentLayout();
  if (selRow < 0 || selRow >= layout.rowCount) return nullptr;
  const fui::KeyboardRow& row = layout.rows[selRow];
  if (selCol < 0 || selCol >= row.count) return nullptr;
  return &row.keys[selCol];
}

int KeyboardEntryActivity::selectedLogicalIndex() const {
  const fui::KeyboardLayout& layout = currentLayout();
  int index = 0;
  for (int r = 0; r < selRow && r < layout.rowCount; r++) {
    index += layout.rows[r].count;
  }
  return index + selCol;
}

void KeyboardEntryActivity::clampSelection() {
  const fui::KeyboardLayout& layout = currentLayout();
  if (layout.rowCount == 0) {
    selRow = 0;
    selCol = 0;
    return;
  }
  if (selRow < 0) selRow = 0;
  if (selRow >= layout.rowCount) selRow = layout.rowCount - 1;
  const int cols = layout.rows[selRow].count;
  if (selCol < 0) selCol = 0;
  if (selCol >= cols) selCol = cols > 0 ? cols - 1 : 0;
}

void KeyboardEntryActivity::moveSelectionRow(const int delta) {
  const fui::KeyboardLayout& layout = currentLayout();
  if (layout.rowCount == 0) return;
  const int oldCols = selRow < layout.rowCount ? layout.rows[selRow].count : 1;
  selRow = (selRow + delta + layout.rowCount) % layout.rowCount;
  const int newCols = layout.rows[selRow].count;
  // Proportional column mapping keeps vertical travel intuitive between rows
  // of different key counts (e.g. a 10-key letter row over a 6-key bottom row).
  if (oldCols > 0 && newCols > 0 && oldCols != newCols) {
    selCol = selCol * newCols / oldCols;
  }
  clampSelection();
}

void KeyboardEntryActivity::moveSelectionCol(const int delta) {
  const fui::KeyboardLayout& layout = currentLayout();
  if (selRow < 0 || selRow >= layout.rowCount) return;
  const int cols = layout.rows[selRow].count;
  if (cols <= 0) return;
  selCol = (selCol + delta + cols) % cols;
}

// Walk the whole grid in reading order: step along the row, and roll into the
// neighbouring row's near edge at either end. Keeps every key reachable from one
// button pair. Traversal is linear, so a far key costs proportionally many
// presses — add auto-repeat here if that becomes the complaint.
void KeyboardEntryActivity::moveSelectionLinear(const int delta) {
  const fui::KeyboardLayout& layout = currentLayout();
  if (layout.rowCount == 0 || selRow < 0 || selRow >= layout.rowCount) return;
  const int cols = layout.rows[selRow].count;
  if (cols <= 0) return;
  const int next = selCol + delta;
  if (next >= 0 && next < cols) {
    selCol = next;
    return;
  }
  selRow = (selRow + delta + layout.rowCount) % layout.rowCount;
  const int newCols = layout.rows[selRow].count;
  selCol = delta > 0 ? 0 : (newCols > 0 ? newCols - 1 : 0);
  clampSelection();
}

bool KeyboardEntryActivity::syncSelectionToValue(const int16_t value) {
  const fui::KeyboardLayout& layout = currentLayout();
  for (int r = 0; r < layout.rowCount; r++) {
    for (int c = 0; c < layout.rows[r].count; c++) {
      if (layout.rows[r].keys[c].value == value) {
        selRow = r;
        selCol = c;
        return true;
      }
    }
  }
  return false;
}

size_t KeyboardEntryActivity::utf8Prev(const std::string& s, size_t pos) {
  if (pos == 0) return 0;
  pos--;
  while (pos > 0 && (static_cast<uint8_t>(s[pos]) & 0xC0) == 0x80) pos--;
  return pos;
}

size_t KeyboardEntryActivity::utf8Next(const std::string& s, size_t pos) {
  if (pos >= s.length()) return s.length();
  pos++;
  while (pos < s.length() && (static_cast<uint8_t>(s[pos]) & 0xC0) == 0x80) pos++;
  return pos;
}

void KeyboardEntryActivity::insertUtf8(const char* out) {
  if (!out || !*out) return;
  const size_t n = strlen(out);
  if (maxLength != 0 && text.length() + n > maxLength) return;
  const std::lock_guard<std::mutex> guard(textMutex);
  if (cursorPos > text.length()) cursorPos = text.length();
  text.insert(cursorPos, out, n);
  cursorPos += n;
}

bool KeyboardEntryActivity::backspaceUtf8() {
  if (text.empty() || cursorPos == 0) return false;
  const std::lock_guard<std::mutex> guard(textMutex);
  const size_t prev = utf8Prev(text, cursorPos);
  text.erase(prev, cursorPos - prev);
  cursorPos = prev;
  return true;
}

void KeyboardEntryActivity::clearText() {
  const std::lock_guard<std::mutex> guard(textMutex);
  text.clear();
  cursorPos = 0;
}

bool KeyboardEntryActivity::activateValue(const int16_t value, const bool longPress) {
  switch (value) {
    case fui::QWERTY_KEY_SHIFT:
      delPressCount = 0;
      hintVisible = false;
      // Letters: case toggle. Symbols: pages between "?123" and "#+=".
      shifted = !shifted;
      clampSelection();
      return true;
    case fui::QWERTY_KEY_MODE:
      delPressCount = 0;
      hintVisible = false;
      if (urlPanel) {
        urlPanel = false;
      } else {
        symbols = !symbols;
        shifted = false;
      }
      clampSelection();
      return true;
    case fui::QWERTY_KEY_LANG: {
      delPressCount = 0;
      hintVisible = false;
      const fui::KeyboardLayoutId nextId = keyboard_layouts::next(layoutId);
      // The non-Latin tables draw the key even with one layout enabled; a
      // full-screen e-ink repaint for an unchanged keyboard costs a second.
      if (nextId == layoutId) return false;
      layoutId = nextId;
      // Shift is per-layer: carrying it across would strand the new layout in
      // upper case. Row widths differ between scripts (Cyrillic runs 12/11/11
      // against Latin's 10/9/9), so the selection has to be re-clamped.
      shifted = false;
      clampSelection();
      return true;
    }
    case URL_PANEL_KEY:
      delPressCount = 0;
      hintVisible = false;
      urlPanel = !urlPanel;
      symbols = false;
      shifted = false;
      clampSelection();
      return true;
    case VOICE_KEY:
      toggleVoice();
      return true;
    case ROTATE_KEY:
      toggleLandscape();
      return true;
    case fui::QWERTY_KEY_ENTER:
      // The spoken words are still to come: Done ends the recording first.
      if (voiceBusy()) {
        if (voiceView != VoiceView::Writing) toggleVoice();
        return true;
      }
      onComplete(text);
      return false;
    case fui::QWERTY_KEY_BACKSPACE:
      if (longPress) {
        clearText();
        return true;
      }
      delPressCount++;
      if (delPressCount >= 2) {
        hintVisible = true;
        hintShowTime = millis();
      }
      backspaceUtf8();
      return true;
    default: {
      delPressCount = 0;
      hintVisible = false;
      // Kaft English letters with variants open the variant row instead.
      if (longPress && usesKaftEnglish() && openAccent(value)) return true;
      const fui::KeyboardLayout& layer = currentLayout();
      // keyboardAltOutputFor covers explicit alts and the letter case-flip.
      const char* out = longPress ? fui::keyboardAltOutputFor(layer, value) : nullptr;
      if (!out) out = fui::keyboardOutputFor(layer, value);
      if (!out) return false;
      insertUtf8(out);
      if (shifted && !symbols) {
        shifted = false;  // shift auto-releases after one character
        clampSelection();
      }
      return true;
    }
  }
}

bool KeyboardEntryActivity::clearAllOrAltOnSelected() {
  const fui::KeyboardKey* key = selectedKey();
  if (!key) return false;
  if (key->value == fui::QWERTY_KEY_BACKSPACE) {
    clearText();
    return true;
  }
  if (usesKaftEnglish() && openAccent(key->value)) return true;
  // Explicit alts and the letter case-flip, same as touch long-press.
  const char* alt = fui::keyboardAltOutputFor(currentLayout(), key->value);
  if (alt) {
    insertUtf8(alt);
    return true;
  }
  return false;
}

std::string KeyboardEntryActivity::displayTextForCurrentState() const {
  std::string displayText = text;
  if (inputType != InputType::Password || passwordVisible) {
    return displayText;
  }

  // Keep byte offsets aligned with text, but never reveal a lone UTF-8 byte.
  const size_t revealEnd = cursorMode ? 0 : std::min(cursorPos, text.length());
  const size_t revealStart = utf8Prev(text, revealEnd);
  for (size_t i = 0; i < displayText.length(); i++) {
    if (i < revealStart || i >= revealEnd) {
      displayText[i] = '*';
    }
  }
  return displayText;
}

namespace {
// Figma "Rename file", in design px.
constexpr int KAFT_FIELD_TOP = 32;   // below the header
constexpr int KAFT_FIELD_SIDE = 32;  // from the screen edge
constexpr int KAFT_FIELD_HEIGHT = 48;
constexpr int KAFT_FIELD_INSET = 14;  // box edge to text
constexpr int KAFT_TEXT_GAP = 8;      // text to clear button or password toggle
constexpr int KAFT_CLEAR_BOX = 40;
constexpr int KAFT_CLEAR_PAD = 4;  // clear button from the box's right and top
constexpr int KAFT_CARET_HEIGHT = 28;
constexpr int KAFT_HINT_BAND = 50;

// Landscape has 342 design px of height and the keys take up to 232, so the header
// makes way for one small title line, and the two extra keys sit beside the field.
constexpr int LANDSCAPE_TITLE_BAND = 28;
constexpr int LANDSCAPE_SIDE = 16;
constexpr int LANDSCAPE_BACK_LEFT = 8;  // the header's back box: 40 px, 8 from the edge
constexpr int LANDSCAPE_BACK_BOX = 40;
constexpr int LANDSCAPE_FIELD_LEFT = 56;
constexpr int LANDSCAPE_TOOL_WIDTH = 56;
constexpr int LANDSCAPE_TOOL_GAP = 8;

// Kaft types in Allo Medium 20 (the key label face: its Bold style); other themes keep UI 12.
int fieldFont() { return GUI.hasKeyboard() ? UI_KEY_FONT_ID : UI_12_FONT_ID; }
EpdFontFamily::Style fieldStyle() { return GUI.hasKeyboard() ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR; }
}  // namespace

int KeyboardEntryActivity::measureRange(std::string& s, const int start, const int end) const {
  if (end <= start) return 0;
  // s[end] is writable even at s.length() (the terminator slot); only '\0' may
  // be written there, which is exactly what the measurement needs.
  const char saved = s[end];
  s[end] = '\0';
  const int width = renderer.getTextAdvanceX(fieldFont(), s.c_str() + start, fieldStyle());
  s[end] = saved;
  return width;
}

bool KeyboardEntryActivity::rangeIsRtl(std::string& s, const int start, const int end) const {
  if (end <= start) return false;
  const char saved = s[end];
  s[end] = '\0';
  const bool isRtl = BidiUtils::detectParagraphLevel(s.c_str() + start, 0, end - start) != 0;
  s[end] = saved;
  return isRtl;
}

int KeyboardEntryActivity::lineBreakEnd(std::string& s, const int start, const int maxWidth) const {
  const int len = static_cast<int>(s.length());
  if (measureRange(s, start, len) <= maxWidth) return len;
  int lo = start + 1;
  int hi = len - 1;
  int best = start + 1;
  while (lo <= hi) {
    const int mid = lo + (hi - lo) / 2;
    if (measureRange(s, start, mid) <= maxWidth) {
      best = mid;
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }

  // The byte-index search can stop inside a character; snap back to a boundary,
  // keeping one whole character so the wrap loop always advances.
  const int firstCharEnd = static_cast<int>(utf8Next(s, static_cast<size_t>(start)));
  while (best > start && (static_cast<uint8_t>(s[best]) & 0xC0) == 0x80) best--;
  // Widths measured mid-character are unreliable, so the search can overshoot.
  while (best > firstCharEnd && measureRange(s, start, best) > maxWidth) {
    best = static_cast<int>(utf8Prev(s, static_cast<size_t>(best)));
  }
  return best < firstCharEnd ? firstCharEnd : best;
}

bool KeyboardEntryActivity::showsClearButton() const {
  return GUI.hasKeyboard() && inputType != InputType::Password && !text.empty();
}

// Figma "Rename file" field: a 48 design px box 32 below the header and 32 in
// from the sides; text 14 in from its edge; the clear button a 40 design px
// square 4 in from the right and top.
KeyboardEntryActivity::KaftField KeyboardEntryActivity::kaftField() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const bool landscape = hasTools() && inLandscape();
  const int left = designToLogical(renderer, landscape ? LANDSCAPE_FIELD_LEFT : KAFT_FIELD_SIDE);
  const int right = landscape ? landscapeToolArea().x - designToLogical(renderer, LANDSCAPE_TOOL_GAP)
                              : content.x + content.width - left;
  const int height = designToLogical(renderer, KAFT_FIELD_HEIGHT);
  const int inset = designToLogical(renderer, KAFT_FIELD_INSET);
  const int clear = designToLogical(renderer, KAFT_CLEAR_BOX);
  const int pad = designToLogical(renderer, KAFT_CLEAR_PAD);
  const int top = landscape ? content.y + designToLogical(renderer, LANDSCAPE_TITLE_BAND)
                            : metrics.topPadding + metrics.headerHeight + designToLogical(renderer, KAFT_FIELD_TOP);
  KaftField g;
  g.box = fui::Rect{static_cast<int16_t>(content.x + left), static_cast<int16_t>(top),
                    static_cast<int16_t>(right - content.x - left), static_cast<int16_t>(height)};
  g.clear = fui::Rect{static_cast<int16_t>(g.box.x + g.box.width - pad - clear), static_cast<int16_t>(g.box.y + pad),
                      static_cast<int16_t>(clear), static_cast<int16_t>(clear)};
  g.textLeft = g.box.x + inset;
  const int gap = designToLogical(renderer, KAFT_TEXT_GAP);
  if (inputType == InputType::Password) {
    const int toggle = std::max(renderer.getTextWidth(fieldFont(), "[abc]", fieldStyle()),
                                renderer.getTextWidth(fieldFont(), "[***]", fieldStyle()));
    g.toggleWidth = toggle;
    g.textRight = g.box.x + g.box.width - inset - toggle - gap;
  } else if (showsClearButton()) {
    g.textRight = g.clear.x - gap;
  } else {
    g.textRight = g.box.x + g.box.width - inset;
  }
  return g;
}

fui::Rect KeyboardEntryActivity::landscapeToolArea() const {
  const Rect content = UITheme::getContentArea(renderer);
  const int count = hasVoice() ? 2 : 1;
  const int width = count * designToLogical(renderer, LANDSCAPE_TOOL_WIDTH) +
                    (count - 1) * designToLogical(renderer, LANDSCAPE_TOOL_GAP);
  return fui::Rect{static_cast<int16_t>(content.x + content.width - designToLogical(renderer, LANDSCAPE_SIDE) - width),
                   static_cast<int16_t>(content.y + designToLogical(renderer, LANDSCAPE_TITLE_BAND)),
                   static_cast<int16_t>(width), static_cast<int16_t>(designToLogical(renderer, KAFT_FIELD_HEIGHT))};
}

fui::Rect KeyboardEntryActivity::clearButtonRect() const { return kaftField().clear; }

// The slice of the text the one-line field shows: from the start while the
// caret fits, else scrolled so the caret sits at the right end.
KeyboardEntryActivity::KaftView KeyboardEntryActivity::kaftView(std::string& s, const KaftField& g) const {
  const int maxWidth = g.textRight - g.textLeft;
  const int cursor = static_cast<int>(std::min(cursorPos, s.length()));
  // Halving, not stepping: spoken text can be hundreds of characters.
  int start = 0;
  if (measureRange(s, 0, cursor) > maxWidth) {
    int end = cursor;
    while (start < end) {
      int mid = start + (end - start) / 2;
      while (mid > start && (static_cast<uint8_t>(s[mid]) & 0xC0) == 0x80) mid--;
      if (measureRange(s, mid, cursor) > maxWidth) {
        start = static_cast<int>(utf8Next(s, static_cast<size_t>(mid)));
      } else {
        end = mid;
      }
    }
  }
  KaftView v;
  v.start = start;
  v.end = lineBreakEnd(s, start, maxWidth);
  v.width = measureRange(s, v.start, v.end);
  v.rtl = rangeIsRtl(s, v.start, v.end);
  return v;
}

bool KeyboardEntryActivity::kaftCursorFromPoint(const int x, const int y, size_t& position) const {
  const KaftField g = kaftField();
  if (y < g.box.y || y >= g.box.y + g.box.height || x < g.box.x || x >= g.box.x + g.box.width) return false;
  std::string displayText = displayTextForCurrentState();
  const KaftView v = kaftView(displayText, g);
  if (x <= g.textLeft) {
    position = static_cast<size_t>(v.rtl ? v.end : v.start);
    return true;
  }
  if (x >= g.textLeft + v.width) {
    position = static_cast<size_t>(v.rtl ? v.start : v.end);
    return true;
  }
  int previousWidth = 0;
  for (int i = v.start; i < v.end;) {
    const int next = static_cast<int>(utf8Next(displayText, static_cast<size_t>(i)));
    const int nextWidth = measureRange(displayText, v.start, next);
    const int halfAdvance = (nextWidth - previousWidth) / 2;
    const int midpoint =
        v.rtl ? g.textLeft + v.width - previousWidth - halfAdvance : g.textLeft + previousWidth + halfAdvance;
    if ((v.rtl && x >= midpoint) || (!v.rtl && x < midpoint)) {
      position = static_cast<size_t>(i);
      return true;
    }
    previousWidth = nextWidth;
    i = next;
  }
  position = static_cast<size_t>(v.end);
  return true;
}

// Box, clear button, one line of text with its caret, and the password toggle.
void KeyboardEntryActivity::drawKaftField(std::string& displayText) {
  const KaftField g = kaftField();
  const bool isPassword = inputType == InputType::Password;
  GUI.drawTextField(renderer, Rect{g.box.x, g.box.y, g.box.width, g.box.height}, 0, cursorMode);
  if (showsClearButton()) {
    GUI.drawTextFieldClear(renderer, Rect{g.clear.x, g.clear.y, g.clear.width, g.clear.height});
  }

  const int font = fieldFont();
  const EpdFontFamily::Style style = fieldStyle();
  const int lineHeight = renderer.getLineHeight(font);
  const int lineY = g.box.y + (g.box.height - lineHeight) / 2;
  const KaftView v = kaftView(displayText, g);
  const std::string lineText = displayText.substr(v.start, v.end - v.start);

  const size_t cursor = std::min(cursorPos, displayText.length());
  const size_t cursorBytes = cursor < text.length() ? utf8Next(text, cursor) - cursor : 0;
  char cursorChar[8] = {};
  char displayCursorChar[8] = {};
  if (cursorBytes > 0) {
    const size_t n = std::min(cursorBytes, sizeof(cursorChar) - 1);
    memcpy(cursorChar, text.data() + cursor, n);
    memcpy(displayCursorChar, displayText.data() + cursor, n);
  }
  const int cursorCharWidth = std::max(6, cursorBytes > 0 ? renderer.getTextWidth(font, cursorChar, style) : 0);

  // Caret x: advance of the text before it (from the right edge for right-to-left lines).
  const int beforeWidth =
      cursor > static_cast<size_t>(v.start) ? measureRange(displayText, v.start, static_cast<int>(cursor)) : 0;
  int cursorX = v.rtl ? g.textLeft + v.width - beforeWidth : g.textLeft + beforeWidth;
  if (cursorBytes > 0 && !v.rtl) {
    const std::string through = displayText.substr(v.start, cursor - v.start) + displayCursorChar;
    const int throughWidth = renderer.getTextAdvanceX(font, through.c_str(), style);
    const int charAdvance = renderer.getTextAdvanceX(font, displayCursorChar, style);
    cursorX += throughWidth - beforeWidth - charAdvance;  // kerning with the previous letter
  }

  const bool blockCursor = cursorMode && !togglePos;
  if (blockCursor && isPassword && !passwordVisible && cursor >= static_cast<size_t>(v.start)) {
    // Skip the slot under the block; its real letter is drawn over the block below.
    renderer.drawText(font, g.textLeft, lineY, displayText.substr(v.start, cursor - v.start).c_str(), true, style);
    const int after = static_cast<int>(cursor + cursorBytes);
    if (after < v.end) {
      renderer.drawText(font, cursorX + cursorCharWidth, lineY, displayText.substr(after, v.end - after).c_str(), true,
                        style);
    }
  } else {
    renderer.drawText(font, g.textLeft, lineY, lineText.c_str(), true, style);
  }

  if (blockCursor) {
    constexpr int blockPadding = 1;
    renderer.fillRect(cursorX - blockPadding, lineY, cursorCharWidth + blockPadding * 2, lineHeight, true);
    if (cursorBytes > 0) renderer.drawText(font, cursorX, lineY, cursorChar, false, style);
  } else {
    // Figma: 2 x 28 design px bar.
    const int caretH = designToLogical(renderer, KAFT_CARET_HEIGHT);
    renderer.fillRect(cursorX, g.box.y + (g.box.height - caretH) / 2, designToLogical(renderer, 2), caretH, true);
  }

  if (isPassword) {
    const char* label = passwordVisible ? "[***]" : "[abc]";
    const int w = renderer.getTextWidth(font, label, style);
    const int x = g.box.x + g.box.width - designToLogical(renderer, KAFT_FIELD_INSET) - w;
    if (cursorMode && togglePos) {
      renderer.fillRect(x - 2, lineY, w + 5, lineHeight, true);
      renderer.drawText(font, x, lineY, label, false, style);
    } else {
      renderer.drawText(font, x, lineY, label, true, style);
    }
  }

  if (hintVisible && cursorMode && !text.empty()) {
    const int hintLh = renderer.getLineHeight(SMALL_FONT_ID);
    int y = g.box.y + g.box.height + designToLogical(renderer, 16);
    if (isPassword && togglePos) {
      renderer.drawCenteredText(
          SMALL_FONT_ID, y,
          passwordVisible ? tr(STR_KB_HINT_TOGGLE_HIDE_PASSWORD) : tr(STR_KB_HINT_TOGGLE_SHOW_PASSWORD), true);
      renderer.drawCenteredText(SMALL_FONT_ID, y + hintLh, tr(STR_KB_HINT_RETURN_CURSOR), true);
    } else {
      renderer.drawCenteredText(SMALL_FONT_ID, y, tr(STR_KB_HINT_MOVE_CURSOR), true);
      if (isPassword) {
        renderer.drawCenteredText(SMALL_FONT_ID, y + hintLh,
                                  passwordVisible ? tr(STR_KB_HINT_HIDE_PASSWORD) : tr(STR_KB_HINT_SHOW_PASSWORD),
                                  true);
      }
    }
  }
}

bool KeyboardEntryActivity::cursorPositionFromPoint(const int x, const int y, size_t& position) const {
  // Key taps are the overwhelmingly common case; they land on the keyboard,
  // never the text field, so skip the wrap/measure work entirely.
  if (y >= keyboardRect().y) return false;
  if (GUI.hasKeyboard()) return kaftCursorFromPoint(x, y, position);

  const auto& metrics = UITheme::getInstance().getMetrics();
  // Text and cursor hit-testing live in the same bezel-safe content box the
  // field underline (drawTextField) and keyboard use; deriving the margin from
  // getScreenWidth() instead offset taps from the glyphs by content.x on
  // inset panels (EEGO A4).
  const Rect content = UITheme::getContentArea(renderer);

  const int lineHeight = renderer.getLineHeight(UI_12_FONT_ID);
  const int inputStartY = metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing +
                          metrics.verticalSpacing * 4 + metrics.keyboardVerticalOffset;

  int availableWidth = content.width;
  if (gpio.deviceIsX3()) {
    availableWidth -= 2 * metrics.sideButtonHintsWidth;
  }
  const int effectiveMargin = (content.width - availableWidth * metrics.keyboardTextFieldWidthPercent / 100) / 2;
  const int textLeft = content.x + effectiveMargin;
  const int toggleGap = inputType == InputType::Password ? 4 : 0;
  const int toggleReserve = inputType == InputType::Password ? std::max(renderer.getTextWidth(UI_12_FONT_ID, "[abc]"),
                                                                        renderer.getTextWidth(UI_12_FONT_ID, "[***]")) +
                                                                   toggleGap
                                                             : 0;
  const int textAreaWidth = content.width - 2 * effectiveMargin - toggleReserve;
  const int maxLineWidth = textAreaWidth;
  const bool centerText = metrics.keyboardCenteredText;
  std::string displayText = displayTextForCurrentState();

  int lineStartIdx = 0;
  int lineY = inputStartY;

  while (true) {
    const int lineEndIdx = lineBreakEnd(displayText, lineStartIdx, maxLineWidth);
    const int textWidth = measureRange(displayText, lineStartIdx, lineEndIdx);
    const int lineStartX = centerText ? textLeft + (maxLineWidth - textWidth) / 2 : textLeft;
    const bool isRtl = rangeIsRtl(displayText, lineStartIdx, lineEndIdx);

    if (y >= lineY - metrics.verticalSpacing && y < lineY + lineHeight + metrics.verticalSpacing) {
      if (x <= lineStartX) {
        position = static_cast<size_t>(isRtl ? lineEndIdx : lineStartIdx);
        return true;
      }
      if (x >= lineStartX + textWidth) {
        position = static_cast<size_t>(isRtl ? lineStartIdx : lineEndIdx);
        return true;
      }

      int previousWidth = 0;
      for (int i = lineStartIdx; i < lineEndIdx;) {
        const int next = static_cast<int>(utf8Next(displayText, static_cast<size_t>(i)));
        const int nextWidth = measureRange(displayText, lineStartIdx, next);
        const int halfAdvance = (nextWidth - previousWidth) / 2;
        const int midpoint =
            isRtl ? lineStartX + textWidth - previousWidth - halfAdvance : lineStartX + previousWidth + halfAdvance;
        if ((isRtl && x >= midpoint) || (!isRtl && x < midpoint)) {
          position = static_cast<size_t>(i);
          return true;
        }
        previousWidth = nextWidth;
        i = next;
      }
      position = static_cast<size_t>(lineEndIdx);
      return true;
    }

    if (lineEndIdx == static_cast<int>(displayText.length())) {
      const int underlineBottom = lineY + lineHeight + metrics.verticalSpacing + 8;
      if (y >= inputStartY - metrics.verticalSpacing && y < underlineBottom && x >= textLeft &&
          x < textLeft + maxLineWidth + toggleReserve) {
        const bool insideText = x < lineStartX + textWidth;
        position = static_cast<size_t>(insideText == isRtl ? lineEndIdx : lineStartIdx);
        return true;
      }
      return false;
    }

    lineY += lineHeight;
    lineStartIdx = lineEndIdx;
  }
}

fui::Rect KeyboardEntryActivity::keyboardRect() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getContentArea(renderer);  // clear the bezel on rounded panels
  const int pageHeight = renderer.getScreenHeight();
  const int rows = panelRows();
  const bool hasTouch = mappedInput.hasTouch();
  const int height = keysHeightFor(rows, hasTouch);
  if (GUI.hasKeyboard()) {
    const Rect dock = UITheme::getBottomDock(renderer, height);
    return fui::Rect{static_cast<int16_t>(dock.x), static_cast<int16_t>(dock.y), static_cast<int16_t>(dock.width),
                     static_cast<int16_t>(dock.height)};
  }
  const int hintGap = hasTouch ? metrics.verticalSpacing - metrics.keyboardVerticalOffset : BUTTON_KEYBOARD_HINT_GAP;
  const int y = pageHeight - metrics.buttonHintsHeight - height - hintGap;
  return fui::Rect{static_cast<int16_t>(content.x), static_cast<int16_t>(y), static_cast<int16_t>(content.width),
                   static_cast<int16_t>(hasTouch ? pageHeight - y : height)};
}

fui::Rect KeyboardEntryActivity::keysRectIn(const fui::Rect& panel) const {
  const int height = keysHeightFor(panelRows(), mappedInput.hasTouch());
  return fui::Rect{panel.x, static_cast<int16_t>(panel.y + (panel.height - height) / 2), panel.width,
                   static_cast<int16_t>(height)};
}

void KeyboardEntryActivity::requestQuickUpdate() {
  if (GUI.hasKeyboard()) quickWanted = true;
  requestUpdate();
}

void KeyboardEntryActivity::keyFeedback(const bool longPress) { haptic_feedback::keyPress(longPress); }

void KeyboardEntryActivity::keyAccepted(const int16_t value, const bool longPress) {
  // The extra keys show their own change, so they do not flash. Done does not come here: it closes the screen.
  if (longPress || value == VOICE_KEY || value == ROTATE_KEY) {
    if (accentOpen) quickWanted = false;  // the variant row has gray keys, which a typing frame cannot show
    requestUpdate();
  } else {
    // A new tap replaces any clear that was due; its frame will show the key.
    flashClearDue = false;
    flashKey.store(value);
    if (GUI.hasKeyboard()) quickWanted = true;
    requestUpdate(/*immediate=*/true);  // start drawing before the motor's I2C write
  }
  keyFeedback(longPress);
}

int16_t KeyboardEntryActivity::keyInCurrentLayout(const int16_t value) const {
  const fui::KeyboardLayout* const shown = shownLayout.load();
  const fui::KeyboardLayout& now = currentLayout();
  if (!shown || shown == &now || shown->rowCount != now.rowCount) return value;
  // Only between layers of one shape is the same row and column the same place on the panel.
  const fui::KeyboardKey* target = nullptr;
  for (int r = 0; r < now.rowCount; ++r) {
    const fui::KeyboardRow& from = shown->rows[r];
    const fui::KeyboardRow& to = now.rows[r];
    if (from.count != to.count || from.insetUnits != to.insetUnits) return value;
    for (int c = 0; c < to.count; ++c) {
      if (from.keys[c].widthUnits != to.keys[c].widthUnits || to.keys[c].value == value) return value;
      if (from.keys[c].value == value && from.keys[c].kind == fui::KeyKind::Normal) target = &to.keys[c];
    }
  }
  return target && target->kind == fui::KeyKind::Normal ? target->value : value;
}

// Done leaves the screen and the extra keys change it, so those wait for the lift: a finger that slides off
// one of them has done nothing.
bool KeyboardEntryActivity::actsOnLanding(const int16_t value) {
  return value != fui::QWERTY_KEY_ENTER && value != VOICE_KEY && value != ROTATE_KEY;
}

void KeyboardEntryActivity::typeOnLanding(const int x, const int y) {
  const fui::Interaction* const hits = interactions.publishedData();
  const size_t count = interactions.publishedCount();
  const fui::Interaction* key = nullptr;
  for (size_t i = 0; i < count && !key; ++i) {
    const fui::Rect& r = hits[i].rect;
    if (x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height) key = &hits[i];
  }
  if (!key || fui::hasState(key->state, fui::StateDisabled)) return;
  if (!actsOnLanding(key->value)) {
    inputfeedback::show(renderer, Rect{key->rect.x, key->rect.y, key->rect.width, key->rect.height});
    return;
  }

  const int16_t value = keyInCurrentLayout(key->value);
  const size_t lengthBefore = text.length();
  landed = {};
  landed.typed = true;
  landed.value = value;
  landed.shiftedBefore = shifted;
  syncSelectionToValue(value);
  if (!activateValue(value, false)) return;
  landed.inserted = text.length() > lengthBefore ? text.length() - lengthBefore : 0;
  landed.cursorAfter = cursorPos;
  keyAccepted(value, false);
}

// The finger stayed down after its key acted: take the letter back and do the long press instead.
void KeyboardEntryActivity::holdLanded() {
  const int16_t value = landed.value;
  switch (value) {
    case fui::QWERTY_KEY_SHIFT:
    case fui::QWERTY_KEY_MODE:
    case fui::QWERTY_KEY_LANG:
    case URL_PANEL_KEY:
      return;
    case fui::QWERTY_KEY_BACKSPACE:
      break;
    default: {
      const bool shiftedNow = shifted;
      shifted = landed.shiftedBefore;  // a capital let go of shift; its long press belongs to the capital
      const bool hasMore =
          (usesKaftEnglish() && accentVariants(value)) || fui::keyboardAltOutputFor(currentLayout(), value) != nullptr;
      if (!hasMore) {
        shifted = shiftedNow;
        return;
      }
      if (landed.inserted > 0 && cursorPos == landed.cursorAfter && cursorPos >= landed.inserted &&
          cursorPos <= text.length()) {
        const std::lock_guard<std::mutex> guard(textMutex);
        cursorPos -= landed.inserted;
        text.erase(cursorPos, landed.inserted);
      }
      break;
    }
  }
  if (activateValue(value, true)) keyAccepted(value, true);
  // The lift that ends this hold must not close the variant row.
  if (accentOpen) accentSwallowRelease = true;
}

void KeyboardEntryActivity::loop() {
  if (pollVoice()) requestUpdate();

  int tx = 0;
  int ty = 0;

  if (mappedInput.wasScreenTouchPressed(tx, ty)) {
    landed = {};
    renderer.powerUpSoon();
  }
  // Letters are typed when the finger lands, not when it lifts, so two thumbs that overlap both count.
  while (mappedInput.takeScreenContact(tx, ty)) {
    if (!cursorMode && !accentOpen && interactionsReady) typeOnLanding(tx, ty);
  }

  size_t touchedCursorPos = 0;
  if (!landed.typed && mappedInput.wasScreenTapped(tx, ty) && interactionsReady && !accentOpen && showsClearButton()) {
    const fui::Rect r = clearButtonRect();
    if (tx >= r.x && tx < r.x + r.width && ty >= r.y && ty < r.y + r.height) {
      haptic_feedback::touchAction();
      clearText();
      cursorMode = false;
      togglePos = false;
      hintVisible = false;
      touchRouter.reset();
      requestQuickUpdate();
      return;
    }
  }
  if (!landed.typed && mappedInput.wasScreenTapped(tx, ty) && interactionsReady && !accentOpen &&
      cursorPositionFromPoint(tx, ty, touchedCursorPos)) {
    haptic_feedback::touchAction();
    cursorPos = std::min(touchedCursorPos, text.length());
    // The masked text field maps taps per byte; snap back to a boundary so
    // the cursor never lands inside a multi-byte character.
    while (cursorPos > 0 && cursorPos < text.length() && (static_cast<uint8_t>(text[cursorPos]) & 0xC0) == 0x80) {
      cursorPos--;
    }
    cursorMode = false;
    togglePos = false;
    hintVisible = false;
    touchRouter.reset();
    requestQuickUpdate();
    return;
  }

  if (!cursorMode && interactionsReady) {
    const bool pressedDown = mappedInput.wasScreenTouchDown(tx, ty);
    int tapX = 0;
    int tapY = 0;
    const bool tapped = mappedInput.wasScreenTapped(tapX, tapY);
    int hx = 0;
    int hy = 0;
    const bool inContact = mappedInput.isScreenTouchHeld(hx, hy);

    const fui::TouchHoldRouter::Result result =
        touchRouter.update(interactions, pressedDown, static_cast<int16_t>(tx), static_cast<int16_t>(ty), tapped,
                           static_cast<int16_t>(tapX), static_cast<int16_t>(tapY), inContact, millis());
    const bool actedOnLanding = landed.typed && !accentOpen;
    if (actedOnLanding) {
      if (result.event.longPress) holdLanded();
      if (tapped || !inContact) landed.typed = false;
      if (result.event) return;
    }
    if (result.event) {
      if (accentOpen) {
        // The variant row takes the tap; any other key only closes it.
        const int picked = result.event.value - ACCENT_VALUE_BASE;
        insertAccent(picked);
        requestQuickUpdate();
        if (picked >= 0) keyFeedback(false);
        return;
      }
      const int16_t value = keyInCurrentLayout(result.event.value);
      syncSelectionToValue(value);
      if (activateValue(value, result.event.longPress)) {
        keyAccepted(value, result.event.longPress);
      } else if (value == fui::QWERTY_KEY_ENTER) {
        keyFeedback(false);
      }
      // A long-press that opened the variant row also owns the release after it.
      if (accentOpen) accentSwallowRelease = true;
      return;
    }
    // Keyboard theme skips press repaints (taps show through flashKey); a cancel still repaints
    // so a key drawn pressed does not stay inverted.
    if (result.activeChanged && !actedOnLanding && (!GUI.hasKeyboard() || !pressedDown)) {
      requestUpdate();
    }
    // A tap that routes to nothing dismisses the variant row, except the
    // release of the long-press that opened it.
    if (accentOpen && tapped) {
      if (accentSwallowRelease) {
        accentSwallowRelease = false;
      } else {
        closeAccent();
        requestQuickUpdate();
      }
    }
    if (pressedDown || tapped) {
      return;
    }
  }

  if (!cursorMode && mappedInput.wasPressed(MappedInputManager::Button::Up)) {
    upHeld = true;
    upLongHandled = false;
  }

  if (upHeld && !upLongHandled && mappedInput.isPressed(MappedInputManager::Button::Up) &&
      mappedInput.getHeldTime() > LONG_PRESS_MS) {
    cursorMode = true;
    upLongHandled = true;
    hintVisible = true;
    hintShowTime = millis();
    requestUpdate();
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Up)) {
    if (upHeld && !upLongHandled && !cursorMode) {
      if (accentOpen) {
        closeAccent();
      } else {
        moveSelectionRow(-1);
      }
      requestUpdate();
    }
    upHeld = false;
    upLongHandled = false;
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
    downHeld = true;
    if (cursorMode) {
      togglePos = false;
      passwordVisible = false;
      cursorMode = false;
      hintVisible = false;
      downLongHandled = true;
      requestUpdate();
    } else {
      downLongHandled = false;
    }
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Down)) {
    if (downHeld && !downLongHandled && !cursorMode) {
      if (accentOpen) {
        closeAccent();
      } else {
        moveSelectionRow(1);
      }
      requestUpdate();
    }
    downHeld = false;
    downLongHandled = false;
  }

  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Left}, [this] {
    if (cursorMode) return;
    if (accentOpen) {
      const int n = accentCount;
      accentSel = (accentSel + n - 1) % n;
    } else {
      moveSelectionCol(-1);
    }
    requestUpdate();
  });

  if (mappedInput.wasReleased(MappedInputManager::Button::Left)) {
    if (cursorMode) {
      if (togglePos) {
        cursorPos = savedCursorPos;
        togglePos = false;
        requestUpdate();
      } else if (cursorPos > 0) {
        cursorPos = utf8Prev(text, cursorPos);
        requestUpdate();
      }
    }
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Right)) {
    if (cursorMode && inputType == InputType::Password && !togglePos) {
      rightHeld = true;
      rightLongHandled = false;
      rightStartCursorPos = cursorPos;
    }
  }

  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Right}, [this] {
    if (cursorMode) return;
    if (accentOpen) {
      const int n = accentCount;
      accentSel = (accentSel + 1) % n;
    } else {
      moveSelectionCol(1);
    }
    requestUpdate();
  });

  if (rightHeld && !rightLongHandled && mappedInput.isPressed(MappedInputManager::Button::Right) &&
      mappedInput.getHeldTime() > LONG_PRESS_MS) {
    if (cursorMode && inputType == InputType::Password && !togglePos) {
      savedCursorPos = rightStartCursorPos;
      togglePos = true;
      rightLongHandled = true;
      requestUpdate();
    }
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
    if (cursorMode && inputType == InputType::Password) {
      rightHeld = false;
      rightLongHandled = false;
    }
    if (cursorMode && !togglePos && cursorPos < text.length()) {
      cursorPos = utf8Next(text, cursorPos);
      requestUpdate();
    }
    if (cursorMode) return;
    rightHeld = false;
    rightLongHandled = false;
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
    confirmHeld = true;
    confirmLongHandled = false;
  }

  const fui::KeyboardKey* selKey = selectedKey();
  const bool selectedDel = selKey && selKey->value == fui::QWERTY_KEY_BACKSPACE;

  if (confirmHeld && !confirmLongHandled && mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
      mappedInput.getHeldTime() > DEL_LONG_PRESS_MS && selectedDel) {
    clearAllOrAltOnSelected();
    confirmLongHandled = true;
    requestUpdate();
  }

  if (confirmHeld && !confirmLongHandled && mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
      mappedInput.getHeldTime() > LONG_PRESS_MS) {
    if (!accentOpen && !selectedDel && clearAllOrAltOnSelected()) {
      requestUpdate();
      confirmLongHandled = true;
    }
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (confirmHeld && !confirmLongHandled && !cursorMode) {
      if (accentOpen) {
        insertAccent(accentSel);
        requestUpdate();
      } else if (selKey && activateValue(selKey->value, false)) {
        requestUpdate();
      }
    } else if (confirmHeld && !confirmLongHandled && cursorMode && inputType == InputType::Password && togglePos) {
      passwordVisible = !passwordVisible;
      requestUpdate();
    }
    confirmHeld = false;
    confirmLongHandled = false;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    if (accentOpen) {
      closeAccent();
      requestUpdate();
    } else if (voiceBusy()) {
#if CROSSPOINT_VOICE_NOTES
      voice::dictation::cancel();
#endif
      voiceView = VoiceView::Off;
      requestUpdate();
    } else {
      onCancel();
    }
  }

  if (hintVisible && !cursorMode && millis() - hintShowTime > 4000) {
    hintVisible = false;
    requestUpdate();
  }

  // Restore the flashed key only once taps have gone quiet, not between taps or under a finger.
  if (flashPending && !quickWanted && flashKey.load() == NO_FLASH_KEY &&
      millis() - flashShownAt.load() >= FLASH_IDLE_MS && !mappedInput.isScreenTouchHeld(tx, ty)) {
    flashPending = false;
    flashClearDue = true;
    renderer.powerUpSoon();  // or keep it up: the hold after the last frame is about to end
    requestUpdate();
  }
}

void KeyboardEntryActivity::labelKeys(BaseTheme::KeyboardDrawSpec& spec) const {
  spec.okLabel = tr(STR_DONE);
  // Kaft English labels its mode key in the layout tables ("123").
  const bool abcLabel = symbols || (inputType == InputType::Url && urlPanel);
  spec.modeLabel = usesKaftEnglish() ? nullptr : (abcLabel ? tr(STR_KEY_MODE_ABC) : tr(STR_KEY_MODE_SYMBOLS));
  spec.langLabel = layoutCode(layoutId);
}

KeyboardEntryActivity::FrameBase KeyboardEntryActivity::currentBase() const {
  FrameBase base;
  base.layout = &currentLayout();
  base.inkResets = renderer.inkResetCount();
  base.visit = activityManager.visit();
  base.orientation = renderer.getOrientation();
  base.shifted = shifted;
  base.symbols = symbols;
  base.clearButton = showsClearButton();
  base.plain = !accentOpen && !cursorMode && voiceView == VoiceView::Off;
  return base;
}

void KeyboardEntryActivity::render(RenderLock&&) {
  const bool quick = quickWanted.exchange(false);
  std::unique_lock<std::mutex> textGuard(textMutex);
  const FrameBase base = currentBase();
  // Everything but the text and the pressed key is still in the frame buffer.
  if (quick && renderer.isGrayFrame() && base.plain && base == shownBase) {
    const int16_t released = flashShown;
    const int16_t pressed = static_cast<int16_t>(flashKey.exchange(NO_FLASH_KEY));
    if (pressed != NO_FLASH_KEY) flashShown = pressed;
    flashPending = false;  // the idle time starts again after this frame
    flashClearDue = false;
    std::string shownText = displayTextForCurrentState();
    const fui::Rect box = kaftField().box;
    renderer.fillRect(box.x, box.y, box.width, box.height, false);
    drawKaftField(shownText);
    if (flashShown != released) {
      const fui::Rect panel = keysRectIn(keyboardRect());
      BaseTheme::KeyboardDrawSpec spec;
      spec.layout = base.layout;
      spec.shiftActive = base.shifted;
      spec.modeActive = base.symbols;
      spec.flashValue = flashShown;
      labelKeys(spec);
      spec.toolCount = hasTools() ? 1 : 0;  // keeps the keys below the row of extra keys
      if (inLandscape()) {
        const fui::Rect area = landscapeToolArea();
        spec.toolArea = Rect{area.x, area.y, area.width, area.height};
      }
      spec.onlyRedraw = true;
      spec.redraw[0] = released;
      spec.redraw[1] = flashShown;
      GUI.drawKeyboard(renderer, panel, spec, interactions);
    }
    textGuard.unlock();
    const bool settleOwed = renderer.displayBufferQuick() || flashShown != NO_FLASH_KEY;
    flashShownAt = millis();
    flashPending = settleOwed;
    return;
  }

  const bool landscapeTools = hasTools() && inLandscape();
  renderer.clearScreen();

  const auto pageWidth = renderer.getScreenWidth();
  const Rect content = UITheme::getContentArea(renderer);  // bezel-safe content bounds
  const auto& metrics = UITheme::getInstance().getMetrics();

  const Rect headerBand{0, metrics.topPadding, pageWidth, metrics.headerHeight};
  if (landscapeTools) {
    const std::string line = headerValue.empty() ? title : title + " " + headerValue;
    GUI.drawKeyboardHint(renderer,
                         Rect{content.x, content.y, content.width, designToLogical(renderer, LANDSCAPE_TITLE_BAND)},
                         line.c_str());
    const fui::Rect box = kaftField().box;
    const int back = designToLogical(renderer, LANDSCAPE_BACK_BOX);
    GUI.drawKeyboardBack(renderer, Rect{content.x + designToLogical(renderer, LANDSCAPE_BACK_LEFT),
                                        box.y + (box.height - back) / 2, back, back});
  } else if (headerValue.empty()) {
    GUI.drawHeader(renderer, headerBand, title.c_str());
  } else {
    GUI.drawValueHeader(renderer, headerBand, title.c_str(), headerValue.c_str());
  }

  const int lineHeight = renderer.getLineHeight(UI_12_FONT_ID);
  const int inputStartY = metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing +
                          metrics.verticalSpacing * 4 + metrics.keyboardVerticalOffset;
  int inputHeight = 0;

  std::string displayText = displayTextForCurrentState();

  const bool isPassword = (inputType == InputType::Password);
  if (GUI.hasKeyboard()) {
    drawKaftField(displayText);
  } else {
    // Field text/cursor share the bezel-safe content box the underline and
    // keyboard use (matches cursorPositionFromPoint); content.x offsets them past
    // the bezel on inset panels (EEGO A4).
    int availableWidth = content.width;
    if (gpio.deviceIsX3()) {
      availableWidth -= 2 * metrics.sideButtonHintsWidth;
    }
    const int effectiveMargin = (content.width - availableWidth * metrics.keyboardTextFieldWidthPercent / 100) / 2;
    const int textLeft = content.x + effectiveMargin;
    const int toggleGap = isPassword ? 4 : 0;
    const int toggleReserve = isPassword ? std::max(renderer.getTextWidth(UI_12_FONT_ID, "[abc]"),
                                                    renderer.getTextWidth(UI_12_FONT_ID, "[***]")) +
                                               toggleGap
                                         : 0;
    const int textAreaWidth = content.width - 2 * effectiveMargin - toggleReserve;
    const int maxLineWidth = textAreaWidth;
    const bool centerText = metrics.keyboardCenteredText;

    // The cursor spans a whole code point: a lone byte of it renders as a replacement glyph.
    // Masking is per byte, so displayText keeps text's length and the same span applies to both.
    const size_t cursorCharBytes = (cursorPos < text.length()) ? utf8Next(text, cursorPos) - cursorPos : 0;
    char cursorChar[8] = {};         // the character under the cursor
    char displayCursorChar[8] = {};  // same span of displayText, masked for passwords
    if (cursorCharBytes > 0) {
      const size_t n = std::min(cursorCharBytes, sizeof(cursorChar) - 1);
      memcpy(cursorChar, text.data() + cursorPos, n);
      memcpy(displayCursorChar, displayText.data() + cursorPos, n);
    }

    int cursorCharWidth = 6;
    if (cursorCharBytes > 0) {
      int w = renderer.getTextWidth(UI_12_FONT_ID, cursorChar);
      if (w > cursorCharWidth) cursorCharWidth = w;
    }

    int lineStartIdx = 0;
    int textWidth = 0;
    int cursorPixelX = textLeft;
    int cursorLineY = inputStartY;
    bool cursorDrawn = false;

    while (true) {
      const int lineEndIdx = lineBreakEnd(displayText, lineStartIdx, maxLineWidth);
      const std::string lineText = displayText.substr(lineStartIdx, lineEndIdx - lineStartIdx);
      textWidth = renderer.getTextAdvanceX(UI_12_FONT_ID, lineText.c_str(), EpdFontFamily::REGULAR);
      {
        const bool isRtl = rangeIsRtl(displayText, lineStartIdx, lineEndIdx);
        const int lineStartX = centerText ? textLeft + (maxLineWidth - textWidth) / 2 : textLeft;
        const bool isLastLine = (lineEndIdx == static_cast<int>(displayText.length()));
        bool isCursorLine = false;
        if (!cursorDrawn && cursorPos >= lineStartIdx &&
            (isLastLine ? cursorPos <= lineEndIdx : cursorPos < lineEndIdx)) {
          std::string beforeCursor;
          if (isPassword && !passwordVisible && cursorMode) {
            beforeCursor = std::string(cursorPos - lineStartIdx, '*');
          } else {
            beforeCursor = displayText.substr(lineStartIdx, cursorPos - lineStartIdx);
          }
          int beforeWidth = renderer.getTextAdvanceX(UI_12_FONT_ID, beforeCursor.c_str(), EpdFontFamily::REGULAR);
          int throughCursorWidth = beforeWidth;
          int kernOffset = 0;
          if (cursorCharBytes > 0) {
            std::string beforeAndCursor = beforeCursor + displayCursorChar;
            throughCursorWidth =
                renderer.getTextAdvanceX(UI_12_FONT_ID, beforeAndCursor.c_str(), EpdFontFamily::REGULAR);
            int charAdvance = renderer.getTextAdvanceX(UI_12_FONT_ID, displayCursorChar, EpdFontFamily::REGULAR);
            kernOffset = throughCursorWidth - beforeWidth - charAdvance;
          }
          if (isRtl) {
            const int logicalWidth = cursorMode && cursorCharBytes > 0 ? throughCursorWidth : beforeWidth;
            cursorPixelX = lineStartX + textWidth - logicalWidth;
          } else {
            cursorPixelX = lineStartX + beforeWidth + kernOffset;
          }
          cursorLineY = inputStartY + inputHeight;
          cursorDrawn = true;
          isCursorLine = true;
        }

        if (isCursorLine && cursorMode && isPassword && !passwordVisible && !togglePos) {
          // Draw text in 3 parts to avoid block cursor overflowing onto next char.
          // displayText uses '*' for all chars; actual char may be wider than '*'.
          // Part 1: chars before cursor position
          const std::string part1 = displayText.substr(lineStartIdx, cursorPos - lineStartIdx);
          renderer.drawText(UI_12_FONT_ID, lineStartX, inputStartY + inputHeight, part1.c_str());
          // Part 2: skip cursor slot (block + actual char drawn later)
          // Part 3: chars after cursor position (skip char under cursor), starting at cursorPixelX + cursorCharWidth
          const int afterStart = static_cast<int>(cursorPos + cursorCharBytes);
          const int afterEnd = lineEndIdx;
          if (afterStart < afterEnd) {
            const std::string part3 = displayText.substr(afterStart, afterEnd - afterStart);
            renderer.drawText(UI_12_FONT_ID, cursorPixelX + cursorCharWidth, inputStartY + inputHeight, part3.c_str());
          }
        } else {
          renderer.drawText(UI_12_FONT_ID, lineStartX, inputStartY + inputHeight, lineText.c_str());
        }
        if (lineEndIdx == static_cast<int>(displayText.length())) {
          break;
        }

        inputHeight += lineHeight;
        lineStartIdx = lineEndIdx;
      }
    }

    const int fieldWidth = (inputHeight > 0) ? maxLineWidth : textWidth;
    const int lineMargin = effectiveMargin;
    GUI.drawTextField(renderer, Rect{content.x, inputStartY, content.width, inputHeight}, fieldWidth, cursorMode,
                      lineMargin, content.width - 2 * lineMargin);

    if (cursorMode && !togglePos && cursorPos <= displayText.length()) {
      static constexpr int blockPadding = 1;
      renderer.fillRect(cursorPixelX - blockPadding, cursorLineY, cursorCharWidth + blockPadding * 2, lineHeight, true);
      if (cursorCharBytes > 0) {
        renderer.drawText(UI_12_FONT_ID, cursorPixelX, cursorLineY, cursorChar, false);
      }
    } else if (cursorPos <= displayText.length()) {
      // A plain 2 design px bar, the height of the line.
      renderer.fillRect(cursorPixelX, cursorLineY, designToLogical(renderer, 2), lineHeight, true);
    }

    if (isPassword) {
      const char* toggleLabel = passwordVisible ? "[***]" : "[abc]";
      const int toggleWidth = renderer.getTextWidth(UI_12_FONT_ID, toggleLabel);
      const int toggleX = content.x + content.width - effectiveMargin - toggleWidth;
      const int toggleY = inputStartY + inputHeight;
      const bool toggleSelected = cursorMode && togglePos;

      if (toggleSelected) {
        renderer.fillRect(toggleX - 2, toggleY, toggleWidth + 5, lineHeight + 3, true);
        renderer.drawText(UI_12_FONT_ID, toggleX, toggleY, toggleLabel, false);
      } else {
        renderer.drawText(UI_12_FONT_ID, toggleX, toggleY, toggleLabel, true);
      }
    }

    if (hintVisible && cursorMode && !text.empty()) {
      const int hintLh = renderer.getLineHeight(SMALL_FONT_ID);
      const int underlineY = inputStartY + inputHeight + lineHeight + metrics.verticalSpacing;
      const int hintY = underlineY + 4;
      int hintLineY = hintY;
      if (inputType == InputType::Password && togglePos) {
        renderer.drawCenteredText(
            SMALL_FONT_ID, hintLineY,
            passwordVisible ? tr(STR_KB_HINT_TOGGLE_HIDE_PASSWORD) : tr(STR_KB_HINT_TOGGLE_SHOW_PASSWORD), true);
        hintLineY += hintLh;
        renderer.drawCenteredText(SMALL_FONT_ID, hintLineY, tr(STR_KB_HINT_RETURN_CURSOR), true);
      } else {
        renderer.drawCenteredText(SMALL_FONT_ID, hintLineY, tr(STR_KB_HINT_MOVE_CURSOR), true);
        hintLineY += hintLh;
        if (inputType == InputType::Password) {
          const char* passTip = passwordVisible ? tr(STR_KB_HINT_HIDE_PASSWORD) : tr(STR_KB_HINT_SHOW_PASSWORD);
          renderer.drawCenteredText(SMALL_FONT_ID, hintLineY, passTip, true);
        }
      }
    }
  }

  const fui::Rect kbRect = keyboardRect();
  const fui::Rect keysRect = keysRectIn(kbRect);

  const int tipsLh = renderer.getLineHeight(SMALL_FONT_ID);
  const int underlineBottom = inputStartY + inputHeight + lineHeight + metrics.verticalSpacing + 4;
  auto drawTip = [&](const char* tip, int y) { renderer.drawCenteredText(SMALL_FONT_ID, y, tip, true); };

  // Reserve the Clear Text row even when the entry is empty.
  const int tipCount = cursorMode ? 1 : urlPanel ? 3 : symbols ? 2 : 3 + (inputType == InputType::Url ? 1 : 0);
  const int tipsHeight = (tipCount + 1) * tipsLh;
  // Reserve cursor instructions even for an empty field; passwords need a second row.
  const int tipsTop = underlineBottom + (cursorMode ? (isPassword ? 2 : 1) * tipsLh : 0);

  if (!GUI.hasKeyboard() && !accentOpen && kbRect.y - tipsTop >= tipsHeight) {
    int y = tipsTop + (kbRect.y - tipsTop - tipsHeight) / 2;
    drawTip(tr(STR_KB_TIPS), y);
    y += tipsLh;
    if (!cursorMode) {
      drawTip(tr(STR_KB_HINT_EDIT_ENTRY), y);
      y += tipsLh;
    }
    if (cursorMode) {
      drawTip(tr(STR_KB_HINT_RETURN_KEYBOARD), y);
    } else if (urlPanel) {
      drawTip(tr(STR_KB_HINT_EXIT_URL_MODE), y);
      y += tipsLh;
      if (!text.empty()) {
        drawTip(tr(STR_KB_HINT_CLEAR_TEXT), y);
      }
    } else if (symbols) {
      if (!text.empty()) {
        drawTip(tr(STR_KB_HINT_CLEAR_TEXT), y);
      }
    } else {
      const char* altCharTip;
      if (inputType == InputType::Url) {
        altCharTip = tr(STR_KB_HINT_SECONDARY_CHAR);
      } else if (shifted) {
        altCharTip = tr(STR_KB_HINT_LOWER_SECONDARY);
      } else {
        altCharTip = tr(STR_KB_HINT_UPPER_SECONDARY);
      }
      drawTip(altCharTip, y);
      y += tipsLh;
      if (inputType == InputType::Url) {
        drawTip(tr(STR_KB_HINT_URL_SNIPPETS), y);
        y += tipsLh;
      }
      if (!text.empty()) {
        drawTip(tr(STR_KB_HINT_CLEAR_TEXT), y);
      }
    }
  }

  // Figma: one hint in the band above the keys, where long-press letters have variants.
  // While someone speaks, that band says what is going on instead.
  if (GUI.hasKeyboard() && !accentOpen && !cursorMode) {
    const char* hint = usesKaftEnglish() && !symbols ? tr(STR_KB_HINT_SPECIAL_CHARS) : nullptr;
#if CROSSPOINT_VOICE_NOTES
    char writing[48];
    switch (voiceView.load()) {
      case VoiceView::Starting:
        hint = tr(STR_NOTES_STARTING);
        break;
      case VoiceView::Listening:
        hint = tr(STR_KB_VOICE_LISTENING);
        break;
      case VoiceView::Writing:
        snprintf(writing, sizeof(writing), tr(STR_NOTES_WRITING_FORMAT), voicePercent.load());
        hint = writing;
        break;
      case VoiceView::Message:
        hint = I18N.get(voiceMessage.load());
        break;
      case VoiceView::Off:
        break;
    }
#endif
    if (hint) {
      int band = designToLogical(renderer, KAFT_HINT_BAND);
      if (landscapeTools) {
        const fui::Rect box = kaftField().box;
        band = std::min(band, kbRect.y - (box.y + box.height));
      }
      GUI.drawKeyboardHint(renderer, Rect{content.x, kbRect.y - band, content.width, band}, hint);
    }
  }

  // The FreeInkUI keyboard draws the keys and registers their hit rects into
  // `interactions`; loop() (the main task) routes touch snapshots against
  // that table via TouchHoldRouter, which reads the published generation
  // (routePublished()/publishedData()) — beginPublishCycle() here makes this
  // render build into the OTHER generation, so loop() never sees a
  // half-rebuilt table no matter when it runs relative to this.
  interactions.beginPublishCycle();
  // The Kaft path builds hits without a Frame, which is what normally clears the table.
  interactions.clear();
  const fui::KeyboardLayout& layout = *base.layout;
  const int bottomEdge =
      mappedInput.hasTouch() ? renderer.getScreenHeight() : renderer.getScreenHeight() - metrics.buttonHintsHeight;
  const int bottomHitOverflow = std::max(0, bottomEdge - keysRect.bottom());
  // Taken once per frame; a tap that lands during this render stays set for the next one.
  // A tap wins over a due clear, so the new key is drawn pressed without a clear frame first.
  const int16_t incomingFlash = static_cast<int16_t>(flashKey.exchange(NO_FLASH_KEY));
  const bool flashedFrame = incomingFlash != NO_FLASH_KEY;
  if (quick) flashPending = false;
  if (flashedFrame) {
    flashShown = incomingFlash;
    // Restart the idle timer for this flash; a stale armed timer would queue a second clear.
    flashPending = false;
    flashClearDue = false;
  } else if (flashClearDue.exchange(false)) {
    flashShown = NO_FLASH_KEY;
  }

  if (GUI.hasKeyboard()) {
    BaseTheme::KeyboardDrawSpec spec;
    spec.layout = &layout;
    spec.accent = accentOpen ? &accentLayout : nullptr;
    spec.keyAction = ACTION_KEY;
    spec.inputMask = static_cast<uint16_t>(fui::InputTouch | fui::InputLongPress);
    spec.selectedIndex =
        (cursorMode || mappedInput.hasTouch() || accentOpen) ? -1 : static_cast<int16_t>(selectedLogicalIndex());
    spec.accentSelectedIndex = (accentOpen && !mappedInput.hasTouch()) ? static_cast<int16_t>(accentSel) : -1;
    spec.hasInkValue = accentOpen;
    spec.inkValue = accentBase;
    spec.mainTouchable = !accentOpen;
    spec.shiftActive = base.shifted;
    spec.modeActive = base.symbols;
    spec.flashValue = flashShown;
    BaseTheme::KeyboardTool tools[TOOLS_MAX];
    if (hasTools()) {
      if (hasVoice()) tools[spec.toolCount++] = {VOICE_KEY, BaseTheme::KeyboardToolIcon::Microphone, voiceBusy()};
      tools[spec.toolCount++] = {
          ROTATE_KEY, landscapeTools ? BaseTheme::KeyboardToolIcon::Portrait : BaseTheme::KeyboardToolIcon::Landscape};
      spec.tools = tools;
      if (landscapeTools) {
        const fui::Rect area = landscapeToolArea();
        spec.toolArea = Rect{area.x, area.y, area.width, area.height};
      }
    }
    labelKeys(spec);
    spec.bottomHitOverflow = bottomHitOverflow;
    GUI.drawKeyboard(renderer, keysRect, spec, interactions);
  } else {
    fui::GfxRendererTarget target(renderer);
    target.setFont(fui::GfxRendererTarget::FONT_SMALL, SMALL_FONT_ID);
    target.setFont(fui::GfxRendererTarget::FONT_BODY, UI_12_FONT_ID);
    const fui::DeviceContext device = target.deviceContext();
    const fui::InputSnapshot noInput{};
    fui::Frame<56> frame(target, device, noInput, interactions);

    fui::KeyboardProps props;
    props.layout = &layout;
    props.keyAction = ACTION_KEY;  // one action id; loop() dispatches on key value
    props.okLabel = tr(STR_OK_BUTTON);
    // Match the label to the layer the mode key leads back from: the symbols
    // layer and the URL snippet panel both label it "abc" in the static tables.
    props.modeLabel =
        (symbols || (inputType == InputType::Url && urlPanel)) ? tr(STR_KEY_MODE_ABC) : tr(STR_KEY_MODE_SYMBOLS);
    props.inputMask = static_cast<uint16_t>(fui::InputTouch | fui::InputLongPress);
    props.selectedIndex = (cursorMode || mappedInput.hasTouch()) ? -1 : static_cast<int16_t>(selectedLogicalIndex());
    // The 12-column Arabic rows need the smaller font for wide isolated letters.
    props.labelText.font = layoutId == fui::KeyboardLayoutId::ArabicAr && !symbols ? fui::GfxRendererTarget::FONT_SMALL
                                                                                   : fui::GfxRendererTarget::FONT_BODY;
    props.altText.font = fui::GfxRendererTarget::FONT_SMALL;
    props.gap = props.rowGap = static_cast<int16_t>(keyboardGap(metrics));
    if (urlPanel) props.uniformKeyWidth = false;  // Shortcut rows stretch independently.
    if (!mappedInput.hasTouch()) props.background = fui::Paint::none();
    frame.target().fill(kbRect, props.background);
    props.bottomHitOverflow = static_cast<int16_t>(bottomHitOverflow);
    fui::keyboard(frame, keysRect, props);
  }
  shownLayout = &layout;
  interactions.publish();
  if (!justTurned) interactionsReady = true;

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), tr(STR_DIR_LEFT), tr(STR_DIR_RIGHT));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  GUI.drawSideButtonHints(renderer, ">", "<");

  shownBase = base;
  shownBase.inkResets = renderer.inkResetCount();
  textGuard.unlock();
  const bool shownQuick = quick && renderer.displayBufferQuick();
  if (!quick) renderer.displayBuffer();
  if (justTurned) {
    justTurned = false;
    interactionsReady = true;
  }
  // Idle-clear timing starts when this frame is on the panel; loop() requests the clear.
  if (shownQuick || (flashShown != NO_FLASH_KEY && GUI.hasKeyboard())) {
    flashShownAt = millis();
    flashPending = true;
  }
}

void KeyboardEntryActivity::onComplete(std::string text) {
  setResult(KeyboardResult{std::move(text)});
  finish();
}

void KeyboardEntryActivity::onCancel() {
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}
