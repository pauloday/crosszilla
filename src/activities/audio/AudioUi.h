#pragma once

#include <GfxRenderer.h>

#include <cstddef>
#include <cstdint>

#include "audio/AudioPlayer.h"
#include "components/MaskIcon.h"
#include "components/theme/Theme.h"

// Small drawing and wording helpers the audio screens share.
namespace audioui {

// A square picture in `box`: the thumbnail at `path` for Art, else a gray plate with `placeholder` on it.
void drawCover(const GfxRenderer& r, const Rect& box, Theme::ListRowSpec::Cover cover, const char* path,
               const MaskArt& placeholder);

// The icon that stands in for a missing picture.
const MaskArt& placeholderFor(audio::Source source);

// `text` centred on the screen in up to `maxLines` lines of `lineHeight`, at a gray level. Returns the y below it.
int drawCentred(const GfxRenderer& r, int fontId, const char* text, int y, int lineHeight, int maxLines, bool bold,
                int level);

// One line at x, cut to `maxWidth`, at a gray level.
void drawLine(const GfxRenderer& r, int fontId, const char* text, int x, int y, int maxWidth, bool bold, int level);

// "12:08", "1:02:08".
void clockLabel(uint32_t ms, char* out, size_t cap);
// "3 h 10 min left"
void timeLeft(uint32_t ms, char* out, size_t cap);
// "3 h 10 min"
void length(uint32_t ms, char* out, size_t cap);

// Why nothing is heard, or nullptr.
const char* troubleOf(const audio::NowPlaying& np);
// What plays, for the foot of the audio screens: where it is, the title, who made it (or why nothing is heard) and a
// bar.
AudioFoot nowFoot(const audio::NowPlaying& np);
// How often a screen that shows the position is drawn again while it plays.
uint32_t positionEveryMs(const audio::NowPlaying& np);

bool contains(const Rect& r, int x, int y);

}  // namespace audioui

