#pragma once

#include <cstdint>

#include "components/themes/BaseTheme.h"

class GfxRenderer;

// Kaft's status line (docs/proposals/waiting-states.md, patterns B and E): one short message in a
// fixed, quiet spot instead of the old black "Loading" pill. Main UI screens show it in the centre
// of the header status row, in place of the clock. The reader shows it above the first text line,
// or in the status bar's title slot when the top margin is too small (EpubReaderActivity).
//
// Screens that draw a status row read text() while they draw, so a message that is set before a
// redraw costs no refresh of its own. show() paints it at once for work that blocks the main loop.
namespace statusline {

// Working: something is running (secondary gray). Note: a result or error (primary).
enum class Tone : uint8_t { Working, Note };
// Where show() paints: the header status row, or the reader's registered slot.
enum class Where : uint8_t { Header, Reader };

// How long a note stays before the clock or title comes back.
constexpr uint32_t NOTE_MS = 3000;

// Sets the message. `holdMs` > 0 clears it by itself after that long (notes); 0 keeps it until
// clear(). An empty text clears.
void set(const char* text, Tone tone = Tone::Working, uint32_t holdMs = 0);
void clear();
// The current message, or nullptr.
const char* text();
Tone tone();
// Called by the code that drew text() into a frame.
void markDrawn();
// True once when a held note ran out after it was drawn: the screen should redraw so the clock (or
// title) comes back. Polled by the main loop.
bool expiredSinceDrawn();

// Sets the message and paints it now over the screen on the panel: the strip is cleared, the text
// drawn and the framebuffer shown with a fast refresh, which on the E-Ink 4 Plus only moves the
// pixels that changed. For work that blocks the main loop. The caller holds the render lock (or
// runs in render), as drawPopup required. Does nothing visible while the framebuffer is lent to a
// chapter build. Themes without a status line (not Kaft) fall back to drawPopup.
void show(GfxRenderer& renderer, const char* text, Tone tone = Tone::Working, Where where = Where::Header);

// A framebuffer loan (chapter builds, progress mapping) hands the buffer back white, while the
// recorded gray levels stay: a strip painted then would show a blank screen with only its gray
// edges left. Work that lends the buffer while its status lines show keeps a copy of the screen
// first (PSRAM, the size of the framebuffer); show() puts it back after a loan. Drop it as soon
// as a new screen is drawn.
void keepScreen(GfxRenderer& renderer);
void dropScreen();

// The reader's slot, registered by EpubReaderActivity at each page layout.
struct Slot {
  Rect rect;       // the strip to clear and centre the text in (logical px)
  int fontId = 0;  // 0: no slot
};
void setReaderSlot(const Slot& slot);
void clearReaderSlot();
const Slot& readerSlot();

// Draws `text` centred in `rect`, cut with "…" to fit, in the tone's gray. Clears nothing.
void drawText(const GfxRenderer& renderer, const Rect& rect, int fontId, const char* text, Tone tone);

}  // namespace statusline
