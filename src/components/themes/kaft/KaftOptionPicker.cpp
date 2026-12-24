// Kaft option picker, from the Figma "Settings - option picker" frame: a
// bottom sheet on paper with a title block, a description and a stack of
// light pills. The current value is the dark pill; the button cursor is an
// outline around a pill. Sizes are design pixels (designToLogical).
#include <BoardConfig.h>
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <string>
#include <vector>

#include "KaftTheme.h"
#include "components/MaskIcon.h"
#include "components/StripTapTarget.h"
#include "components/icons/kaftIcons.h"
#include "fontIds.h"

namespace {
// Nearest bundled UI faces: Allo at the 12/15/18 slots stands in for the
// design's 13/14-15/18 px sizes; Medium is drawn as Bold.
constexpr int TITLE_FONT = UI_12_FONT_ID;
constexpr int SUBTITLE_FONT = SMALL_FONT_ID;
constexpr int BODY_FONT = UI_10_FONT_ID;
constexpr int PILL_FONT = UI_10_FONT_ID;
constexpr int SUBTITLE_LEVEL = KaftShade::SECONDARY;  // text/secondary

int D(const GfxRenderer& r, const int px) { return designToLogical(r, px); }

// Options that delete or forget something get a trash icon before the label.
// Matched by label so the shared OptionPopup needs no flag; callers pass the
// bare tr(STR_DELETE) / tr(STR_FORGET_BUTTON) / tr(STR_CLEAR_BUTTON) (the reading cache) /
// tr(STR_REMOVE_FROM_DEVICE) (the book sheet).
bool isDeleteAction(const std::string& label) {
  for (const char* text : {tr(STR_DELETE), tr(STR_FORGET_BUTTON), tr(STR_CLEAR_BUTTON), tr(STR_REMOVE_FROM_DEVICE)}) {
    if (label == text) return true;
  }
  return false;
}

struct Header {
  std::vector<std::string> title, subtitle, message;
};

Header wrapHeader(const GfxRenderer& r, const BaseTheme::OptionPickerSpec& spec, const int width) {
  Header h;
  if (spec.title && *spec.title) h.title = r.wrappedText(TITLE_FONT, spec.title, width, 2, EpdFontFamily::BOLD);
  if (spec.subtitle && *spec.subtitle) h.subtitle = r.wrappedText(SUBTITLE_FONT, spec.subtitle, width, 3);
  if (spec.message && *spec.message) h.message = r.wrappedText(BODY_FONT, spec.message, width, 6);
  return h;
}

int blockHeight(const GfxRenderer& r, const Header& h) {
  return static_cast<int>(h.title.size()) * r.getLineHeight(TITLE_FONT) +
         static_cast<int>(h.subtitle.size()) * r.getLineHeight(SUBTITLE_FONT);
}

int messageHeight(const GfxRenderer& r, const Header& h) {
  return static_cast<int>(h.message.size()) * r.getLineHeight(BODY_FONT);
}

void centered(const GfxRenderer& r, const int font, const int x, const int w, const int y, const std::string& text,
              const bool ink, const EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
  r.drawText(font, x + (w - r.getTextWidth(font, text.c_str(), style)) / 2, y, text.c_str(), ink, style);
}
}  // namespace

void KaftTheme::layoutOptionPicker(const GfxRenderer& renderer, const OptionPickerSpec& spec,
                                   OptionPickerLayout& layout) const {
  layout = OptionPickerLayout();
  int t, rt, b, l;
  renderer.getOrientedViewableTRBL(&t, &rt, &b, &l);
  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  const int pad = D(renderer, 16);
  const int pillH = D(renderer, 40);  // 310x40: label centred, 11 design px above and below
  const int pillGap = D(renderer, 8);
  const int x = l + pad;
  const int width = W - l - rt - 2 * pad;
  // Popup-only path with short strings: wrapping again in draw is cheaper than plumbing it through.
  const Header head = wrapHeader(renderer, spec, width);

  const int block = blockHeight(renderer, head);
  const int message = messageHeight(renderer, head);
  int fixed = 2 * pad + b;  // sheet padding; the bottom inset keeps pills on the panel
  int groups = 1;           // the options
  if (block) {
    fixed += block;
    ++groups;
  }
  if (message) {
    fixed += message;
    ++groups;
  }
  fixed += (groups - 1) * pad;

  // Never taller than the screen below the status row.
  const int maxHeight = H - (D(renderer, 50) + BoardConfig::ACTIVE.headerOffsetY);
  const int rowsFit = (maxHeight - fixed + pillGap) / (pillH + pillGap);
  const int visible = std::clamp(rowsFit, 1, std::min(spec.optionCount, OPTION_PICKER_MAX_ROWS));
  const int height = fixed + visible * pillH + (visible - 1) * pillGap;
  const int top = H - height;
  layout.sheet = Rect(0, top, W, height);
  layout.visible = visible;
  int y = top + height - b - pad - (visible * pillH + (visible - 1) * pillGap);
  for (int i = 0; i < visible; ++i) {
    layout.option[i] = Rect(x, y, width, pillH);
    y += pillH + pillGap;
  }
}

