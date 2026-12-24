#include "DetailsActivity.h"

#include <Epub/converters/ImageDecoderFactory.h>
#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <utility>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "activities/reader/DictionaryDefinitionActivity.h"
#include "components/CatalogScreens.h"
#include "HapticFeedback.h"
#include "components/KaftShade.h"
#include "components/MaskIcon.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "UiFontIds.h"
#include "fontIds.h"
#include "util/DictHtmlPages.h"
#include "util/HtmlToPlainText.h"

namespace fui = freeink::ui;

namespace {
constexpr fui::ActionId ACTION_PRIMARY = 1;
constexpr fui::ActionId ACTION_MORE = 2;
// htmlToPlainText marks a heading line with this byte. The plain-text target
// used here has no bold style, so the marker is dropped again after conversion.
constexpr char DETAILS_HEADING_MARKER = '\x01';
}  // namespace

DetailsActivity::DetailsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, DetailsSpec spec)
    : Activity("Details", renderer, mappedInput), UiAppHost(renderer), spec(std::move(spec)) {}

void DetailsActivity::onEnter() {
  Activity::onEnter();
  ActivityResult cancelled;
  cancelled.isCancelled = true;
  setResult(std::move(cancelled));
  if (kaftLayout()) buildExcerpt();
  resetUi();
  app.on(ACTION_PRIMARY, &DetailsActivity::onPrimaryEvent, this);
  app.on(ACTION_MORE, &DetailsActivity::onMoreEvent, this);
  app.setScreen(&DetailsActivity::detailsScreen, this);
  requestUpdate();
}

bool DetailsActivity::needsLayout() const {
  return spec.descriptionHtml && descriptionRect.width > 0 && descriptionRect.height > 0 &&
         (pages.empty() || laidOutRect.width != descriptionRect.width || laidOutRect.height != descriptionRect.height);
}

// Runs on the loop task: the EPUB parser is too deep for the render task's stack.
void DetailsActivity::layoutDescription() {
  pages.clear();
  laidOutRect = descriptionRect;
  if (!buildDictionaryHtmlPages(renderer, spec.description, static_cast<uint16_t>(descriptionRect.width),
                                static_cast<uint16_t>(descriptionRect.height), pages) ||
      pages.empty()) {
    LOG_INF("DETAILS", "Styled description unavailable; using plain text");
    pages.clear();
    spec.description = htmlToPlainText(spec.description, DETAILS_HEADING_MARKER);
    // The UI text target wraps only at spaces; a newline would draw as a box.
    std::replace(spec.description.begin(), spec.description.end(), '\n', ' ');
    // The same target cannot style a label line, so the heading marker goes too.
    std::replace(spec.description.begin(), spec.description.end(), DETAILS_HEADING_MARKER, ' ');
    spec.descriptionHtml = false;
    return;
  }
  pages.resize(1);  // the summary shows one page; More lays out the rest
}

void DetailsActivity::loop() {
  if (needsLayout()) {
    {
      RenderLock lock;
      layoutDescription();
    }
    requestUpdate();
    return;
  }

  if (kaftLayout()) {
    int x = 0;
    int y = 0;
    if (mappedInput.wasScreenTapped(x, y)) {
      const auto inside = [x, y](const Rect& r) {
        return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
      };
      if (inside(primaryRect)) {
        haptic_feedback::touchAction();
        confirm();
        return;
      }
      if (inside(moreRect)) {
        haptic_feedback::touchAction();
        openMore();
        return;
      }
    }
  } else {
    const auto route = routeTouch(mappedInput);
    if (route.routed && app.invalidated()) requestUpdate();
    if (route) return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    cancel();
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    confirm();
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Right) ||
             mappedInput.wasReleased(MappedInputManager::Button::Down)) {
    openMore();
  }
}

void DetailsActivity::confirm() {
  setResult(ActivityResult{});
  finish();
}

void DetailsActivity::cancel() { finish(); }

void DetailsActivity::openMore() {
  if (spec.description.empty()) return;
  // The viewer consumes its copy; this page keeps the original for repaints.
  auto viewer = makeUniqueNoThrow<DictionaryDefinitionActivity>(renderer, mappedInput, spec.title, spec.description,
                                                                spec.descriptionHtml);
  if (!viewer) {
    LOG_ERR("DETAILS", "OOM: description viewer");
    return;
  }
  startActivityForResult(std::move(viewer), nullptr);
}

