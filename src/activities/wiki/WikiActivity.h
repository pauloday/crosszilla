#pragma once

#include <memory>
#include <string>
#include <vector>

#include "WikiArchive.h"
#include "activities/UiListActivity.h"
#include "components/FloatingButton.h"
#include "components/UITheme.h"

// The wiki: the PocketWiki archives on the card, and the articles of the one that is open (all, recently read, saved,
// or found by a search). With one archive its articles come up at once.
class WikiActivity final : public UiListActivity {
 public:
  // With `resume`, the article last read opens over the list.
  WikiActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const bool resume)
      : UiListActivity("Wiki", renderer, mappedInput), resume_(resume) {}

  void onEnter() override;
  navstrip::Place place() const override { return navstrip::Place::Wiki; }
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;

 protected:
  int listCount() const override;
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  bool handleCustomInput() override;
  void onBackButton() override;
  void navigateButtons() override;
  void drawChrome() override;
  void drawFooter() override;

 private:
  enum class View : uint8_t { Archives, Articles, Recent, Saved, Results };
  static constexpr int TABS = 3;  // Articles, Recent, Saved

  // The icon strip, except over what a search found, which has a title and a back arrow.
  bool hasStrip() const { return view_ != View::Results && GUI.hasLibraryHeader(); }
  bool inTabs() const { return view_ == View::Articles || view_ == View::Recent || view_ == View::Saved; }
  int tab() const { return static_cast<int>(view_) - static_cast<int>(View::Articles); }
  void show(View view);
  void showTab(int tab);
  bool openArchive(const std::string& path);
  bool openLastRead();
  bool openArticle(uint32_t article, uint32_t position);
  void typeSearch();
  std::string rowTitle(int index);
  Rect listArea() const;
  void drawTitle(const Rect& header);
  void drawEmpty(const Rect& area);

  const bool resume_;
  std::vector<std::string> archives_;
  std::shared_ptr<WikiArchive> archive_;
  View view_ = View::Archives;
  std::string query_;
  std::vector<wiki::Hit> results_;
  // Where the articles were scrolled to, to come back to from a search.
  freeink::ui::ListNav navBeforeSearch_;
  View viewBeforeSearch_ = View::Articles;

  // The rows on screen.
  std::vector<std::string> titles_;
  std::vector<freeink::ui::ListItem> items_;
  Rect searchHit_;
  BaseTheme::LibraryHeaderLayout headerHits_;
  FloatingButton searchButton_;
  BaseTheme::SegmentedHeaderLayout footerHits_;
};