void KaftTheme::drawOptionPicker(const GfxRenderer& renderer, const OptionPickerSpec& spec,
                                 const OptionPickerLayout& layout) const {
  StripTapTarget::clear();  // a tap above the sheet closes it
  int t, rt, b, l;
  renderer.getOrientedViewableTRBL(&t, &rt, &b, &l);
  const int W = renderer.getScreenWidth();
  const int pad = D(renderer, 16);
  const int radius = D(renderer, 8);
  const Rect& sheet = layout.sheet;

  renderer.fillRect(sheet.x, sheet.y, sheet.width, sheet.height, false);
  kaftGrayFill(renderer, sheet.x, sheet.y, sheet.width, std::max(1, D(renderer, 1)), KaftShade::INTERACTION_BORDER);

  const int x = l + pad;
  const int width = W - l - rt - 2 * pad;
  // Same wrap as layoutOptionPicker (popup-only, short strings).
  const Header head = wrapHeader(renderer, spec, width);
  int y = sheet.y + pad;
  for (const auto& line : head.title) {
    centered(renderer, TITLE_FONT, x, width, y, line, true, EpdFontFamily::BOLD);
    y += renderer.getLineHeight(TITLE_FONT);
  }
  for (const auto& line : head.subtitle) {
    centered(renderer, SUBTITLE_FONT, x, width, y, line, true);
#if CROSSPOINT_GRAY_UI
    renderer.tintGray(x, y, width, renderer.getLineHeight(SUBTITLE_FONT), SUBTITLE_LEVEL);
#endif
    y += renderer.getLineHeight(SUBTITLE_FONT);
  }
  if (!head.title.empty() || !head.subtitle.empty()) y += pad;
  for (const auto& line : head.message) {
    centered(renderer, BODY_FONT, x, width, y, line, true);
    y += renderer.getLineHeight(BODY_FONT);
  }

  const int labelWidth = width - 2 * D(renderer, 12);
  const int ring = D(renderer, 3);
  for (int row = 0; row < layout.visible; ++row) {
    const int index = spec.first + row;
    if (index >= spec.optionCount) break;
    const Rect& rc = layout.option[row];
    const bool current = index == spec.current;
    if (current) {
      kaftPlateLevel(renderer, rc, radius, true, true, KaftShade::SELECTED);
    } else if (spec.current < 0) {  // actions, not a choice
      kaftPlate(renderer, rc, radius, true, true, false);
    }
    const int textY = rc.y + (rc.height - renderer.getLineHeight(PILL_FONT)) / 2;
    if (isDeleteAction(spec.options[index])) {
      // 18 px icon, 4 px gap, label: centred as one group.
      const int icon = D(renderer, 18);
      const int gap = D(renderer, 4);
      const std::string label = renderer.truncatedText(PILL_FONT, spec.options[index].c_str(),
                                                       labelWidth - icon - gap, EpdFontFamily::BOLD);
      const int groupW = icon + gap + renderer.getTextWidth(PILL_FONT, label.c_str(), EpdFontFamily::BOLD);
      const int gx = rc.x + (rc.width - groupW) / 2;
      drawMaskArt(renderer, icon_k_trash, KAFT_ICON_SRC, gx, rc.y + (rc.height - icon) / 2, icon, true);
      renderer.drawText(PILL_FONT, gx + icon + gap, textY, label.c_str(), true, EpdFontFamily::BOLD);
    } else {
      const std::string label =
          renderer.truncatedText(PILL_FONT, spec.options[index].c_str(), labelWidth, EpdFontFamily::BOLD);
      centered(renderer, PILL_FONT, rc.x, rc.width, textY, label, true, EpdFontFamily::BOLD);
    }
    // The cursor rings the pill from outside, so it also shows on a gray one.
    if (index == spec.cursor) {
      renderer.drawRoundedRect(rc.x - ring, rc.y - ring, rc.width + 2 * ring, rc.height + 2 * ring, 2, radius + ring,
                               true);
    }
  }

  // Scroll thumb at the sheet's right edge, inside the side padding.
  if (layout.visible < spec.optionCount) {
    const int barW = D(renderer, 3);
    const int trackY = layout.option[0].y;
    const int trackH = layout.option[layout.visible - 1].y + layout.option[layout.visible - 1].height - trackY;
    const int barX = W - rt - (pad + barW) / 2;
    const int thumbH = std::max(barW, trackH * layout.visible / spec.optionCount);
    const int thumbY = trackY + (trackH - thumbH) * spec.first / (spec.optionCount - layout.visible);
#if CROSSPOINT_GRAY_UI
    if (renderer.isGrayFrame()) {
      renderer.fillRoundedRect(barX, trackY, barW, trackH, barW / 2, Color::LightGray);
      renderer.fillRoundedRect(barX, thumbY, barW, thumbH, barW / 2, Color::DarkGray);
      return;
    }
#endif
    renderer.fillRect(barX, thumbY, barW, thumbH, true);
  }
}
