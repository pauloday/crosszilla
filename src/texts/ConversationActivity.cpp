#include "ConversationActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cmath>

#include "components/StatusLine.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/ShortDate.h"

namespace {
constexpr size_t TEXT_MAX = 1000;
constexpr auto BOLD = EpdFontFamily::BOLD;

// Design px.
constexpr int SIDE = 16;
constexpr int ENTRY = 54;  // the band of the typed text, under a dotted line
constexpr int ENTRY_LINE = 48;
constexpr int GAP = 8;      // between two messages
constexpr int PAD_X = 14;   // in a bubble
constexpr int PAD_Y = 8;
constexpr int LINE = 22;
constexpr int NOTE = 20;    // a line of small text over or under a bubble
constexpr int DAY = 26;
constexpr int RADIUS = 12;
constexpr int BUBBLE = 262;  // at most this wide
constexpr int PARTS_MAX = 256;  // of a message
constexpr int LAST_PART = PARTS_MAX - 1;
constexpr int STROKE = 2;
constexpr int DOTS = 4;     // from one dot of an outline to the next

// Messages of others have a dotted outline, one's own a solid one.
void drawOutline(const GfxRenderer& r, const Rect& box, const bool dotted) {
  const auto D = [&r](const int px) { return designToLogical(r, px); };
  const int radius = std::min(D(RADIUS), box.height / 2);
  if (!dotted) {
    r.drawRoundedRect(box.x, box.y, box.width, box.height, D(STROKE), radius, true);
    return;
  }
  // Along the outline, at equal steps.
  const int dot = D(1);
  const float w = static_cast<float>(box.width - dot - 2 * radius);
  const float h = static_cast<float>(box.height - dot - 2 * radius);
  const float arc = static_cast<float>(M_PI) * radius / 2;
  const float around = 2 * (w + h) + 4 * arc;
  const int count = std::max(8, static_cast<int>(around / D(DOTS)));
  const float side[4] = {w, h, w, h};
  // The middles of the four corners, clockwise from the one at the top right.
  const float cx[4] = {box.x + radius + w, box.x + radius + w, static_cast<float>(box.x + radius),
                       static_cast<float>(box.x + radius)};
  const float cy[4] = {static_cast<float>(box.y + radius), box.y + radius + h, box.y + radius + h,
                       static_cast<float>(box.y + radius)};
  constexpr int DX[4] = {1, 0, -1, 0};
  constexpr int DY[4] = {0, 1, 0, -1};
  for (int i = 0; i < count; ++i) {
    float at = around * i / count;
    for (int s = 0; s < 4; ++s) {
      if (at < side[s]) {
        // The side before corner s, which ends above, right of, below or left of its middle.
        const float x = cx[s] - DX[s] * (side[s] - at) + DY[s] * radius;
        const float y = cy[s] - DY[s] * (side[s] - at) - DX[s] * radius;
        r.fillRect(static_cast<int>(lroundf(x)), static_cast<int>(lroundf(y)), dot, dot, true);
        break;
      }
      at -= side[s];
      if (at < arc) {
        const float angle = at / radius + static_cast<float>(M_PI_2) * (s - 1);
        r.fillRect(static_cast<int>(lroundf(cx[s] + cosf(angle) * radius)),
                   static_cast<int>(lroundf(cy[s] + sinf(angle) * radius)), dot, dot, true);
        break;
      }
      at -= arc;
    }
  }
}
}  // namespace

ConversationActivity::ConversationActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, TextStore& store,
                                           std::string name)
    : WritingActivity("Conversation", renderer, mappedInput, TEXT_MAX), store_(store), name_(std::move(name)) {}

void ConversationActivity::onEnter() {
  WritingActivity::onEnter();
  RenderLock lock(*this);
  store_.markRead(name_);
  setPlaceholder(tr(STR_TEXTS_WRITE));
}

KeyboardEntryActivity::Entry ConversationActivity::entry() const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const Rect area = contentArea();
  return Entry{Rect(area.x + D(SIDE), area.y + area.height - D(ENTRY), area.width - 2 * D(SIDE), D(ENTRY_LINE))};
}

bool ConversationActivity::isGroup() const {
  const auto* conversation = store_.find(name_);
  return conversation && std::any_of(conversation->messages.begin(), conversation->messages.end(),
                                     [this](const auto& m) { return !m.mine() && m.from != name_; });
}