void DetailsActivity::onPrimaryEvent(const fui::ActionEvent&, void* user) {
  auto* self = static_cast<DetailsActivity*>(user);
  self->app.clearTapFlash();
  self->confirm();
}

void DetailsActivity::onMoreEvent(const fui::ActionEvent&, void* user) {
  auto* self = static_cast<DetailsActivity*>(user);
  self->app.clearTapFlash();
  self->openMore();
}

// Records the cover rect only; render() decodes into it after the app paints,
// keeping the image decoder's stack off the component call chain.
bool DetailsActivity::paintCover(fui::DrawTarget&, const fui::Rect rect, const fui::PublicationHeaderProps&,
                                 void* user) {
  auto* self = static_cast<DetailsActivity*>(user);
  if (self->spec.coverPath.empty()) {
    GUI.drawCoverPlaceholder(self->renderer, Rect{rect.x, rect.y, rect.width, rect.height});
    self->coverRect = fui::Rect{};
  } else {
    self->coverRect = rect;
  }
  return true;
}

// Claims the area for HTML and records it; render() draws the page after the
// app paints, keeping the page renderer off the component call chain.
bool DetailsActivity::paintDescription(fui::DrawTarget&, const fui::Rect rect, const fui::PublicationPageProps&,
                                       void* user) {
  auto* self = static_cast<DetailsActivity*>(user);
  if (!self->spec.descriptionHtml) return false;
  self->descriptionRect = rect;
  return true;
}

void DetailsActivity::detailsScreen(UiScreen& screen, void* user) {
  static_cast<DetailsActivity*>(user)->buildScreen(screen);
}

void DetailsActivity::buildScreen(UiScreen& screen) {
  catalogScreenHeader(screen, renderer, spec.header.c_str());
  const auto& theme = screen.theme();
  const auto asPtr = [](const std::string& s) { return s.empty() ? nullptr : s.c_str(); };
  const int16_t line = uiTarget.lineHeight(theme.bodyText.font);

  fui::PublicationPageProps& props = pageProps;
  props.book.title = asPtr(spec.title);
  props.book.author = asPtr(spec.author);
  props.book.series = asPtr(spec.source);  // the series slot is just a hero line
  props.book.titleText = theme.bodyText;
  props.book.detailText = theme.bodyText;
  props.book.seriesLines = 1;
  if (spec.showCover) {
    // Component default hero height, sized for the cover.
    props.book.coverPainter = &DetailsActivity::paintCover;
    props.book.coverPainterUserData = this;
  } else {
    props.book.coverSize = fui::Size{0, 0};  // text-only hero
    props.book.titleLines = 2;
    props.book.authorLines = 1;
    // Title (2 lines) and author each end with titleGap; the source line with textGap.
    const bool hasSource = !spec.source.empty();
    props.heroHeight = static_cast<int16_t>((hasSource ? 4 : 3) * line + 2 * props.book.titleGap +
                                            (hasSource ? props.book.textGap : 0));
  }
  props.availability.status = asPtr(spec.status);
  props.availability.copies = asPtr(spec.copies);
  props.availability.holds = asPtr(spec.holds);
  props.availability.headingText = theme.bodyText;
  props.availability.detailText = theme.bodyText;
  props.metadata = asPtr(spec.metadata);
  props.metadataLines = 3;
  props.descriptionHeading = asPtr(spec.descriptionHeading);
  props.description = asPtr(spec.description);
  props.descriptionPainter = &DetailsActivity::paintDescription;
  props.descriptionPainterUserData = this;
  props.headingText = theme.bodyText;
  props.bodyText = theme.bodyText;

  // Same outlined themed button as the OPDS publication page.
  const auto styleButton = [&theme](fui::ButtonProps& button) {
    button.styles = theme.button;
    button.styles.normal.border = fui::Paint::solid(fui::Color::Black);
    button.styles.normal.borderWidth = 1;
    button.text = theme.bodyText;
    button.radius = theme.controlRadius;
    button.minTouchSize = theme.minTouchSize;
  };
  props.primary.label = asPtr(spec.actionLabel);
  props.primary.action = ACTION_PRIMARY;
  styleButton(props.primary);
  if (!spec.description.empty()) {
    props.more.label = tr(STR_DETAILS);
    props.more.action = ACTION_MORE;
    styleButton(props.more);
  } else {
    props.more.label = nullptr;  // the HTML fallback can leave the description empty
  }
  props.actionHeight = theme.rowHeight;

  fui::publicationPage(screen.frame(), screen.body(), props);
}

