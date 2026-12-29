#include "ClipSelectionActivity.h"

#include <Arduino.h>
#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <HalMemory.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <climits>
#include <cstdlib>

#include "ClippingStore.h"
#include "CrossPointSettings.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/ActivityResult.h"
#include "clippings/ClippingText.h"
#include "clippings/SelectionGeometry.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/DictionaryRegistry.h"
#include "util/WordSelectionInput.h"

using Input = WordSelectionInput;

namespace {

constexpr int TOUCH_DRAG_MOVEMENT_PX = 4;
constexpr unsigned long TOUCH_PAGE_ADVANCE_HOLD_MS = 1000;
constexpr int TOUCH_PAGE_END_DWELL_SLOP_PX = 8;
constexpr ClippingResult::Action SELECTION_ACTIONS[] = {ClippingResult::Action::Lookup, ClippingResult::Action::Clip,
                                                        ClippingResult::Action::Bookmark};

// The black goes this far beyond the words at both ends of a line.
int highlightPad(const GfxRenderer& renderer) { return designToLogical(renderer, 2); }

const char* cleanWordStart(const char* text) {
  if (!text) return "";
  if (clippingText::hasEmSpacePrefix(text)) text += 3;
  while (*text != '\0' && (*text == ' ' || *text == '\r' || *text == '\n' || *text == '\t' ||
                           (static_cast<uint8_t>(text[0]) == 0xC2 && static_cast<uint8_t>(text[1]) == 0xA0))) {
    text += static_cast<uint8_t>(text[0]) == 0xC2 ? 2 : 1;
  }
  return text;
}

}  // namespace

ClipSelectionActivity::ClipSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                             std::vector<std::unique_ptr<Page>> pages, const int marginLeft,
                                             const int marginTop, const int initialX, const int initialY,
                                             const Mode mode)
    : Activity("ClipSelection", renderer, mappedInput),
      pages(std::move(pages)),
      marginLeft(marginLeft),
      marginTop(marginTop),
      initialX(initialX),
      initialY(initialY),
      mode(mode) {}

ClipSelectionActivity::ClipSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                             std::span<const std::unique_ptr<Page>> borrowedPages, const int marginLeft,
                                             const int marginTop, const Selection selection, const int initialX,
                                             const int initialY)
    : Activity("ClipSelection", renderer, mappedInput),
      borrowedPages(borrowedPages),
      initialSelection(selection),
      marginLeft(marginLeft),
      marginTop(marginTop),
      initialX(initialX),
      initialY(initialY),
      mode(Mode::DefinitionLookup) {}

void ClipSelectionActivity::onEnter() {
  Activity::onEnter();
  std::string dictionaryPath;
  lookupAvailable = nameLookup || mode == Mode::DefinitionLookup ||
                    DictionaryRegistry::resolveBasePath(SETTINGS.dictionaryName, dictionaryPath);
  fontId = SETTINGS.getReaderFontId();
  lineHeight = renderer.getLineHeight(fontId);
  const bool extracted = extractWords();
  if (!extracted && mode == Mode::DefinitionLookup) {
    static constexpr StrId OPTIONS[] = {StrId::STR_BACK};
    actionPopup.show(StrId::STR_DICT_LOW_MEMORY, OPTIONS, 1, 0, [this](int) { cancel(); });
    requestUpdate();
    return;
  }
  if (!extracted || wordCount == 0) {
    if (wordCount == 0) LOG_ERR("CLIP", "No selectable words on current page");
    cancel();
    return;
  }
  uint16_t firstPageRows = 0;
  for (size_t i = 0; i < wordCount; ++i) {
    const WordBox& word = words[i];
    if (word.pageOffset != 0) break;
    firstPageRows = std::max<uint16_t>(firstPageRows, static_cast<uint16_t>(word.row + 1));
  }
  const int middle = closestInRow(firstPageRows / 2, renderer.getScreenWidth() / 2);
  if (middle >= 0) selected = middle;
  if (initialSelection.valid) {
    for (size_t i = 0; i < wordCount; ++i) {
      const auto& word = words[i];
      // The definition viewer shows the whole range; otherwise (restoring after a lookup) only place the cursor and
      // leave rangeStart unset so the user can freely pick a new word.
      if (mode == Mode::DefinitionLookup && word.sourcePage == initialSelection.firstPage &&
          word.pageWordIndex == initialSelection.firstWord)
        rangeStart = static_cast<int>(i);
      if (word.sourcePage == initialSelection.lastPage && word.pageWordIndex == initialSelection.lastWord)
        selected = static_cast<int>(i);
    }
  }
  currentPageOffset = words[selected].pageOffset;
  if (initialX >= 0) {
    const int hit = wordAt(initialX, initialY);
    if (hit < 0) {
      cancel();
      return;
    }
    selected = rangeStart = hit;
    ignoreInitialTouch = true;
  }
  requestUpdate();
}

void ClipSelectionActivity::saveState(const JsonObject state) const {
  if (wordCount == 0) return;
  const auto add = [this, state](const char* name, const int index) {
    if (index < 0 || index >= static_cast<int>(wordCount)) return;
    const JsonArray word = state[name].to<JsonArray>();
    word.add(words[index].sourcePage);
    word.add(words[index].pageWordIndex);
  };
  add("word", selected);
  add("from", rangeStart);
  state["page"] = currentPageOffset;
}

