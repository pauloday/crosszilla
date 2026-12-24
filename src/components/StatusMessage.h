#pragma once

#include "components/themes/BaseTheme.h"

class GfxRenderer;
class MappedInputManager;

// Kaft message screen, shared by the flow screens (update, sync, sign-in) and the error and result
// screens (Figma "Error" frames): optional header, then a 96 px icon in the tertiary gray, a title (18
// SemiBold) and a line (14, secondary gray) centred in the free space, and optionally a bottom band
// with one solid button. Without an icon the older layout is used: a bold heading and a short body.
//
// How to use it: clear the screen; draw the header yourself if the design has one (none for full-screen
// errors); then
//   drawMessageScreen(renderer, BaseTheme::EmptyIcon::Lock, tr(STR_ERROR_MSG), tr(...), tr(STR_RETRY),
//                     hasHeader);
// and read input with statusConfirmInput() (Confirm / tap on the button = retry, Back = cancel).
// Other themes ignore the icon and draw the title and line as text.
using MessageIcon = BaseTheme::EmptyIcon;

// Space for the message: under the header (when `withHeader`), above the button band when `withButton`.
Rect statusMessageArea(const GfxRenderer& renderer, bool withButton, bool withHeader = true);

// The bottom band's button (Figma: 56 design px band, button 310 x 40 at its top, 16 px from the
// sides and the bottom) for a confirm or retry screen.
Rect statusButtonRect(const GfxRenderer& renderer);

// Draws `title` and `body` centred in `area`; either may be null. With `icon` (not None) the Kaft
// message layout above is used. Otherwise the title is the heading font (bold) and the body UI 10.
// Either way `reserveBelow` logical px under the text are kept free inside the centred block (for a
// progress bar). Returns the y where that space starts.
int drawStatusMessage(GfxRenderer& renderer, const Rect& area, const char* title, const char* body,
                      int reserveBelow = 0, MessageIcon icon = MessageIcon::None);

// The solid button in the bottom band (statusButtonRect).
void drawStatusButton(GfxRenderer& renderer, const char* label);

// A whole message screen under what the caller has already drawn: the message and, if
// `buttonLabel` is not null, the bottom button. Does not clear or display.
void drawMessageScreen(GfxRenderer& renderer, MessageIcon icon, const char* title, const char* body,
                       const char* buttonLabel = nullptr, bool withHeader = false);

// What the user did on a confirm screen this loop pass.
enum class StatusConfirm : uint8_t { None, Confirm, Cancel };
// Back (button or header back tap) cancels; Confirm or a tap on statusButtonRect() confirms (with
// the touch haptic).
StatusConfirm statusConfirmInput(const GfxRenderer& renderer, MappedInputManager& input);

// Space for the progress bar under a message: the gap above it, the bar and the percent label it
// draws under itself, to pass as `reserveBelow`.
int statusProgressReserve(const GfxRenderer& renderer);

// Draws the bar at `y` (as returned by drawStatusMessage) with 16 design px side padding.
void drawStatusProgress(GfxRenderer& renderer, const Rect& area, int y, int percent);
