#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// The receiving side of Object Push (OBEX), as a phone or computer sends files over Bluetooth. It has no Bluetooth in
// it: feed() takes the bytes as they come, in pieces of any size, and hands the answers and the files to a Sink.
namespace btfiles {

class ObexPush {
 public:
  class Sink {
   public:
    virtual ~Sink() = default;
    virtual void answer(const uint8_t* bytes, size_t length) = 0;
    // `size` is 0 when the sender does not tell it. False: the file cannot be taken.
    virtual bool begin(const std::string& name, uint32_t size) = 0;
    virtual bool write(const uint8_t* bytes, size_t length) = 0;
    virtual bool end() = 0;
    // The sender stopped or something failed: the file that was begun is not whole.
    virtual void drop() = 0;
  };

  // The longest packet it takes, and what it needs memory for.
  static constexpr size_t PACKET_MAX = 0x7FFF;

  // `packet` has room for PACKET_MAX bytes.
  ObexPush(Sink& sink, uint8_t* packet) : sink_(sink), packet_(packet) {}

  // False: this is not OBEX, or the sender does not keep to it. The connection should end.
  bool feed(const uint8_t* bytes, size_t length);
  // A sender connected or left: what it had not finished is dropped.
  void reset();

 private:
  bool take();
  bool put(bool last);
  void reply(uint8_t code);
  void dropFile();

  Sink& sink_;
  uint8_t* packet_;
  size_t have_ = 0;
  bool open_ = false;     // a file was begun
  bool refused_ = false;  // the rest of this file is not wanted
  std::string name_;
  uint32_t size_ = 0;
};

}  // namespace btfiles