bool DetailsActivity::kaftLayout() const { return UITheme::getInstance().isKaft(); }

// The excerpt is plain text: HTML descriptions are flattened and whitespace runs collapse to one space.
void DetailsActivity::buildExcerpt() {
  excerpt = spec.descriptionHtml ? htmlToPlainText(spec.description, DETAILS_HEADING_MARKER) : spec.description;
  std::string flat;
  flat.reserve(excerpt.size());
  bool space = true;
  for (const char c : excerpt) {
    const bool blank = c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == DETAILS_HEADING_MARKER;
    if (blank) {
      if (!space) flat += ' ';
    } else {
      flat += c;
    }
    space = blank;
  }
  if (!flat.empty() && flat.back() == ' ') flat.pop_back();
  excerpt = std::move(flat);
}

// Figma "OPDS book" (342 x 608 design px): the cover 163 x 245, 32 below the header and centred; 16 below
// it the title (18 SemiBold) and author (14, secondary), 4 further the excerpt (15, two lines, ellipsis),
// all centred in a 278 wide column. Buttons: Details (gray plate) 10 above the primary (black plate).
void DetailsActivity::renderKaft() {
  if (!spec.showCover) {
    renderKaftFacts();
    return;
  }
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, spec.header.c_str());

  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, false, false);
  int y = metrics.topPadding + metrics.headerHeight + D(32);
  const int coverW = D(163);
  const int coverH = D(245);
  const Rect cover{safe.x + (safe.width - coverW) / 2, y, coverW, coverH};
  if (spec.coverPath.empty()) {
    GUI.drawCoverPlaceholder(renderer, cover);
  } else if (ImageToFramebufferDecoder* decoder = ImageDecoderFactory::getDecoder(spec.coverPath)) {
    RenderConfig cfg{cover.x, cover.y, cover.width, cover.height};
    // Fill the cover box (small catalog thumbnails too): crop the source to the box's shape, then
    // scale it to the exact size.
    ImageDimensions dims{};
    if (decoder->getDimensions(spec.coverPath, dims) && dims.width > 0 && dims.height > 0) {
      const float ratio = static_cast<float>(dims.width) / dims.height;
      const float boxRatio = static_cast<float>(cover.width) / cover.height;
      if (ratio > boxRatio) {
        cfg.sourceCropX = 1.0f - boxRatio / ratio;
      } else {
        cfg.sourceCropY = 1.0f - ratio / boxRatio;
      }
      cfg.useExactDimensions = true;
    }
    renderer.physicalRect(cfg.x, cfg.y, cfg.maxWidth, cfg.maxHeight);
    {
      const GfxRenderer::PhysicalScope physical(renderer);
      decoder->decodeToFramebuffer(spec.coverPath, renderer, cfg);
    }
    renderer.maskRoundedRectOutsideCorners(cover.x, cover.y, cover.width, cover.height, D(8));
  }
  y += coverH + D(16);

  const int textW = std::min(D(278), safe.width);
  const auto centred = [&](const int fontId, const int lineH, const char* text, const EpdFontFamily::Style style,
                           const bool gray) {
    const std::string shown = renderer.truncatedText(fontId, text, textW, style);
    const int w = renderer.getTextWidth(fontId, shown.c_str(), style);
    const int x = safe.x + (safe.width - w) / 2;
    const int ty = y + (lineH - renderer.getLineHeight(fontId)) / 2;
    renderer.drawText(fontId, x, ty, shown.c_str(), true, style);
#if CROSSPOINT_GRAY_UI
    if (gray) renderer.tintGray(x, ty, w, renderer.getLineHeight(fontId), KaftShade::SECONDARY);
#else
    (void)gray;
#endif
    y += lineH;
  };
  centred(UI_12_FONT_ID, D(24), spec.title.c_str(), EpdFontFamily::BOLD, false);
  y += D(4);
  if (!spec.author.empty()) centred(UI_SMALL_FONT_ID, D(18), spec.author.c_str(), EpdFontFamily::REGULAR, true);
  y += D(4);
  if (!excerpt.empty()) {
    for (const auto& line : renderer.wrappedText(UI_10_FONT_ID, excerpt.c_str(), textW, 2)) {
      centred(UI_10_FONT_ID, D(20), line.c_str(), EpdFontFamily::REGULAR, false);
    }
  }

  drawKaftButtons();
}