bool ClipSelectionActivity::restoreState(const JsonObjectConst state) {
  if (wordCount == 0) return true;
  RenderLock lock;
  const auto find = [this](const JsonArrayConst word) {
    for (size_t i = 0; !word.isNull() && i < wordCount; ++i) {
      if (words[i].sourcePage == (word[0] | -1) && words[i].pageWordIndex == (word[1] | -1)) return static_cast<int>(i);
    }
    return -1;
  };
  const int word = find(state["word"]);
  if (word < 0) return true;
  selected = word;
  rangeStart = find(state["from"]);
  currentPageOffset = std::min<int>(state["page"] | 0, static_cast<int>(pageCount()) - 1);
  return true;
}

bool ClipSelectionActivity::extractWords() {
  wordCount = 0;
  size_t capacity = 0;
  if (mode == Mode::DefinitionLookup) {
    for (size_t i = 0; i < pageCount(); ++i) {
      for (const auto& element : pageAt(i).elements) {
        if (element->getTag() == TAG_PageLine) {
          const auto* block = static_cast<const PageLine&>(*element).getBlock();
          if (block && block->valid()) capacity += block->wordCount();
        }
      }
    }
    const size_t bytes = capacity * sizeof(WordBox);
    const auto heap = HalMemory::getDefaultHeap();
    if (capacity > UINT16_MAX || heap.largestBlockBytes < bytes || heap.freeBytes < bytes + 8192) {
      LOG_ERR("DICT", "Low heap for selection (%u bytes)", static_cast<unsigned>(bytes));
      return false;
    }
  } else if (pageCount() > 0) {
    size_t firstPageWords = 0;
    for (const auto& element : pageAt(0).elements) {
      if (element->getTag() == TAG_PageLine) {
        const auto* block = static_cast<const PageLine&>(*element).getBlock();
        if (block && block->valid()) firstPageWords += block->wordCount();
      }
    }
    capacity = std::min<size_t>(UINT16_MAX, std::max<size_t>(MAX_SELECTABLE_WORDS, firstPageWords + 10));
  }
  words = makeUniqueNoThrow<WordBox[]>(capacity);
  if (!words) {
    LOG_ERR("CLIP", "OOM: selection words (%u bytes)", static_cast<unsigned>(capacity * sizeof(WordBox)));
    return false;
  }
  rowCount = 0;
  const bool needsFontPrewarm = renderer.isSdCardFont(fontId);
  bool paragraphStartPending = false;

  for (size_t pageOffset = 0; pageOffset < pageCount(); ++pageOffset) {
    uint16_t pageWordIndex = 0;
    uint8_t pageStep = 0;
    for (const auto& element : pageAt(pageOffset).elements) {
      if (element->getTag() != TAG_PageLine) continue;
      if (pageStep != element->pageStep) {
        pageStep = element->pageStep;
        pageWordIndex = 0;
      }
      const auto& line = static_cast<const PageLine&>(*element);
      const auto& block = line.getBlock();
      if (!block || !block->valid()) continue;

      if (needsFontPrewarm && block->wordCount() != 0) {
        uint8_t styleMask = 0;
        for (uint16_t i = 0; i < block->wordCount(); ++i) {
          styleMask |= static_cast<uint8_t>(1U << (static_cast<uint8_t>(block->wordStyle(i)) & 0x03));
        }
        // Borrow the line's packed words to prepare advances before measuring, without copying or truncating text.
        const char* text = block->wordText(0);
        const uint16_t lastWord = block->wordCount() - 1;
        const size_t textLength = block->wordText(lastWord) + block->wordTextLen(lastWord) + 1 - text;
        renderer.ensureSdCardFontReady(fontId, &text, &textLength, 1, false, false, styleMask);
      }

      const size_t lineStart = wordCount;
      const bool isRtl = block->getBlockStyle().isRtl;
      const int8_t characterSpacing = block->getBlockStyle().characterSpacing;
      const size_t remaining = capacity - lineStart;
      size_t rtlWordCount = 0;
      const int lineFont = TextBlock::renderFontId(renderer, block->blockFontId(fontId), fontId);
      const int rubyShift = block->getRubyShift(renderer.getFontAscenderSize(lineFont));
      for (uint16_t i = 0; i < block->wordCount(); ++i) {
        if (block->wordStartsParagraph(i)) paragraphStartPending = true;
        const char* text = block->wordText(i);
        if (!clippingText::hasVisibleText(text)) continue;

        const auto style = static_cast<EpdFontFamily::Style>(block->wordStyle(i) & ~EpdFontFamily::UNDERLINE);
        const int wordFont = TextBlock::renderFontId(renderer, block->wordFontId(i, fontId), fontId);
        int width = renderer.getTextAdvanceX(wordFont, block->laidOutWord(i), style, characterSpacing);
        if (width <= 0) continue;
        if (i + 1 < block->wordCount() && block->wordXpos(i + 1) > block->wordXpos(i)) {
          width = std::min(width, static_cast<int>(block->wordXpos(i + 1) - block->wordXpos(i)));
        }

        if (line.hidden) {
          ++pageWordIndex;
          continue;
        }
        if (!isRtl && wordCount == capacity) break;

        WordBox& word = isRtl ? words[lineStart + (rtlWordCount < remaining ? rtlWordCount : rtlWordCount % remaining)]
                              : words[wordCount++];
        word.x = static_cast<int16_t>(marginLeft + line.xPos + block->wordXpos(i));
        word.y = static_cast<int16_t>(marginTop + line.yPos + rubyShift + block->wordYOffset(renderer, fontId, i));
        word.width = static_cast<int16_t>(width);
        word.height = static_cast<int16_t>(renderer.getLineHeight(wordFont));
        word.row = rowCount;
        word.pageOffset = static_cast<uint8_t>(pageOffset);
        word.sourcePage = mode == Mode::DefinitionLookup ? static_cast<uint8_t>(pageOffset) : pageStep;
        word.pageWordIndex = pageWordIndex++;
        word.startOffset = block->wordSourceRange(i).start;
        word.endOffset = block->wordSourceRange(i).end;
        word.text = text;
        word.paragraphStart = false;
        word.isRtl = isRtl;
        word.discretionaryHyphen = block->wordHasDiscretionaryHyphen(i);
        if (isRtl) ++rtlWordCount;
      }
      if (isRtl) {
        const size_t stored = std::min(remaining, rtlWordCount);
        wordCount = lineStart + stored;
        if (rtlWordCount > remaining) {
          std::rotate(words.get() + lineStart, words.get() + lineStart + rtlWordCount % remaining,
                      words.get() + wordCount);
        }
        std::reverse(words.get() + lineStart, words.get() + wordCount);
      }
      if (wordCount > lineStart && paragraphStartPending) {
        // Whitespace-only tokens are skipped; keep their boundary on the first selectable logical word.
        const auto first =
            std::min_element(words.get() + lineStart, words.get() + wordCount,
                             [](const WordBox& a, const WordBox& b) { return a.startOffset < b.startOffset; });
        first->paragraphStart = true;
        paragraphStartPending = false;
      }
      if (wordCount != lineStart) ++rowCount;
      if (wordCount == capacity) {
        if (mode != Mode::DefinitionLookup) {
          LOG_ERR("CLIP", "Selectable word cap hit (%u); multi-page selection was truncated",
                  static_cast<unsigned>(capacity));
        }
        break;
      }
    }
    if (wordCount == capacity) break;
  }

  return true;
}

