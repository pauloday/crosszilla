#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ConnectionFile.h"

// The connections of all files in /connections, and what the reader keeps about them: which files and connections are
// on, and when each last worked. Hold the render lock around every call.
namespace connections {

// Why a connection did not work. Kept as a number.
enum class Problem : uint8_t { None, NoAnswer, Refused, NotPossible, Card, NoZip };

struct State {
  bool on = true;
  int64_t connected = 0;  // when it last worked, 0: never
  int64_t tried = 0;
  Problem problem = Problem::None;  // of the last try
};

class Connections {
 public:
  struct File {
    std::string name;
    bool on = true;
    int first = 0;  // its connections are together
    int count = 0;
    Mistake mistake = Mistake::None;
    int line = 0;
  };
  // Where a connection made on the reader goes.
  static constexpr char OWN_FILE[] = "device.ini";

  void load();
  const std::vector<File>& files() const { return files_; }
  void toggleFile(int file);

  int count() const { return static_cast<int>(all_.size()); }
  const Connection& at(const int index) const { return all_[index]; }
  const State& state(const int index) const { return states_[index]; }
  // It is on, and so is its file.
  bool active(int index) const;
  // A name for it that no other has: "home.ini/Mail". find() gives -1 for one that is gone.
  std::string key(int index) const { return files_[fileOf(index)].name + "/" + all_[index].name; }
  int find(const std::string& key) const;
  void toggle(int index);
  // How it went with those that sign in with this.
  void tried(const std::string& address, const std::string& password, Problem problem);
  void tried(int index, Problem problem);
  // What the mails that come from it are kept under: the address, or the key of a server.
  std::string owner(const int index) const {
    return all_[index].type == Connection::Type::Mail ? all_[index].address : key(index);
  }

  enum class Added : uint8_t { Yes, NameTaken, FileMistake, Card };
  // Writes it to the end of a file, a new one if there is none of that name. It is on then.
  Added add(const std::string& file, const Connection& connection);
  // What was typed as a file's name as one that can be used; empty when there is nothing left.
  static std::string asFileName(std::string typed);

 private:
  struct Kept {
    std::string file;
    std::string name;
    State state;
  };
  int fileOf(int index) const;
  void save();

  std::vector<File> files_;
  std::vector<Connection> all_;
  std::vector<State> states_;
  std::vector<Kept> kept_;  // of connections that are not there now too
  std::vector<std::string> filesOff_;
};

}  // namespace connections
