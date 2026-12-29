#pragma once

#include <GfxRenderer.h>

#include <cstdint>
#include <vector>

#include "audio/BookLibrary.h"
#include "components/theme/Theme.h"

// Album, book and podcast pictures on the audio screens. A picture is cached as a thumbnail at each size it is drawn
// in (audio::cover). A frame only draws thumbnails that are there and asks for the others; the screen's loop then
// makes them one at a time, so keys and sound go on in between.
namespace audioart {

// Sizes in design px (designToLogical).
constexpr int LIST = 48;
constexpr int SHELF = 112;
constexpr int PLAYER = 144;
constexpr int SLEEP = 204;
constexpr int HOME = 209;
constexpr int BESIDE = 62;

// Panel pixels of a square of `design` px, the size audio::cover wants.
int panelPixels(const GfxRenderer& r, int design);

class Maker {
 public:
  void want(const audio::CoverRef& ref, int panelPx);
  // From loop(). True once when a batch is finished and something in it was made: draw again.
  bool step();
  bool busy() const { return !queue_.empty(); }
  void clear() { queue_.clear(); }

 private:
  struct Item {
    uint32_t key;
    audio::CoverRef ref;
    int size;
    bool retried;
  };
  std::vector<Item> queue_;
  std::vector<uint32_t> tried_;
  bool made_ = false;
};

// The thumbnail of `ref` for a square of `design` px: Art with its path in `path`, Pending when `maker` will make it,
// Missing when there is none.
Theme::ListRowSpec::Cover find(const GfxRenderer& r, const audio::CoverRef& ref, int design, Maker& maker, char* path,
                               size_t cap);

}  // namespace audioart

