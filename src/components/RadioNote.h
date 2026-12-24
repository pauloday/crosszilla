#pragma once

class GfxRenderer;
struct Rect;

// A quiet note in small gray text at the foot of the Wi-Fi and Bluetooth connect screens, about what the radio
// can do ("Bluetooth is off while Wi-Fi is on"). It takes radioNoteHeight() at the bottom of the screen's content.
int radioNoteHeight(const GfxRenderer& renderer, const char* text);
void drawRadioNote(GfxRenderer& renderer, const Rect& area, const char* text);
