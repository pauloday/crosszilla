#include "AudioUi.h"

#if CROSSFADE_AUDIO

#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "audio/ListenRules.h"
#include "components/themes/kaft/KaftTheme.h"
#include "components/icons/kaftIcons.h"

namespace audioui {

namespace {
constexpr int SIDE_PADDING = 24;  // design px

audio::rules::DurationWords durationWords() {
  audio::rules::DurationWords words;
  words.hoursMinutes = tr(STR_AUDIO_HOURS_MINUTES_FORMAT);
  words.minutes = tr(STR_AUDIO_MINUTES_FORMAT);
  words.left = tr(STR_AUDIO_LEFT_FORMAT);
  return words;
}
}  // namespace

void drawCover(const GfxRenderer& r, const Rect& box, const BaseTheme::ListRowSpec::Cover cover, const char* path,
               const MaskArt& placeholder) {
  if (cover == BaseTheme::ListRowSpec::Cover::Art) {
    kaftBookCover(r, box, cover, path);
    return;
  }
  kaftGrayFill(r, box.x, box.y, box.width, box.height, KaftShade::PLACEHOLDER);
  r.maskRoundedRectOutsideCorners(box.x, box.y, box.width, box.height, designToLogical(r, 4));
  const int size = std::min(box.width / 2, designToLogical(r, 64));
  drawMaskIcon(r, placeholder.ink, KAFT_ICON_SRC, KAFT_ICON_SRC, true, box.x + (box.width - size) / 2,
               box.y + (box.height - size) / 2, size, size, true, KaftShade::SECONDARY);
}

const MaskArt& placeholderFor(const audio::Source source) {
  switch (source) {
    case audio::Source::Podcast:
      return icon_k_podcast;
    case audio::Source::Book:
      return icon_k_headphones;
    default:
      return icon_k_music;
  }
}

int drawCentred(const GfxRenderer& r, const int fontId, const char* text, int y, const int lineHeight,
                const int maxLines, const bool bold, const int level) {
  if (!text || !text[0]) return y;
  const auto style = bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  const int maxWidth = r.getScreenWidth() - 2 * designToLogical(r, SIDE_PADDING);
  for (const auto& line : r.wrappedText(fontId, text, maxWidth, maxLines, style)) {
    const int w = r.getTextWidth(fontId, line.c_str(), style);
    drawLine(r, fontId, line.c_str(), (r.getScreenWidth() - w) / 2, y + (lineHeight - r.getLineHeight(fontId)) / 2,
             maxWidth, bold, level);
    y += lineHeight;
  }
  return y;
}

void drawLine(const GfxRenderer& r, const int fontId, const char* text, const int x, const int y, const int maxWidth,
              const bool bold, const int level) {
  if (!text || !text[0] || maxWidth <= 0) return;
  const auto style = bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  const std::string fitted = r.truncatedText(fontId, text, maxWidth, style);
  r.drawText(fontId, x, y, fitted.c_str(), true, style);
#if CROSSPOINT_GRAY_UI
  if (level != KaftShade::INK && r.isGrayFrame()) {
    r.tintGray(x, y, r.getTextWidth(fontId, fitted.c_str(), style), r.getLineHeight(fontId), level);
  }
#else
  (void)level;
#endif
}

void clockLabel(const uint32_t ms, char* out, const size_t cap) {
  const uint32_t s = ms / 1000;
  if (s >= 3600) {
    snprintf(out, cap, "%u:%02u:%02u", static_cast<unsigned>(s / 3600), static_cast<unsigned>(s / 60 % 60),
             static_cast<unsigned>(s % 60));
  } else {
    snprintf(out, cap, "%u:%02u", static_cast<unsigned>(s / 60), static_cast<unsigned>(s % 60));
  }
}

void timeLeft(const uint32_t ms, char* out, const size_t cap) {
  audio::rules::timeLeftLabel(ms, out, cap, durationWords());
}

void length(const uint32_t ms, char* out, const size_t cap) {
  audio::rules::lengthLabel(ms / 1000, out, cap, durationWords());
}

bool contains(const Rect& r, const int x, const int y) {
  return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

}  // namespace audioui

#endif  // CROSSFADE_AUDIO
