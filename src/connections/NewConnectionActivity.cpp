#include "NewConnectionActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <ObfuscationUtils.h>

#include <algorithm>

#include "ConnectionText.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "activities/wiki/LocalStrip.h"
#include "components/FocusVisibility.h"
#include "components/InputFeedback.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "fontIds.h"
#include "mail/MailText.h"

namespace {
// Design px.
constexpr int ROW = 44;
constexpr int SIDE = 16;
constexpr int NOTE_SIDE = 32;
constexpr int NOTE_TOP = 12;
constexpr int NOTE_LINES = 5;

constexpr size_t TEXT_MAX = 120;
constexpr size_t FILE_NAME_MAX = 60;

bool contains(const Rect& r, const int x, const int y) {
  return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

std::string trimmed(const std::string& text) {
  const size_t start = text.find_first_not_of(' ');
  return start == std::string::npos ? std::string() : text.substr(start, text.find_last_not_of(' ') - start + 1);
}
}  // namespace

void NewConnectionActivity::onEnter() {
  Activity::onEnter();
  ActivityResult nothing;
  nothing.isCancelled = true;
  setResult(std::move(nothing));
  requestUpdate();
}

std::vector<NewConnectionActivity::Field> NewConnectionActivity::fields() const {
  if (isMail()) return {Field::Type, Field::Name, Field::Address, Field::Password, Field::File};
  return {Field::Type,  Field::Name,  Field::Address, Field::Key, Field::Texts,
          Field::Sites, Field::Wikis, Field::Mail,    Field::File};
}

bool NewConnectionActivity::complete() const {
  if (new_.name.empty() || new_.address.empty()) return false;
  if (isMail()) return !new_.password.empty() && mail::isAddress(new_.address);
  return new_.texts || new_.sites || new_.wikis || new_.mail;
}

bool* NewConnectionActivity::choice(const Field field) {
  switch (field) {
    case Field::Texts:
      return &new_.texts;
    case Field::Sites:
      return &new_.sites;
    case Field::Wikis:
      return &new_.wikis;
    case Field::Mail:
      return &new_.mail;
    default:
      return nullptr;
  }
}

Rect NewConnectionActivity::row(const int index) const {
  const Rect content = UITheme::getContentArea(renderer);
  const Rect header = UITheme::getHeaderRect(renderer);
  const int height = designToLogical(renderer, ROW);
  return Rect(content.x, header.y + header.height + index * height, content.width, height);
}

void NewConnectionActivity::press(const Field field) {
  if (field != Field::Type && !choice(field)) {
    ask(field);
    return;
  }
  {
    RenderLock lock(*this);
    wrong_.clear();
    if (bool* const on = choice(field)) {
      *on = !*on;
    } else {
      using Type = connections::Connection::Type;
      new_.type = isMail() ? Type::Server : Type::Mail;
    }
  }
  requestUpdate();
}

bool NewConnectionActivity::ask(const Field field) {
  StrId title = StrId::STR_CONNECTIONS_NAME;
  std::string text = new_.name;
  if (field == Field::Address) {
    title = StrId::STR_CONNECTIONS_ADDRESS;
    text = new_.address;
  } else if (field == Field::Password) {
    title = StrId::STR_CONNECTIONS_APP_PASSWORD;
    text = new_.password;
  } else if (field == Field::Key) {
    title = StrId::STR_CONNECTIONS_KEY;
    text = new_.key;
  } else if (field == Field::File) {
    title = StrId::STR_CONNECTIONS_FILE;
    text = file_;
  } else if (field != Field::Name) {
    return false;
  }
  auto screen = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, I18N.get(title), std::move(text),
                                                         field == Field::File ? FILE_NAME_MAX : TEXT_MAX);
  if (!screen) {
    LOG_ERR("CONN", "OOM: keyboard");
    return false;
  }
  noteStep({screenstate::Step::Kind::Action, static_cast<int>(field), {}});
  startActivityForResult(std::move(screen), [this, field](const ActivityResult& result) {
    const auto* typed = std::get_if<KeyboardResult>(&result.data);
    if (!result.isCancelled && typed) entered(field, trimmed(typed->text));
    requestUpdate();
  });
  return true;
}

void NewConnectionActivity::entered(const Field field, std::string text) {
  RenderLock lock(*this);
  wrong_.clear();
  if (field == Field::Name) new_.name = std::move(text);
  if (field == Field::Address) new_.address = std::move(text);
  if (field == Field::Key) new_.key = std::move(text);
  if (field == Field::Password) {
    // The blanks that some show an app password with are no part of it.
    std::erase(text, ' ');
    new_.password = std::move(text);
  }
  if (field == Field::File) {
    file_ = connections::Connections::asFileName(std::move(text));
    if (file_.empty()) file_ = connections::Connections::OWN_FILE;
  }
}

void NewConnectionActivity::add() {
  using Added = connections::Connections::Added;
  Added added;
  std::string key;
  {
    RenderLock lock(*this);
    added = connections_.add(file_, new_);
    if (added == Added::Yes) changed_();
    if (added == Added::NameTaken) wrong_ = tr(STR_CONNECTIONS_NAME_TAKEN);
    if (added == Added::Card) wrong_ = tr(STR_SD_CARD_ERROR);
    for (const auto& file : connections_.files()) {
      if (strcasecmp(file.name.c_str(), file_.c_str()) != 0) continue;
      key = file.name + "/" + new_.name;
      if (added == Added::FileMistake) wrong_ = file.name + ": " + connections::summary(file);
    }
  }
  if (added != Added::Yes) {
    requestUpdate();
    return;
  }
  setResult(ActivityResult{KeyboardResult{std::move(key)}});
  finish();
}