int ClipSelectionActivity::closestInRow(const uint16_t row, const int centerX) const {
  int best = -1;
  int bestDistance = INT_MAX;
  for (int i = 0; i < static_cast<int>(wordCount); ++i) {
    if (words[i].row != row) continue;
    const int distance = std::abs(words[i].x + words[i].width / 2 - centerX);
    if (distance < bestDistance) {
      bestDistance = distance;
      best = i;
    }
  }
  return best;
}

int ClipSelectionActivity::wordAt(const int x, int y) const {
  y -= textOffset();
  constexpr int SLOP = 4;
  for (int i = 0; i < static_cast<int>(wordCount); ++i) {
    const WordBox& word = words[i];
    if (word.pageOffset != currentPageOffset) continue;
    if (x >= word.x - SLOP && x < word.x + word.width + SLOP && y >= word.y - SLOP && y < word.y + word.height + SLOP) {
      return i;
    }
  }
  return -1;
}

int ClipSelectionActivity::dragWordAt(const int x, int y) const {
  y -= textOffset();
  int best = -1;
  Rect nearest{};
  for (int i = 0; i < static_cast<int>(wordCount); ++i) {
    const WordBox& word = words[i];
    if (word.pageOffset != currentPageOffset) continue;
    const Rect candidate{word.x, word.y, word.width, word.height};
    if (best < 0 || selectionGeometry::nearerWord(candidate, nearest, x, y)) {
      nearest = candidate;
      best = i;
    }
  }
  return best;
}

bool ClipSelectionActivity::selectionContains(const int x, const int y) const {
  const int offset = textOffset();
  const WordBox* previous = nullptr;
  for (int i = std::min(rangeStart, selected); i <= std::max(rangeStart, selected); ++i) {
    const WordBox& word = words[i];
    if (word.pageOffset != currentPageOffset) continue;
    int left = word.x;
    int right = word.x + word.width;
    if (previous && previous->row == word.row) {
      left = std::min(left, static_cast<int>(previous->x));
      right = std::max(right, previous->x + previous->width);
    }
    if (selectionGeometry::contains(Rect{left, word.y + offset, right - left, word.height}, x, y)) return true;
    previous = &word;
  }
  return false;
}

int ClipSelectionActivity::nextPageStartIndexForTouchDrag() const {
  if (!touchDragHasMoved || rangeStart < 0 || selected < rangeStart) return -1;

  const uint8_t currentPage = words[selected].pageOffset;
  for (int i = selected + 1; i < static_cast<int>(wordCount); ++i) {
    if (words[i].pageOffset > currentPage) return i;
  }
  return -1;
}

bool ClipSelectionActivity::isWithinCurrentPageEndDwellSlop(const int x, const int y) const {
  if (selected < 0 || selected >= static_cast<int>(wordCount)) return false;
  const Rect safe = UITheme::getContentArea(renderer);
  if (selectionGeometry::atBottomEdge(safe, lineHeight, x, y)) return true;
  if (selected + 1 < static_cast<int>(wordCount) && words[selected + 1].pageOffset == currentPageOffset) return false;
  const WordBox& word = words[selected];
  const int wordY = word.y + textOffset();
  return word.pageOffset == currentPageOffset && x >= word.x - TOUCH_PAGE_END_DWELL_SLOP_PX &&
         x < word.x + word.width + TOUCH_PAGE_END_DWELL_SLOP_PX && y >= wordY - TOUCH_PAGE_END_DWELL_SLOP_PX &&
         y < wordY + word.height + TOUCH_PAGE_END_DWELL_SLOP_PX;
}

