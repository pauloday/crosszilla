#include "AudioUi.h"

#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "audio/AudioOutput.h"
#include "audio/ListenRules.h"
#include "components/icons/uiIcons.h"
#include "components/theme/Theme.h"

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

void drawCover(const GfxRenderer& r, const Rect& box, const Theme::ListRowSpec::Cover cover, const char* path,
               const MaskArt& placeholder) {
  if (cover == Theme::ListRowSpec::Cover::Art) {
    bookCover(r, box, cover, path);
    return;
  }
  themeGrayFill(r, box.x, box.y, box.width, box.height, Shade::PLACEHOLDER);
  r.maskRoundedRectOutsideCorners(box.x, box.y, box.width, box.height, designToLogical(r, 4));
  const int size = std::min(box.width / 2, designToLogical(r, 64));
  drawMaskIcon(r, placeholder.ink, UI_ICON_SRC, UI_ICON_SRC, true, box.x + (box.width - size) / 2,
               box.y + (box.height - size) / 2, size, size, true, Shade::SECONDARY);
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
  if (level != Shade::INK && r.isGrayFrame()) {
    r.tintGray(x, y, r.getTextWidth(fontId, fitted.c_str(), style), r.getLineHeight(fontId), level);
  }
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

const char* troubleOf(const audio::NowPlaying& np) {
  if (np.failed && np.outputReady) return tr(STR_AUDIO_CANNOT_PLAY);
  if (np.outputReady) return nullptr;
  // Paused since the reader started: the wired output starts with play, and only then finds the headphones.
  if (np.state == audio::PlayState::Paused && !audio::Output::get().usbHostStarted() &&
      audio::Player::get().outputRoute() == audio::OutputRoute::Usb) {
    return nullptr;
  }
  return audio::Player::get().outputRoute() == audio::OutputRoute::Usb ? tr(STR_AUDIO_PLUG_IN_HEADPHONES)
                                                                       : tr(STR_AUDIO_BLUETOOTH_NOT_CONNECTED);
}

TitleFoot nowFoot(const audio::NowPlaying& np) {
  TitleFoot foot;
  foot.inMenu = true;
  foot.percentText = false;
  foot.battery = true;
  foot.title = np.title;
  const uint32_t at = std::min(np.positionMs, np.durationMs);
  if (np.durationMs > 0) {
    char clock[16];
    clockLabel(at, clock, sizeof(clock));
    foot.right = std::string(clock) + "/";
    clockLabel(np.durationMs, clock, sizeof(clock));
    foot.right += clock;
    foot.percent = static_cast<int>(static_cast<uint64_t>(at) * 100 / np.durationMs);
  }
  const bool book = np.source == audio::Source::Book;
  if (const char* trouble = troubleOf(np)) {
    foot.sub = trouble;
  } else if (book && np.count > 1) {
    // The clock is the chapter's; how much of the book is left stands with the chapter.
    char text[48];
    snprintf(text, sizeof(text), tr(STR_AUDIO_OF_FORMAT), np.index + 1, np.count);
    foot.sub = np.chapter[0] ? np.chapter : text;
    if (np.bookDurationMs > np.bookPositionMs) {
      timeLeft(audio::rules::listeningLeftMs(np.bookPositionMs, np.bookDurationMs,
                                             static_cast<uint16_t>(np.speed * 100.0f + 0.5f)),
               text, sizeof(text));
      foot.sub += std::string(" \xC2\xB7 ") + text;
    }
  } else {
    foot.sub = np.artist[0] ? np.artist : np.album;
  }
  return foot;
}

uint32_t positionEveryMs(const audio::NowPlaying& np) { return np.durationMs < 10u * 60u * 1000u ? 10000 : 60000; }

bool contains(const Rect& r, const int x, const int y) {
  return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

}  // namespace audioui

