#include "XRayActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <Utf8.h>

#include <algorithm>
#include <cstdio>

#include "DictionaryDefinitionActivity.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {

constexpr size_t MAX_SUBTITLE_BYTES = 240;  // more than two lines show

const char* headingOf(const xray::Kind kind) {
  switch (kind) {
    case xray::Kind::Person:
      return tr(STR_XRAY_PEOPLE);
    case xray::Kind::Place:
      return tr(STR_XRAY_PLACES);
    case xray::Kind::Term:
      return tr(STR_XRAY_TERMS);
    case xray::Kind::Figure:
      return tr(STR_XRAY_FIGURES);
    case xray::Kind::Chapter:
      return tr(STR_CHAPTERS);
  }
  return "";
}

}  // namespace

std::unique_ptr<Activity> XRayActivity::entryPage(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                  const xray::XRayBook& book, const uint16_t entry,
                                                  const xray::Position& at) {
  std::string text(book.role(entry, at));
  const auto status = book.status(entry, at);
  if (!status.empty() && status != "alive") {
    if (!text.empty()) text += " \xC2\xB7 ";
    text += status;
  }
  const auto paragraph = [&text](const std::string_view more) {
    if (more.empty()) return;
    if (!text.empty()) text += "\n\n";
    text += more;
  };
  paragraph(book.description(entry, at));
  std::string names;
  for (const auto& alias : book.aliases(entry, at)) {
    if (!names.empty()) names += ", ";
    names += alias;
  }
  if (!names.empty()) paragraph(std::string(tr(STR_XRAY_ALSO)) + " " + names);
  auto page = makeUniqueNoThrow<DictionaryDefinitionActivity>(renderer, mappedInput, std::string(book.name(entry, at)),
                                                              std::move(text));
  if (!page) LOG_ERR("XRAY", "OOM: entry page");
  return page;
}

void XRayActivity::readRow(const int index, Row& row, fui::ListItem& item) const {
  const auto& book = file_->book;
  const uint16_t entry = entries_[index];
  const auto kind = book.kind(entry);
  row.title = book.name(entry, at_);
  auto subtitle = kind == xray::Kind::Chapter ? book.description(entry, at_) : book.role(entry, at_);
  if (subtitle.size() > MAX_SUBTITLE_BYTES) {
    subtitle = subtitle.substr(0, utf8SafeTruncateBuffer(subtitle.data(), MAX_SUBTITLE_BYTES));
  }
  row.subtitle = subtitle;
  item.label = row.title.c_str();
  if (!row.subtitle.empty()) item.subtitle = row.subtitle.c_str();
  if (index == 0 || book.kind(entries_[index - 1]) != kind) item.sectionHeading = headingOf(kind);
  item.actionValue = static_cast<int16_t>(index);
}

int XRayActivity::rowHeight(const fui::ListProps& props, const ThemedRowOptions& options, const int index,
                            const int width) {
  Row row;
  fui::ListItem item;
  readRow(index, row, item);
  fui::ListProps one = props;
  one.items = &item;
  one.itemsWindowFirst = static_cast<uint16_t>(index);
  one.itemsWindowCount = 1;
  return UiListActivity::rowHeight(one, options, index, width);
}

void XRayActivity::buildScreen(UiScreen& screen) {
  setThemedListMargins(renderer, screen);
  const int count = listCount();
  if (count == 0) {
    screen.centeredText(tr(STR_XRAY_EMPTY), screen.theme().bodyText);
    return;
  }
  fui::ListProps props;
  props.count = static_cast<uint16_t>(count);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  prepareThemedRows(props);
  syncListViewport(screen, props);

  const int first = props.topIndex;
  const int shown = std::clamp<int>(nav.visibleRows, 0, count - first);
  rows_.assign(static_cast<size_t>(shown), Row{});
  items_.assign(rows_.size(), fui::ListItem{});
  for (int i = 0; i < shown; ++i) {
    readRow(first + i, rows_[i], items_[i]);
  }
  props.items = items_.data();
  props.itemsWindowFirst = static_cast<uint16_t>(first);
  props.itemsWindowCount = static_cast<uint16_t>(items_.size());
  drawRows(screen, props);
}

std::string XRayActivity::rowKey(const int index) const {
  if (index < 0 || index >= listCount()) return {};
  return std::string(file_->book.name(entries_[index], at_));
}

void XRayActivity::activateIndex(const int index) {
  if (index < 0 || index >= listCount()) return;
  app.clearTapFlash();
  auto page = entryPage(renderer, mappedInput, file_->book, entries_[index], at_);
  if (page) startActivityForResult(std::move(page), [this](const ActivityResult&) { requestUpdate(); });
}

void XRayActivity::onBackButton() {
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}