void ClipSelectionActivity::moveVertical(const int direction) {
  const int targetRow = static_cast<int>(words[selected].row) + direction;
  if (targetRow < 0 || targetRow >= rowCount) return;
  const int next = closestInRow(static_cast<uint16_t>(targetRow), words[selected].x + words[selected].width / 2);
  if (next >= 0 && next != selected) {
    selectIndex(next);
  }
}

void ClipSelectionActivity::selectIndex(const int index) {
  if (index < 0 || index >= static_cast<int>(wordCount) || index == selected) return;
  selected = index;
  currentPageOffset = words[selected].pageOffset;
  requestUpdate();
}

void ClipSelectionActivity::moveToPage(const int pageOffset) {
  if (pageOffset < 0 || pageOffset >= static_cast<int>(pageCount()) || pageOffset == currentPageOffset) return;
  for (int i = 0; i < static_cast<int>(wordCount); ++i) {
    if (words[i].pageOffset == pageOffset) {
      selectIndex(i);
      return;
    }
  }
}

bool ClipSelectionActivity::buildSelectedText(const int first, const int last, std::string& text) const {
  text.clear();
  text.reserve(CLIPPING_TEXT_MAX);
  const size_t count = last - first + 1;
  auto order = makeUniqueNoThrow<uint16_t[]>(count);
  if (!order) {
    LOG_ERR("CLIP", "OOM: selection export order");
    return false;
  }
  bool allSourcesKnown = true;
  for (size_t i = 0; i < count; ++i) {
    order[i] = static_cast<uint16_t>(first + i);
    allSourcesKnown &= words[order[i]].startOffset != UINT32_MAX && words[order[i]].endOffset != UINT32_MAX;
  }
  // Keep navigation in visual order and export in logical source order.
  if (allSourcesKnown) {
    std::sort(order.get(), order.get() + count, [this](const uint16_t a, const uint16_t b) {
      if (words[a].startOffset == words[b].startOffset) return a < b;
      return words[a].startOffset < words[b].startOffset;
    });
  }
  for (size_t i = 0; i < count; ++i) {
    const WordBox& current = words[order[i]];
    const char* word = cleanWordStart(current.text);
    char separator = '\0';
    if (i > 0) {
      const WordBox& previous = words[order[i - 1]];
      const bool sourceKnown = previous.endOffset != UINT32_MAX && current.startOffset != UINT32_MAX;
      const bool separated = sourceKnown ? current.startOffset > previous.endOffset
                                         : current.row != previous.row || current.x > previous.x + previous.width + 2;
      if (current.paragraphStart) {
        separator = '\n';
      } else if (separated) {
        separator = ' ';
      }
    }
    if (!clippingText::append(text, word, separator, CLIPPING_TEXT_MAX, current.discretionaryHyphen)) {
      return false;
    }
  }
  return true;
}

void ClipSelectionActivity::confirmSelection(const ClippingResult::Action action) {
  if (rangeStart < 0) {
    rangeStart = selected;
    requestUpdate();
    return;
  }

  const int first = std::min(rangeStart, selected);
  const int last = std::max(rangeStart, selected);
  ClippingResult result;
  result.action = action;
  const auto heap = HalMemory::getDefaultHeap();
  // reserve() aborts on OOM; leave room for the sort order and error popup too.
  const size_t requiredHeap = CLIPPING_TEXT_MAX + 1 + (last - first + 1) * sizeof(uint16_t) + 1024;
  const bool lowMemory = heap.largestBlockBytes < CLIPPING_TEXT_MAX + 1 || heap.freeBytes < requiredHeap;
  if (lowMemory || !buildSelectedText(first, last, result.text)) {
    static constexpr StrId OPTIONS[] = {StrId::STR_BACK};
    actionPopup.show(lowMemory ? StrId::STR_MEMORY_ERROR : StrId::STR_CLIPPING_TOO_LONG, OPTIONS, 1, 0, [](int) {});
    requestUpdate();
    return;
  }
  result.startPageOffset = words[first].sourcePage;
  result.endPageOffset = words[last].sourcePage;
  result.startWordIndex = words[first].pageWordIndex;
  result.endWordIndex = words[last].pageWordIndex;
  result.wordCount = static_cast<uint16_t>(last - first + 1);
  result.cursorAtStart = selected < rangeStart;
  result.startOffset = UINT32_MAX;
  result.endOffset = 0;
  for (int i = first; i <= last; ++i) {
    if (words[i].startOffset == UINT32_MAX || words[i].endOffset == UINT32_MAX) {
      result.startOffset = result.endOffset = UINT32_MAX;
      break;
    }
    result.startOffset = std::min(result.startOffset, words[i].startOffset);
    result.endOffset = std::max(result.endOffset, words[i].endOffset);
  }
  setResult(std::move(result));
  finish();
}

void ClipSelectionActivity::cancel() {
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}

bool ClipSelectionActivity::handleHomeGesture() {
  cancel();
  return true;
}

