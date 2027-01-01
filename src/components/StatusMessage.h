#pragma once

#include "components/theme/Theme.h"

class GfxRenderer;
class MappedInputManager;

// The message screen, shared by the flow screens (update, sync, sign-in) and the error and result
// screens (Figma "Error" frames): optional header, then a 96 px icon in the tertiary gray, a title (18
// SemiBold) and a line (14, secondary gray) centred in the free space. What can be done, such as trying again, is an
// icon in the header (Theme::drawActionHeader). Without an icon the older layout is used: a bold heading and a short body.
//
// How to use it: clear the screen; draw the header yourself if the design has one (none for full-screen
// errors); then
//   drawMessageScreen(renderer, Theme::EmptyIcon::Lock, tr(STR_ERROR_MSG), tr(...), hasHeader);
// and read input with statusConfirmInput() (Confirm / tap on the header's icon = retry, Back = cancel).
using MessageIcon = Theme::EmptyIcon;

// Space for the message: under the header (when `withHeader`).
Rect statusMessageArea(const GfxRenderer& renderer, bool withHeader = true);

// Draws `title` and `body` centred in `area`; either may be null. With `icon` (not None) the
// message layout above is used. Otherwise the title is the heading font (bold) and the body UI 10.
// Either way `reserveBelow` logical px under the text are kept free inside the centred block (for a
// progress bar). Returns the y where that space starts.
int drawStatusMessage(GfxRenderer& renderer, const Rect& area, const char* title, const char* body,
                      int reserveBelow = 0, MessageIcon icon = MessageIcon::None);

// A whole message screen under what the caller has already drawn. Does not clear or display.
void drawMessageScreen(GfxRenderer& renderer, MessageIcon icon, const char* title, const char* body,
                       bool withHeader = false);

// What the user did on a confirm screen this loop pass.
enum class StatusConfirm : uint8_t { None, Confirm, Cancel };
// Back (button or header back tap) cancels; Confirm or a tap on the last icon in the header confirms
// (with the touch haptic).
StatusConfirm statusConfirmInput(const GfxRenderer& renderer, MappedInputManager& input);

// Space for the progress bar under a message: the gap above it, the bar and the percent label it
// draws under itself, to pass as `reserveBelow`.
int statusProgressReserve(const GfxRenderer& renderer);

// Draws the bar at `y` (as returned by drawStatusMessage) with 16 design px side padding.
void drawStatusProgress(GfxRenderer& renderer, const Rect& area, int y, int percent);
