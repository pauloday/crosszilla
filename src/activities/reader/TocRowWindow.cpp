#include "TocRowWindow.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include "components/UIScale.h"

namespace fui = freeink::ui;

void TocRowWindow::refresh(GfxRenderer& renderer, const Epub& epub, const int first, const int current) {
  const int total = epub.getTocItemsCount();
  int clamped = first;
  if (clamped > total - SIZE) clamped = total - SIZE;
  if (clamped < 0) clamped = 0;
  if (clamped == start) return;

  count = total - clamped < SIZE ? total - clamped : SIZE;
  for (int i = 0; i < count; i++) {
    const auto tocItem = epub.getTocItem(clamped + i);
    std::string indent(tocItem.level > 0 ? (tocItem.level - 1) * 2 : 0, ' ');
    labels[i] = indent + tocItem.title;
    fui::ListItem item;
    item.label = labels[i].c_str();
    item.actionValue = static_cast<int16_t>(clamped + i);
    // The entry holding the current page, as in Figma 244:15893.
    if (clamped + i == current) item.value = tr(STR_YOU_ARE_HERE);
    items[i] = item;
  }
  start = clamped;

  struct PrewarmCtx {
    const std::string* labels;
    int count;
  } prewarmCtx{labels, count};
  renderer.prewarmFallbackText(
      uiScaleSpec().bodyFontId,
      [](const void* ctx, uint32_t i) -> const char* {
        const auto* c = static_cast<const PrewarmCtx*>(ctx);
        return i < static_cast<uint32_t>(c->count) ? c->labels[i].c_str() : nullptr;
      },
      &prewarmCtx, static_cast<uint32_t>(count));
}