void ClipSelectionActivity::loopButtons() {
  const uint8_t buttons = selectionInput.pollButtons(mappedInput, millis());
  if (buttons) {
    if (pendingButtonCount < pendingButtons.size()) {
      pendingButtons[pendingButtonCount++] = buttons;
    } else {
      LOG_ERR("CLIP", "Selection button queue full");
    }
  }

  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return;
  size_t processed = 0;
  while (processed < pendingButtonCount) {
    if (handleButtons(pendingButtons[processed++])) break;
  }
  std::move(pendingButtons.begin() + processed, pendingButtons.begin() + pendingButtonCount, pendingButtons.begin());
  pendingButtonCount -= processed;
}

void ClipSelectionActivity::loop() {
  if (wordCount == 0 && !actionPopup.isActive()) {
    cancel();
    return;
  }
  if (!mappedInput.hasTouch()) {
    loopButtons();
    return;
  }

  RenderLock lock;
  if (actionPopup.handleInput(mappedInput, [this] { requestUpdate(); })) return;

  int touchX = 0;
  int touchY = 0;
  if (ignoreInitialTouch) {
    if (!mappedInput.isScreenTouchHeld(touchX, touchY)) ignoreInitialTouch = false;
    return;
  }
  if (!touchDragSelecting && mappedInput.wasScreenTapped(touchX, touchY)) {
    if (rangeStart >= 0) {
      const int action = actionAt(touchX, touchY);
      if (action >= 0) {
        haptic_feedback::touchAction();
        confirmSelection(actionFor(action));
        return;
      }
      if (toolbarContains(touchX, touchY)) return;
      const int first = std::min(rangeStart, selected);
      const int last = std::max(rangeStart, selected);
      const bool onStart = words[first].pageOffset == currentPageOffset &&
                           selectionGeometry::contains(handleRect(first, true), touchX, touchY);
      const bool onEnd = words[last].pageOffset == currentPageOffset &&
                         selectionGeometry::contains(handleRect(last, false), touchX, touchY);
      if (!onStart && !onEnd && !selectionContains(touchX, touchY)) cancel();
    } else {
      const int hit = wordAt(touchX, touchY);
      if (hit < 0) {
        cancel();
      } else {
        selected = rangeStart = hit;
        requestUpdate();
      }
    }
    return;
  }
  if (touchDragSelecting) {
    if (mappedInput.isScreenTouchHeld(touchX, touchY)) {
      const int deltaX = touchX - touchDragStartX;
      const int deltaY = touchY - touchDragStartY;
      touchDragHasMoved = touchDragHasMoved || deltaX >= TOUCH_DRAG_MOVEMENT_PX || deltaX <= -TOUCH_DRAG_MOVEMENT_PX ||
                          deltaY >= TOUCH_DRAG_MOVEMENT_PX || deltaY <= -TOUCH_DRAG_MOVEMENT_PX;

      const int hit = dragWordAt(touchX + dragOffsetX, touchY + dragOffsetY);
      if (hit >= 0) {
        selectIndex(hit);
      }

      // Hold at the bottom edge or on the final word to extend onto the next page.
      const int nextPageStart = nextPageStartIndexForTouchDrag();
      if (nextPageStart >= 0 && (isWithinCurrentPageEndDwellSlop(touchX, touchY) ||
                                 isWithinCurrentPageEndDwellSlop(touchX + dragOffsetX, touchY + dragOffsetY))) {
        const unsigned long now = millis();
        if (touchDragPageEndIndex != nextPageStart) {
          touchDragPageEndIndex = nextPageStart;
          touchDragPageEndHeldSince = now;
        } else if (now - touchDragPageEndHeldSince >= TOUCH_PAGE_ADVANCE_HOLD_MS) {
          touchDragPageEndIndex = -1;
          selectIndex(nextPageStart);
          dragOffsetX = dragOffsetY = 0;
        }
      } else {
        touchDragPageEndIndex = -1;
      }
      return;
    }
    touchDragSelecting = false;
    touchDragHasMoved = false;
    touchDragPageEndIndex = -1;
    requestUpdate();
    return;
  } else if (mappedInput.wasScreenTouchPressed(touchX, touchY)) {
    if (rangeStart >= 0) {
      const int first = std::min(rangeStart, selected);
      const int last = std::max(rangeStart, selected);
      for (int endpoint = 0; endpoint < 2; ++endpoint) {
        const int index = endpoint == 0 ? first : last;
        if (words[index].pageOffset != currentPageOffset) continue;
        const Rect handle = handleRect(index, endpoint == 0);
        if (touchX < handle.x || touchX >= handle.x + handle.width || touchY < handle.y ||
            touchY >= handle.y + handle.height)
          continue;
        selected = index;
        rangeStart = endpoint == 0 ? last : first;
        dragOffsetX = words[index].x + words[index].width / 2 - touchX;
        dragOffsetY = words[index].y + textOffset() + words[index].height / 2 - touchY;
        touchDragSelecting = true;
        touchDragHasMoved = false;
        touchDragStartX = touchX;
        touchDragStartY = touchY;
        touchDragPageEndIndex = -1;
        return;
      }
      if (actionAt(touchX, touchY) >= 0) return;
      return;
    }
    const int hit = wordAt(touchX, touchY);
    if (hit >= 0) {
      selected = rangeStart = hit;
      dragOffsetX = 0;
      dragOffsetY = 0;
      touchDragSelecting = true;
      touchDragHasMoved = false;
      touchDragStartX = touchX;
      touchDragStartY = touchY;
      touchDragPageEndIndex = -1;
      requestUpdate();
    }
    return;
  }

  const uint8_t buttons = Input::buttonEdges(mappedInput);
  if (buttons & (Input::INPUT_BACK | Input::INPUT_CONFIRM)) {
    handleButtons(buttons);
    return;
  }

  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Left || swipe == MappedInputManager::SwipeDir::Up) {
    moveToPage(static_cast<int>(currentPageOffset) + 1);
    return;
  }
  if (swipe == MappedInputManager::SwipeDir::Right || swipe == MappedInputManager::SwipeDir::Down) {
    moveToPage(static_cast<int>(currentPageOffset) - 1);
    return;
  }

  handleButtons(buttons);
}

