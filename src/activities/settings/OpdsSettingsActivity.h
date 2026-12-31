#pragma once

#include "OpdsServerStore.h"
#include "activities/UiListActivity.h"
#include "components/OptionPopup.h"

/**
 * Edit screen for a single OPDS server.
 * Shows Name, URL, Username, Password fields and a Delete option.
 * Used for both adding new servers and editing existing ones.
 */
class OpdsSettingsActivity final : public UiListActivity {
 public:
  /**
   * @param serverIndex Index into OpdsServerStore, or -1 for a new server
   */
  explicit OpdsSettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, int serverIndex = -1);

  void onEnter() override;
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;
  void render(RenderLock&& lock) override;

 private:
  int serverIndex;
  OpdsServer editServer;
  bool isNewServer = false;

  int listCount() const override { return getMenuItemCount(); }
  bool rowValueMedium(int) const override { return true; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override;
  bool handleCustomInput() override;

  int getMenuItemCount() const;
  void handleSelection(int selected);
  bool saveServer();
  void deleteServer();

  OptionPopup optionPopup;  // asks before it deletes

  // Row storage: at most 7 rows (Name/URL/Username/Password/2 custom headers
  // + Delete, see BASE_ITEMS in the .cpp), so a fixed-capacity array avoids
  // any heap allocation for the row list. Labels are set once in the
  // constructor (they never change); buildScreen() only refreshes the value
  // pointers.
  static constexpr int MAX_MENU_ITEMS = 7;
  freeink::ui::ListItem fieldRowItems[MAX_MENU_ITEMS]{};

  // Masked "Name: ******" display text for the two custom header rows.
  // fieldRowItems[i].value points here, so these must outlive each render
  // (unlike Name/URL/Username, which point directly into editServer's fields).
  std::string headerDisplayBuf[OpdsServer::MAX_CUSTOM_HEADERS];
};