// Details (gray plate) 10 above the primary (black plate) in the bottom band, then the hints and the
// display update.
void DetailsActivity::drawKaftButtons() {
  primaryRect = statusButtonRect(renderer);
  moreRect = Rect{};
  if (!spec.description.empty()) {
    moreRect = Rect{primaryRect.x, primaryRect.y - designToLogical(renderer, 10) - primaryRect.height,
                    primaryRect.width, primaryRect.height};
    GUI.drawWideButton(renderer, moreRect, tr(STR_DETAILS), false);
  }
  GUI.drawStrongButton(renderer, primaryRect, spec.actionLabel.c_str());

  const char* moreLabel = spec.description.empty() ? "" : tr(STR_DETAILS);
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), spec.actionLabel.c_str(), "", moreLabel);
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}

// Figma "Plugin details" (509:40128): the item's name in the header, a list row per fact (label 15
// SemiBold, value 15 Regular), then the description (15, up to four lines) 16 px in, and the buttons.
void DetailsActivity::renderKaftFacts() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, spec.title.c_str());

  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, false, false);
  int y = metrics.topPadding + metrics.headerHeight;
  for (const auto& fact : spec.facts) {
    BaseTheme::ListRowSpec row;
    row.title = fact.first.c_str();
    row.description = fact.second.c_str();
    row.descriptionLines = 1;
    const int h = GUI.rowListHeight(renderer, row, safe.width);
    GUI.drawRowListRow(renderer, Rect{safe.x, y, safe.width, h}, row, false);
    y += h;
  }

  // The buttons' band ends the description: Details sits above the primary when there is one.
  const Rect primary = statusButtonRect(renderer);
  const int buttonsTop =
      spec.description.empty() ? primary.y : primary.y - designToLogical(renderer, 10) - primary.height;
  if (!excerpt.empty()) {
    const int pad = D(16);
    const int lineH = D(20);
    const int room = (buttonsTop - D(16) - (y + pad)) / lineH;
    const int maxLines = std::min(4, room);
    if (maxLines > 0) {
      int ty = y + pad;
      for (const auto& line : renderer.wrappedText(UI_10_FONT_ID, excerpt.c_str(), safe.width - 2 * pad, maxLines)) {
        renderer.drawText(UI_10_FONT_ID, safe.x + pad, ty + (lineH - renderer.getLineHeight(UI_10_FONT_ID)) / 2,
                          line.c_str());
        ty += lineH;
      }
    }
  }
  drawKaftButtons();
}

void DetailsActivity::render(RenderLock&&) {
  renderer.clearScreen();
  if (kaftLayout()) {
    renderKaft();
    return;
  }
  renderUi();
  // The first paint only discovers the description area; loop() lays the
  // page out and repaints, so skip showing a frame with an empty body.
  if (needsLayout()) return;

  if (coverRect.width > 0 && coverRect.height > 0) {
    if (ImageToFramebufferDecoder* decoder = ImageDecoderFactory::getDecoder(spec.coverPath)) {
      // The decoder writes panel pixels: decode at the cover box's physical size.
      RenderConfig cfg{coverRect.x, coverRect.y, coverRect.width, coverRect.height};
      renderer.physicalRect(cfg.x, cfg.y, cfg.maxWidth, cfg.maxHeight);
      [[maybe_unused]] const GfxRenderer::PhysicalScope physical(renderer);
      decoder->decodeToFramebuffer(spec.coverPath, renderer, cfg);
    }
  }

  if (!pages.empty()) {
    const int fontId = DICT_TEXT_FONT_ID;
    auto* fcm = renderer.getFontCacheManager();
    auto scope = fcm->createPrewarmScope();
    pages[0]->render(renderer, fontId, descriptionRect.x, descriptionRect.y);  // scan pass
    scope.endScanAndPrewarm();
    pages[0]->render(renderer, fontId, descriptionRect.x, descriptionRect.y);
  }

  const char* moreLabel = spec.description.empty() ? "" : tr(STR_DETAILS);
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), spec.actionLabel.c_str(), "", moreLabel);
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}