bool ClipSelectionActivity::handleButtons(const uint8_t buttons) {
  if (actionPopup.handleButtons(buttons & Input::INPUT_PREVIOUS, buttons & Input::INPUT_NEXT,
                                buttons & Input::INPUT_CONFIRM, buttons & Input::INPUT_BACK,
                                [this] { requestUpdate(); }))
    return true;

  if (buttons & Input::INPUT_BACK) {
    if (rangeStart >= 0 && mode != Mode::DefinitionLookup) {
      rangeStart = -1;
      requestUpdate();
    } else {
      cancel();
    }
    return true;
  }

  if (buttons & Input::INPUT_CONFIRM) {
    confirmSelection(isLookup() ? ClippingResult::Action::Lookup : ClippingResult::Action::Clip);
    return true;
  }

  const int next =
      selectionGeometry::horizontalIndex(selected, static_cast<int>(wordCount), buttons & Input::INPUT_LEFT,
                                         buttons & Input::INPUT_RIGHT, words[selected].isRtl);
  if (next != selected) {
    selectIndex(next);
  } else if (buttons & Input::INPUT_UP) {
    moveVertical(-1);
  } else if (buttons & Input::INPUT_DOWN) {
    moveVertical(1);
  }
  return false;
}

Rect ClipSelectionActivity::handleRect(const int index, const bool start) const {
  const WordBox& word = words[index];
  const Rect safe = UITheme::getContentArea(renderer);
  // The square that takes the finger, around the dot at a corner of the word: the start above the word's
  // middle, the end below it, so the two never overlap (left and right are swapped for right-to-left text).
  const int size = GUI.selectionHandleSize(renderer);
  const bool left = start != word.isRtl;
  const int side = std::max(0, marginLeft - safe.x);
  const int x = (left ? word.x : word.x + word.width) - size / 2;
  const int y = word.y + textOffset() + word.height / 2 - (start ? size : 0);
  return Rect{std::clamp(x, safe.x + side, std::max(safe.x + side, safe.x + safe.width - side - size)),
              std::clamp(y, safe.y, std::max(safe.y, safe.y + safe.height - size)), size, size};
}

int ClipSelectionActivity::selectionTop() const {
  const int first = std::min(rangeStart, selected);
  const int last = std::max(rangeStart, selected);
  int top = renderer.getScreenHeight();
  for (int i = first; i <= last; ++i) {
    if (words[i].pageOffset == currentPageOffset) top = std::min(top, static_cast<int>(words[i].y));
  }
  return top;
}

int ClipSelectionActivity::selectionBottom() const {
  const int first = std::min(rangeStart, selected);
  const int last = std::max(rangeStart, selected);
  int bottom = 0;
  for (int i = first; i <= last; ++i) {
    if (words[i].pageOffset == currentPageOffset)
      bottom = std::max(bottom, static_cast<int>(words[i].y + words[i].height));
  }
  return bottom;
}

bool ClipSelectionActivity::toolbarAtTop() const {
  // Under the selection by default; over the page's top when the selection reaches down to the bar.
  const int barHeight = GUI.selectionToolbarHeight(renderer);
  int top, right, bottom, left;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const int barTop = renderer.getScreenHeight() - bottom - barHeight;
  return selectionBottom() + GUI.selectionHandleSize(renderer) > barTop;
}

bool ClipSelectionActivity::toolbarContains(const int x, const int y) const {
  if (visibleTools().count == 0) return false;
  const int barHeight = GUI.selectionToolbarHeight(renderer);
  return toolbarAtTop() ? y < barHeight : y >= renderer.getScreenHeight() - barHeight;
}

bool ClipSelectionActivity::toolEnabled(const int index) const {
  // Look up needs a dictionary and one word, or the book's X-Ray; a definition only looks words up.
  if (index == 0) return lookupAvailable && rangeStart >= 0 && (nameLookup || rangeStart == selected);
  return mode != Mode::DefinitionLookup;
}

ClipSelectionActivity::ToolRow ClipSelectionActivity::visibleTools() const {
  ToolRow row;
  for (int i = 0; i < 3; ++i) {
    if (toolEnabled(i)) row.tool[row.count++] = i;
  }
  return row;
}

ClippingResult::Action ClipSelectionActivity::actionFor(const int index) const { return SELECTION_ACTIONS[index]; }

int ClipSelectionActivity::actionAt(const int x, const int y) const {
  const bool atTop = toolbarAtTop();
  const ToolRow row = visibleTools();
  for (int i = 0; i < row.count; ++i) {
    if (selectionGeometry::contains(GUI.selectionToolbarTile(renderer, atTop, i, row.count), x, y)) return row.tool[i];
  }
  return -1;
}

