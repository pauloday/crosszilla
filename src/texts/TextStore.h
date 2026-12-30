#pragma once

#include <cstdint>
#include <string>
#include <vector>

// The text messages on the card: a file for each conversation, which something outside of the reader fills and sends
// from (docs/data.md). Hold the render lock around every call.
class TextStore {
 public:
  struct Message {
    int64_t date = 0;
    std::string from;  // empty for one that was written here
    bool waiting = false;  // not sent yet
    std::string text;
    bool mine() const { return from.empty(); }
  };
  struct Conversation {
    std::string name;  // of the person or the group, and of the file
    bool unread = false;
    std::vector<Message> messages;  // oldest first
  };

  void load();
  // The one with the newest message first.
  const std::vector<Conversation>& all() const { return all_; }
  const Conversation* find(const std::string& name) const;
  void markRead(const std::string& name);
  // Adds a message that waits to be sent, to a new conversation if there is none with that name.
  bool write(const std::string& name, const std::string& text);
  // Puts a conversation that came as a file in the place of the one with that name. What waits to be sent stays. load()
  // reads it.
  static bool replace(const std::string& name, const std::string& temporary);
  // `text` as the name of a conversation: without what a file's name cannot have.
  static std::string asName(const std::string& text);

 private:
  void sort();
  void saveRead() const;
  void noteUnread() const;
  std::vector<Conversation> all_;
  struct Read {
    std::string name;
    int64_t until = 0;
  };
  std::vector<Read> read_;
};