void NewConnectionActivity::saveState(const JsonObject state) const {
  state["type"] = static_cast<int>(new_.type);
  state["name"] = new_.name;
  state["address"] = new_.address;
  state["password"] = obfuscation::obfuscateToBase64(new_.password);
  state["key"] = obfuscation::obfuscateToBase64(new_.key);
  state["texts"] = new_.texts;
  state["sites"] = new_.sites;
  state["wikis"] = new_.wikis;
  state["mail"] = new_.mail;
  state["file"] = file_;
}

bool NewConnectionActivity::restoreState(const JsonObjectConst state) {
  using Type = connections::Connection::Type;
  RenderLock lock(*this);
  bool ok = true;
  new_.type = (state["type"] | 0) == static_cast<int>(Type::Server) ? Type::Server : Type::Mail;
  new_.name = state["name"] | "";
  new_.address = state["address"] | "";
  new_.password = obfuscation::deobfuscateFromBase64(state["password"] | "", &ok);
  new_.key = obfuscation::deobfuscateFromBase64(state["key"] | "", &ok);
  new_.texts = state["texts"] | false;
  new_.sites = state["sites"] | false;
  new_.wikis = state["wikis"] | false;
  new_.mail = state["mail"] | false;
  file_ = state["file"] | connections::Connections::OWN_FILE;
  return true;
}

bool NewConnectionActivity::repeat(const screenstate::Step& step, const std::string&) {
  return step.kind == screenstate::Step::Kind::Action && ask(static_cast<Field>(step.index));
}

void NewConnectionActivity::loop() {
  using B = MappedInputManager::Button;
  if (mappedInput.wasReleased(B::Back)) {
    finish();
    return;
  }
  const auto all = fields();
  const int count = static_cast<int>(all.size());
  const bool next = mappedInput.wasPressed(B::NavNext);
  if (next || mappedInput.wasPressed(B::NavPrevious)) {
    {
      RenderLock lock(*this);
      cursor_ = std::clamp(cursor_ + (next ? 1 : -1), 0, count - 1);
    }
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(B::Confirm)) {
    press(all[std::min(cursor_, count - 1)]);
    return;
  }
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return;
  if (complete() && contains(stripActionCell(renderer), x, y)) {
    haptic_feedback::touchAction();
    add();
    return;
  }
  for (int i = 0; i < count; ++i) {
    if (!contains(row(i), x, y)) continue;
    haptic_feedback::touchAction();
    press(all[i]);
    return;
  }
}

void NewConnectionActivity::render(RenderLock&&) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  renderer.clearScreen();
  GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer), tr(STR_CONNECTIONS_NEW), nullptr, /*backButton=*/true,
                 /*battery=*/true);
  if (complete()) stripAction(renderer, icon_k_check);
  const auto all = fields();
  for (int i = 0; i < static_cast<int>(all.size()); ++i) {
    StrId title = StrId::STR_NONE_OPT;
    std::string value;
    switch (all[i]) {
      case Field::Type:
        title = StrId::STR_CONNECTIONS_TYPE;
        value = isMail() ? tr(STR_MAIL) : tr(STR_CONNECTIONS_SERVER);
        break;
      case Field::Name:
        title = StrId::STR_CONNECTIONS_NAME;
        value = new_.name;
        break;
      case Field::Address:
        title = StrId::STR_CONNECTIONS_ADDRESS;
        value = new_.address;
        break;
      case Field::Password:
        title = StrId::STR_CONNECTIONS_APP_PASSWORD;
        if (!new_.password.empty()) value = "******";
        break;
      case Field::Key:
        title = StrId::STR_CONNECTIONS_KEY;
        if (!new_.key.empty()) value = "******";
        break;
      case Field::Texts:
        title = StrId::STR_TEXTS;
        break;
      case Field::Sites:
        title = StrId::STR_SITES;
        break;
      case Field::Wikis:
        title = StrId::STR_CONNECTIONS_WIKIS;
        break;
      case Field::Mail:
        title = StrId::STR_MAIL;
        break;
      case Field::File:
        title = StrId::STR_CONNECTIONS_FILE;
        value = file_;
        break;
    }
    const bool* const on = choice(all[i]);
    if (value.empty() && !on) value = tr(STR_NOT_SET);
    const Rect cell = row(i);
    Theme::ListRowSpec spec;
    spec.title = I18N.get(title);
    spec.value = value.c_str();
    spec.inkValue = true;
    GUI.drawRowListRow(renderer, cell, spec, cursor_ == i && !focusvis::hidden());
    if (on) {
      const int box = D(CHECK_BOX);
      drawCheckBox(renderer, cell.x + cell.width - D(SIDE) - box, cell.y + (cell.height - D(1) - box) / 2, *on);
    }
    inputfeedback::target(renderer, cell);
  }
  const Rect last = row(static_cast<int>(all.size()));
  int y = last.y + D(NOTE_TOP);
  // What is wrong takes the place of the reminder.
  std::string note = wrong_;
  if (note.empty() && isMail() && !new_.address.empty() && !mail::isAddress(new_.address)) note = tr(STR_MAIL_NOT_ADDRESS);
  const auto style = note.empty() ? EpdFontFamily::REGULAR : EpdFontFamily::BOLD;
  if (note.empty()) note = tr(STR_CONNECTIONS_NEW_BODY);
  for (const std::string& line :
       renderer.wrappedText(UI_10_FONT_ID, note.c_str(), last.width - 2 * D(NOTE_SIDE), NOTE_LINES, style)) {
    renderer.drawCenteredText(UI_10_FONT_ID, y, line.c_str(), true, style);
    y += renderer.getLineHeight(UI_10_FONT_ID);
  }
  renderer.displayBuffer();
}