int ClipSelectionActivity::textOffset() const {
  if (!mappedInput.hasTouch() && wordCount) {
    const Rect safe = UITheme::getContentArea(renderer);
    const WordBox& cursor = words[selected];
    return selectionGeometry::keepVisible(cursor.y, cursor.height, safe.y, safe.height);
  }
  return 0;
}

int ClipSelectionActivity::textXOffset() const {
  if (mappedInput.hasTouch() || !wordCount) return 0;
  const Rect safe = UITheme::getContentArea(renderer);
  const WordBox& cursor = words[selected];
  return selectionGeometry::keepVisible(cursor.x, cursor.width, safe.x, safe.width);
}

bool ClipSelectionActivity::renderIncremental() {
  if (actionPopup.isActive() || mappedInput.hasTouch()) return false;
  if (lastRenderedPageOffset < 0 || lastRenderedPageOffset != currentPageOffset) return false;
  const int offset = textOffset();
  const int offsetX = textXOffset();
  if (offset != lastRenderedTextOffset || offsetX != lastRenderedTextXOffset) return false;
  if (lastRenderedSelected < 0 || lastRenderedSelected >= static_cast<int>(wordCount)) return false;
  if (selected < 0 || selected >= static_cast<int>(wordCount)) return false;
  const bool startingRange = lastRenderedRangeStart < 0 && rangeStart == selected && selected == lastRenderedSelected;
  if (rangeStart != lastRenderedRangeStart && !startingRange) return false;
  if (selected == lastRenderedSelected && rangeStart == lastRenderedRangeStart) return true;

  const int firstOld =
      lastRenderedRangeStart < 0 ? lastRenderedSelected : std::min(lastRenderedRangeStart, lastRenderedSelected);
  const int lastOld =
      lastRenderedRangeStart < 0 ? lastRenderedSelected : std::max(lastRenderedRangeStart, lastRenderedSelected);
  const int firstNew = rangeStart < 0 ? selected : std::min(rangeStart, selected);
  const int lastNew = rangeStart < 0 ? selected : std::max(rangeStart, selected);
  if (words[firstOld].pageOffset != currentPageOffset || words[lastOld].pageOffset != currentPageOffset ||
      words[firstNew].pageOffset != currentPageOffset || words[lastNew].pageOffset != currentPageOffset)
    return false;

  const auto& page = pageAt(currentPageOffset);
  // Cached images bypass the logical clip; their polarity restoration needs a full repaint.
  if (selected != lastRenderedSelected && page.hasImages()) return false;
  int left = INT_MAX, top = INT_MAX, right = INT_MIN, bottom = INT_MIN;
  if (selected != lastRenderedSelected) {
    for (int i = 0; i < static_cast<int>(wordCount); ++i) {
      const auto& word = words[i];
      if (word.pageOffset != currentPageOffset) continue;
      const bool wasSelected = i >= firstOld && i <= lastOld;
      const bool isSelected = i >= firstNew && i <= lastNew;
      if (i != selected && i != lastRenderedSelected && wasSelected == isSelected) continue;
      // Include the adjacent gaps; shrinking a range must remove their highlight too.
      for (int j = std::max(0, i - 1); j <= std::min(static_cast<int>(wordCount) - 1, i + 1); ++j) {
        const auto& neighbor = words[j];
        if (neighbor.pageOffset != currentPageOffset || neighbor.row != word.row) continue;
        left = std::min(left, neighbor.x + offsetX);
        top = std::min(top, neighbor.y + offset);
        right = std::max(right, neighbor.x + offsetX + neighbor.width);
        bottom = std::max(bottom, neighbor.y + offset + neighbor.height);
      }
    }
  }
  const auto clip = renderer.getClipRect();
  const Rect safe = UITheme::getContentArea(renderer);
  if (left < right) {
    left -= highlightPad(renderer);
    right += highlightPad(renderer);
  }
  left = std::max({left, clip[0], safe.x});
  top = std::max({top, clip[1], safe.y});
  right = std::min({right, clip[0] + clip[2], safe.x + safe.width});
  bottom = std::min({bottom, clip[1] + clip[3], safe.y + safe.height});
  if (left < right && top < bottom) {
    renderer.setClipRect(left, top, right - left, bottom - top);
    auto scope = renderer.getFontCacheManager()->createPrewarmScope();
    page.render(renderer, fontId, marginLeft + offsetX, marginTop + offset);
    scope.endScanAndPrewarm();
    renderer.fillRect(left, top, right - left, bottom - top, false);
    page.render(renderer, fontId, marginLeft + offsetX, marginTop + offset);
    drawSelection();
    renderer.setClipRect(clip[0], clip[1], clip[2], clip[3]);
  }
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
  lastRenderedSelected = selected;
  lastRenderedRangeStart = rangeStart;
  return true;
}

