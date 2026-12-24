#pragma once

#include <cstddef>
#include <cstdint>

namespace wiki {

// Random access to an archive's bytes: the card on the device, a plain file in the tests.
class Source {
 public:
  virtual ~Source() = default;
  virtual uint32_t size() = 0;
  // Reads exactly `length` bytes at `offset`. False: past the end, or the card failed.
  virtual bool read(uint32_t offset, void* out, size_t length) = 0;
};

}  // namespace wiki
