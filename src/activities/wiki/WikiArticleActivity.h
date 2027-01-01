#pragma once

#include <Epub/PageLink.h>

#include <memory>
#include <string>
#include <vector>

#include "Articles.h"
#include "WikiPages.h"
#include "activities/Activity.h"
#include "activities/reader/MovedPages.h"
#include "components/ContentMenu.h"
#include "components/OptionPopup.h"
#include "components/theme/Theme.h"
#include "util/ButtonNavigator.h"

// One article of a wiki or a saved site, or a mail, in pages like a book's. A tap on a link opens that article, and Back returns to the place it was
// followed from. The title and the progress are at the foot. A tap in the middle opens the menu: the icon strip, the
// list of articles, the index of this one (WikiIndexActivity), a bookmark that saves it, the section being read, and for a mail the
// way to answer it.
class WikiArticleActivity final : public Activity {
 public:
  WikiArticleActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::shared_ptr<Articles> articles,
                      uint32_t article, uint32_t position)
      : Activity("WikiArticle", renderer, mappedInput),
        articles_(std::move(articles)),
        here_{article, position},
        target_(position) {}

  void onEnter() override;
  void onExit() override;
  void prepareForSleep() override;
  void loop() override;
  void render(RenderLock&&) override;
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;
  bool settle() override;
  void restoreMenu(JsonObjectConst state) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;
  bool handleHomeGesture() override;
  bool handleLightPanelGesture() override;
  bool showsSideMark(sidemark::Turns& turns) const override;
  std::string contentTitle() const override { return title_; }
  bool skipLoopDelay() override { return !failed_ && !pages_.done(); }

 private:
  struct Place {
    uint32_t article = 0;
    uint32_t position = 0;
  };
  static constexpr size_t TRAIL_MAX = 50;

  Rect textArea() const;
  void open(const Place& place);
  void follow(uint32_t article);
  void goBack();
  void layOut();
  // For the counts in a menu that is opened again.
  void layOutRest();
  void turn(int delta);
  MovedPages movedPages();
  void moveText(int down);  // pixels
  void toggleSaved();
  void rememberPlace();
  void showLinks();
  bool handleTap();
  // The last heading up to the page on screen, -1 before the first.
  int currentHeading() const;
  // Of the main sections, below which the others are.
  uint8_t topLevel() const;
  // The status bar at the foot, in the reader's menu style: the title over a row with the percentage, the section
  // line and the section's number.
  Theme::BookChapters bookChapters() const;
  std::string statusTitle() const;
  float statusProgress() const;
  int statusBarHeight() const;
  void openMenu();
  void openIndex();
  bool openAnswer();
  // A heading that is only the title over the text makes no index.
  bool hasIndex() const;
  bool handleMenu();
  void goToHeading(int index);
  void drawPage();

  std::shared_ptr<Articles> articles_;
  Place here_;
  std::string title_;
  std::vector<Place> trail_;  // the articles whose links led here
  WikiPages pages_;
  int page_ = 0;
  int top_ = 0;               // of the page, where the text was moved up or down
  uint32_t target_ = 0;       // open at this place, once its page is laid out
  bool placed_ = false;       // the page to show is known
  bool turnWhenReady_ = false;
  bool failed_ = false;
  bool changed_ = true;  // since the last frame
  uint32_t openedAt_ = 0;

  // Of the page on screen.
  std::vector<PageLink> links_;

  OptionPopup popup_;
  // Where they are in the menu; -1 for one it does not have.
  int indexTile_ = -1;
  int answerTile_ = -1;
  int bookmarkTile_ = -1;
  ContentMenu menu_{renderer, navstrip::Place::Wiki};
  ButtonNavigator buttonNavigator_;
};