ConversationActivity::Block ConversationActivity::block(const std::vector<TextStore::Message>& messages,
                                                        const int index, const int part, const int width,
                                                        const int maxHeight) const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  Block out;
  out.message = &messages[index];
  const int bare = 2 * D(PAD_Y) + D(GAP);
  // On a landscape screen there may be no room for these.
  const bool roomy = maxHeight >= bare + D(DAY) + D(NOTE) + 2 * D(LINE);
  if (roomy && isGroup() && !out.message->mine() && (index == 0 || messages[index - 1].from != out.message->from)) {
    out.above = out.message->from;
  }
  if (out.message->waiting) out.below = tr(STR_TEXTS_NOT_SENT);
  const std::string day = shortdate::heading(out.message->date);
  if (roomy && (index == 0 || shortdate::heading(messages[index - 1].date) != day)) out.day = day;
  const auto extra = [&] {
    return bare + (out.day.empty() ? 0 : D(DAY)) + (out.above.empty() ? 0 : D(NOTE)) +
           (out.below.empty() ? 0 : D(NOTE));
  };
  const int most = std::max(1, (maxHeight - extra()) / D(LINE));
  out.lines = renderer.wrappedText(UI_10_FONT_ID, out.message->text.c_str(),
                                   std::min(D(BUBBLE), width) - 2 * D(PAD_X), most * PARTS_MAX);
  const int parts = std::max(1, (static_cast<int>(out.lines.size()) + most - 1) / most);
  out.part = std::min(part, parts - 1);
  if (parts > 1) {
    const auto from = out.lines.begin() + out.part * most;
    out.lines = std::vector<std::string>(from, out.part + 1 < parts ? from + most : out.lines.end());
  }
  if (out.part > 0) {
    out.day.clear();
    out.above.clear();
  }
  if (out.part + 1 < parts) out.below.clear();
  for (const std::string& line : out.lines) {
    out.width = std::max(out.width, renderer.getTextWidth(UI_10_FONT_ID, line.c_str()));
  }
  out.width += 2 * D(PAD_X);
  out.height = extra() + static_cast<int>(out.lines.size()) * D(LINE);
  return out;
}

void ConversationActivity::drawBlock(const Block& block, const Rect& area, int y) const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  if (!block.day.empty()) {
    renderer.drawText(SMALL_FONT_ID,
                      area.x + (area.width - renderer.getTextWidth(SMALL_FONT_ID, block.day.c_str(), BOLD)) / 2,
                      y + (D(DAY) - D(GAP) / 2 - renderer.getLineHeight(SMALL_FONT_ID)) / 2, block.day.c_str(), true,
                      BOLD);
    y += D(DAY);
  }
  if (!block.above.empty()) {
    renderer.drawText(SMALL_FONT_ID, area.x + D(PAD_X), y, block.above.c_str(), true, BOLD);
    y += D(NOTE);
  }
  const bool mine = block.message->mine();
  const Rect box(mine ? area.x + area.width - block.width : area.x, y, block.width,
                 2 * D(PAD_Y) + static_cast<int>(block.lines.size()) * D(LINE));
  drawOutline(renderer, box, !mine);
  const int lead = (D(LINE) - renderer.getLineHeight(UI_10_FONT_ID)) / 2;
  for (size_t i = 0; i < block.lines.size(); ++i) {
    renderer.drawText(UI_10_FONT_ID, box.x + D(PAD_X), box.y + D(PAD_Y) + static_cast<int>(i) * D(LINE) + lead,
                      block.lines[i].c_str());
  }
  if (block.below.empty()) return;
  renderer.drawText(SMALL_FONT_ID,
                    area.x + area.width - D(PAD_X) / 2 - renderer.getTextWidth(SMALL_FONT_ID, block.below.c_str()),
                    box.y + box.height + D(2), block.below.c_str());
}

void ConversationActivity::drawContent(const Rect& area) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int bottom = area.y + area.height - D(ENTRY) - D(4);
  themeDottedHLine(renderer, area.x, bottom, area.width, D(1));
  const auto* conversation = store_.find(name_);
  if (!conversation) return;
  const auto& messages = conversation->messages;
  const Rect list(area.x + D(SIDE), area.y + D(GAP) + D(2), area.width - 2 * D(SIDE), bottom - area.y - D(GAP) - D(2));
  int index = last_ < 0 ? static_cast<int>(messages.size()) - 1 : last_ / PARTS_MAX;
  int part = last_ < 0 ? LAST_PART : last_ % PARTS_MAX;
  std::vector<Block> blocks;
  int height = 0;
  while (index >= 0) {
    Block one = block(messages, index, part, list.width, list.height);
    if (!blocks.empty() && height + one.height > list.height) break;
    height += one.height;
    first_ = index * PARTS_MAX + one.part;
    part = one.part > 0 ? one.part - 1 : LAST_PART;
    if (one.part == 0) --index;
    blocks.push_back(std::move(one));
  }
  int y = list.y;
  for (auto one = blocks.rbegin(); one != blocks.rend(); ++one) {
    drawBlock(*one, list, y);
    y += one->height;
  }
}

void ConversationActivity::turn(const int pages) {
  {
    RenderLock lock(*this);
    if (pages < 0) {
      if (first_ <= 0) return;
      newerEnds_.push_back(last_);
      last_ = first_ - 1;
    } else {
      if (newerEnds_.empty()) return;
      last_ = newerEnds_.back();
      newerEnds_.pop_back();
    }
  }
  requestWholeFrame();
}

// More or less fits now: back to the newest.
void ConversationActivity::onKeysMoved() {
  RenderLock lock(*this);
  newerEnds_.clear();
  last_ = -1;
}

void ConversationActivity::onDone() {
  if (typed().find_first_not_of(' ') == std::string::npos) {
    openKeys(false);
    return;
  }
  bool ok;
  {
    RenderLock lock(*this);
    ok = store_.write(name_, typed());
    newerEnds_.clear();
    last_ = -1;
  }
  if (ok) {
    setTyped({});
  } else {
    statusline::set(tr(STR_SD_CARD_ERROR), statusline::Tone::Note, statusline::NOTE_MS);
  }
  requestWholeFrame();
}