void ClipSelectionActivity::drawHighlight(const int first, const int last, const int offsetX,
                                          const int offset) const {
  // One fill per row, and no pixel twice: that would turn it back. A row's bottom stops where the next row
  // starts when lines are set tighter than their boxes.
  struct Run {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    uint16_t row = 0;
    bool open = false;
  } run;
  const int pad = highlightPad(renderer);
  Rect painted{};
  const auto flush = [this, pad, &painted](const Run& r) {
    Rect fill{r.left - pad, r.top, r.right - r.left + 2 * pad, r.bottom - r.top};
    const int right = fill.x + fill.width;
    const int paintedRight = painted.x + painted.width;
    const int paintedBottom = painted.y + painted.height;
    if (fill.x < paintedRight && painted.x < right && fill.y < paintedBottom && painted.y < fill.y + fill.height) {
      if (fill.y >= painted.y + painted.height / 2) {  // the next line
        fill.height -= paintedBottom - fill.y;
        fill.y = paintedBottom;
      } else if (fill.x >= painted.x) {  // beside it, in a table
        fill.x = paintedRight;
        fill.width = right - paintedRight;
      } else {
        fill.width = painted.x - fill.x;
      }
    }
    if (fill.width <= 0 || fill.height <= 0) return;
    GUI.drawSelectionFill(renderer, fill);
    painted = fill;
  };
  for (int i = first; i <= last; ++i) {
    const WordBox& word = words[i];
    if (word.pageOffset != currentPageOffset) continue;
    const int left = word.x + offsetX;
    const int top = word.y + offset;
    if (run.open && run.row == word.row) {
      run.left = std::min(run.left, left);
      run.right = std::max(run.right, left + word.width);
      run.top = std::min(run.top, top);
      run.bottom = std::max(run.bottom, top + word.height);
      continue;
    }
    if (run.open) {
      if (top > run.top && top < run.bottom) run.bottom = top;
      flush(run);
    }
    run = Run{left, top, left + word.width, top + word.height, word.row, true};
  }
  if (run.open) flush(run);
}

void ClipSelectionActivity::drawToolbar() const {
  if (wordCount == 0 || rangeStart < 0 || !mappedInput.hasTouch() || touchDragSelecting) return;
  const Theme::SelectionTool tools[3] = {
      {tr(STR_LOOKUP), Theme::SelectionIcon::Lookup},
      {tr(STR_CLIP), Theme::SelectionIcon::Clip},
      {tr(STR_BOOKMARK_OPTION), Theme::SelectionIcon::Bookmark},
  };
  const ToolRow row = visibleTools();
  if (row.count == 0) return;
  Theme::SelectionTool shown[3] = {};
  for (int i = 0; i < row.count; ++i) shown[i] = tools[row.tool[i]];
  GUI.drawSelectionToolbar(renderer, toolbarAtTop(), shown, row.count);
}

void ClipSelectionActivity::drawSelection() const {
  const int offset = textOffset();
  const int offsetX = textXOffset();
  const int first = rangeStart < 0 ? selected : std::min(rangeStart, selected);
  const int last = rangeStart < 0 ? selected : std::max(rangeStart, selected);
  // White on black, also for the button cursor; a dot at each end once a range exists. The toolbar is drawn
  // by drawToolbar(), outside the page clip.
  drawHighlight(first, last, offsetX, offset);
  if (rangeStart >= 0 && mappedInput.hasTouch()) {
    const int pad = highlightPad(renderer);
    if (words[first].pageOffset == currentPageOffset) {
      const WordBox& word = words[first];
      GUI.drawSelectionDot(renderer, word.isRtl ? word.x + word.width + pad : word.x - pad, word.y + offset, true);
    }
    if (words[last].pageOffset == currentPageOffset) {
      const WordBox& word = words[last];
      GUI.drawSelectionDot(renderer, word.isRtl ? word.x - pad : word.x + word.width + pad,
                           word.y + word.height + offset, false);
    }
  }
}

bool ClipSelectionActivity::wantsGrayFrame() const {
  if (wordCount == 0 || pageCount() == 0) return false;
  return !pageAt(currentPageOffset).hasImages();
}

void ClipSelectionActivity::render(RenderLock&&) {
  if (actionPopup.processRender(renderer, mappedInput)) {
    lastRenderedPageOffset = -1;
    return;
  }

  if (renderIncremental()) {
    return;
  }

  const int offset = textOffset();
  const int offsetX = textXOffset();
  renderer.clearScreen();
  if (mode == Mode::DefinitionLookup && !header.empty()) {
    // The definition screen's header stays above the body (Figma "Dictionary: hold a word in a definition").
    const auto& metrics = UITheme::getMetrics();
    GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight},
                   header.c_str());
  }
  const auto clip = renderer.getClipRect();
  const Rect safe = UITheme::getContentArea(renderer);
  renderer.setClipRect(safe.x, safe.y, safe.width, safe.height);
  auto* fcm = renderer.getFontCacheManager();
  auto scope = fcm->createPrewarmScope();
  pageAt(currentPageOffset).render(renderer, fontId, marginLeft + offsetX, marginTop + offset);
  scope.endScanAndPrewarm();
  pageAt(currentPageOffset).render(renderer, fontId, marginLeft + offsetX, marginTop + offset);
  if (wordCount != 0) drawSelection();
  renderer.setClipRect(clip[0], clip[1], clip[2], clip[3]);
  if (drawStatusBar && mode != Mode::DefinitionLookup) drawStatusBar();
  drawToolbar();

  renderer.displayBuffer();

  lastRenderedPageOffset = currentPageOffset;
  lastRenderedTextOffset = offset;
  lastRenderedTextXOffset = offsetX;
  lastRenderedRangeStart = rangeStart;
  lastRenderedSelected = selected;
}
