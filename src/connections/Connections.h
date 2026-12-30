#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ConnectionFile.h"

// Which of the files in /connections is used, and what the reader keeps about each connection in it: whether it is on
// and when it last worked. The files are only read. Hold the render lock around every call.
namespace connections {

// Why a connection did not work. Kept as a number.
enum class Problem : uint8_t { None, NoAnswer, Refused, NotPossible, Card };

struct State {
  bool on = true;
  int64_t connected = 0;  // when it last worked, 0: never
  int64_t tried = 0;
  Problem problem = Problem::None;  // of the last try
};

class Connections {
 public:
  struct File {
    std::string name;  // empty: there is none
    int64_t changed = 0;
    int count = 0;
    Mistake mistake = Mistake::None;
    int line = 0;
  };

  void load();
  static std::vector<File> files();
  const File& file() const { return file_; }
  void choose(const std::string& name);

  int count() const { return static_cast<int>(all_.size()); }
  const Connection& at(const int index) const { return all_[index]; }
  const State& state(const int index) const { return states_[index]; }
  // -1 without one of that name.
  int find(const std::string& name) const;
  // One mail address is on at a time: that turns another off.
  void toggle(int index);
  // The mail address that is on, or -1.
  int mail() const;
  void tried(int index, Problem problem);

 private:
  struct Kept {
    std::string file;
    std::string name;
    State state;
  };
  static File read(const std::string& name, std::vector<Connection>* all);
  void loadStates();
  void save();

  File file_;
  std::vector<Connection> all_;
  std::vector<State> states_;
  std::vector<Kept> kept_;  // of the other files
};

}  // namespace connections
