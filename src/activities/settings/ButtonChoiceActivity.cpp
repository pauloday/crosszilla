#include "ButtonChoiceActivity.h"

#include <utility>

#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {
std::vector<std::string> translated(const std::vector<StrId>& ids) {
  std::vector<std::string> out;
  out.reserve(ids.size());
  for (const StrId id : ids) out.emplace_back(I18N.get(id));
  return out;
}
}  // namespace

ButtonChoiceActivity::ButtonChoiceActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const StrId title,
                                           std::vector<StrId> labels, const int current,
                                           std::function<void(int)> onSelect)
    : ButtonChoiceActivity(renderer, mappedInput, title, translated(labels), current, std::move(onSelect)) {}

ButtonChoiceActivity::ButtonChoiceActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const StrId title,
                                           std::vector<std::string> labels, const int current,
                                           std::function<void(int)> onSelect)
    : UiListActivity("ButtonChoice", renderer, mappedInput),
      title(title),
      labels(std::move(labels)),
      current(current),
      onSelect(std::move(onSelect)) {}

void ButtonChoiceActivity::onEnter() {
  UiListActivity::onEnter();
  // The cursor starts on the current choice, so Confirm keeps it; the first build scrolls to it.
  if (current >= 0 && current < listCount()) activeNav().requestSelection(current);
}

UIIcon ButtonChoiceActivity::rowIcon(const int index) const {
  if (unavailable(index)) return UIIcon::None;
  return index == current ? UIIcon::RadioChecked : UIIcon::RadioUnchecked;
}

UIIcon ButtonChoiceActivity::rowTrailingIcon(const int index) const {
  return index >= 0 && index < static_cast<int>(trailingIcons.size()) ? trailingIcons[index] : UIIcon::None;
}

void ButtonChoiceActivity::activateIndex(const int index) {
  if (index < 0 || index >= listCount() || unavailable(index)) return;
  app.clearTapFlash();
  onSelect(index);
  finish();
}

void ButtonChoiceActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                                                static_cast<int16_t>(listBottomInset()), 0});
  fui::ListProps props;
  const bool themed = prepareThemedRows(props);
  if (!themed) screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  const int total = listCount();
  items_.assign(total, fui::ListItem{});
  for (int i = 0; i < total; ++i) {
    items_[i].label = labels[i].c_str();
    if (i < static_cast<int>(values.size())) items_[i].value = values[i].c_str();
    items_[i].actionValue = static_cast<int16_t>(i);
    items_[i].enabled = !unavailable(i);
    if (i == unavailableFrom) items_[i].sectionHeading = I18N.get(unavailableHeading);
  }
  props.items = items_.data();
  props.count = static_cast<uint16_t>(total);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  props.labelText = screen.theme().smallText;
  props.labelText.maxLines = 2;
  syncListViewport(screen, props);
  drawRows(screen, props, themed);
}
