#pragma once

#include <functional>
#include <string>
#include <vector>

#include "Connections.h"
#include "activities/Activity.h"
#include "components/theme/Theme.h"

// Asks for a new connection, a row for each thing. The check in the header, there when nothing is missing, writes it to
// its file. The result has its key.
class NewConnectionActivity final : public Activity {
 public:
  NewConnectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, connections::Connections& connections,
                        std::function<void()> changed)
      : Activity("NewConnection", renderer, mappedInput), connections_(connections), changed_(std::move(changed)) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  navstrip::Place place() const override { return navstrip::Place::Wiki; }
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;

 private:
  enum class Field : uint8_t { Type, Name, Address, Password, Key, Texts, Sites, Wikis, Mail, File };
  std::vector<Field> fields() const;
  bool isMail() const { return new_.type == connections::Connection::Type::Mail; }
  bool complete() const;
  // What `field` turns on or off; null for the others.
  bool* choice(Field field);
  Rect row(int index) const;
  void press(Field field);
  bool ask(Field field);
  void entered(Field field, std::string text);
  void add();

  connections::Connections& connections_;
  const std::function<void()> changed_;
  connections::Connection new_;
  std::string file_ = connections::Connections::OWN_FILE;
  std::string wrong_;  // why it could not be written, until something is changed
  int cursor_ = 0;
};
