#include "ObexPush.h"

#include <algorithm>
#include <cstring>

namespace btfiles {

namespace {
constexpr uint8_t FINAL = 0x80;
constexpr uint8_t CONNECT = 0x80;
constexpr uint8_t DISCONNECT = 0x81;
constexpr uint8_t PUT = 0x02;
constexpr uint8_t ABORT = 0xFF;

constexpr uint8_t CONTINUE = 0x90;
constexpr uint8_t SUCCESS = 0xA0;
constexpr uint8_t BAD_REQUEST = 0xC0;
constexpr uint8_t FORBIDDEN = 0xC3;
constexpr uint8_t NOT_IMPLEMENTED = 0xD1;
constexpr uint8_t STORAGE_FULL = 0xE0;

constexpr uint8_t NAME = 0x01;
constexpr uint8_t LENGTH = 0xC3;
constexpr uint8_t BODY = 0x48;
constexpr uint8_t END_OF_BODY = 0x49;

constexpr size_t HEAD = 3;          // the code and the length of a packet
constexpr size_t CONNECT_HEAD = 7;  // with the version, the flags and the longest packet

size_t u16(const uint8_t* p) { return static_cast<size_t>(p[0]) << 8 | p[1]; }

void append(std::string& out, const uint32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | cp >> 6);
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | cp >> 12);
    out += static_cast<char>(0x80 | (cp >> 6 & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | cp >> 18);
    out += static_cast<char>(0x80 | (cp >> 12 & 0x3F));
    out += static_cast<char>(0x80 | (cp >> 6 & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

// UTF-16, high byte first, with a zero at its end.
std::string text(const uint8_t* p, const size_t length) {
  std::string out;
  for (size_t i = 0; i + 1 < length; i += 2) {
    uint32_t cp = u16(p + i);
    if (cp == 0) break;
    if (cp >= 0xD800 && cp < 0xE000) {
      const uint32_t low = cp < 0xDC00 && i + 3 < length ? u16(p + i + 2) : 0;
      if (low >= 0xDC00 && low < 0xE000) {
        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
        i += 2;
      } else {
        cp = 0xFFFD;
      }
    }
    append(out, cp);
  }
  return out;
}
}  // namespace

void ObexPush::reply(const uint8_t code) {
  const uint8_t bytes[HEAD] = {code, 0, HEAD};
  sink_.answer(bytes, sizeof(bytes));
}

void ObexPush::dropFile() {
  if (open_) sink_.drop();
  open_ = refused_ = false;
  name_.clear();
  size_ = 0;
}

void ObexPush::reset() {
  dropFile();
  have_ = 0;
}

bool ObexPush::feed(const uint8_t* bytes, size_t length) {
  while (length > 0) {
    const size_t want = have_ < HEAD ? HEAD : u16(packet_ + 1);
    const size_t part = std::min(length, want - have_);
    memcpy(packet_ + have_, bytes, part);
    have_ += part;
    bytes += part;
    length -= part;
    if (have_ < HEAD) continue;
    const size_t whole = u16(packet_ + 1);
    if (whole < HEAD || whole > PACKET_MAX) return false;
    if (have_ < whole) continue;
    const bool good = take();
    have_ = 0;
    if (!good) return false;
  }
  return true;
}

bool ObexPush::take() {
  switch (packet_[0]) {
    case CONNECT: {
      if (have_ < CONNECT_HEAD) return false;
      dropFile();
      const uint8_t bytes[CONNECT_HEAD] = {SUCCESS, 0, CONNECT_HEAD, 0x10, 0, PACKET_MAX >> 8, PACKET_MAX & 0xFF};
      sink_.answer(bytes, sizeof(bytes));
      return true;
    }
    case PUT:
    case PUT | FINAL:
      return put(packet_[0] & FINAL);
    case ABORT:
    case DISCONNECT:
      dropFile();
      reply(SUCCESS);
      return true;
    default:
      reply(NOT_IMPLEMENTED);
      return true;
  }
}

bool ObexPush::put(const bool last) {
  bool body = false;
  for (size_t at = HEAD; at < have_;) {
    const uint8_t id = packet_[at];
    size_t length;
    size_t skip = 1;  // to the value
    switch (id >> 6) {
      case 2:
        length = 1;
        break;
      case 3:
        length = 4;
        break;
      default:
        if (at + 3 > have_ || u16(packet_ + at + 1) < 3) return false;
        length = u16(packet_ + at + 1) - 3;
        skip = 3;
        break;
    }
    const uint8_t* const value = packet_ + at + skip;
    if (at + skip + length > have_) return false;
    at += skip + length;

    if (id == NAME) {
      name_ = text(value, length);
    } else if (id == LENGTH) {
      size_ = static_cast<uint32_t>(u16(value)) << 16 | static_cast<uint32_t>(u16(value + 2));
    } else if (id == BODY || id == END_OF_BODY) {
      body = true;
      if (refused_) continue;
      // The name can come after the first bytes only from a sender that does not keep to the profile.
      if (!open_) open_ = sink_.begin(name_, size_);
      if (!open_ || (length > 0 && !sink_.write(value, length))) {
        if (open_) sink_.drop();
        open_ = false;
        refused_ = true;
      }
    }
  }

  if (refused_) {
    // A sender stops at an error, also in the middle of a file; what it had under way is left out until the last packet.
    reply(STORAGE_FULL);
    if (last) dropFile();
    return true;
  }
  if (!last) {
    reply(CONTINUE);
    return true;
  }
  if (!open_) {
    // Without a body it asks to delete the file.
    reply(body ? BAD_REQUEST : FORBIDDEN);
    dropFile();
    return true;
  }
  open_ = false;
  reply(sink_.end() ? SUCCESS : STORAGE_FULL);
  dropFile();
  return true;
}

}  // namespace btfiles
