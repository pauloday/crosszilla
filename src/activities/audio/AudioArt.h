#pragma once

#include <GfxRenderer.h>

#include <cstdint>
#include <vector>

#include "audio/AudioConfig.h"
#include "audio/BookLibrary.h"
#include "components/themes/BaseTheme.h"

#if CROSSFADE_AUDIO

// Album, book and podcast pictures on the audio screens. A picture is cached as a thumbnail at each size it is drawn
// in (audio::cover). A frame only draws thumbnails that are there and asks for the others; the screen's loop then
// makes them one at a time, so keys and sound go on in between.
namespace audioart {

// Sizes in design px (designToLogical).
constexpr int LIST = 48;
constexpr int PLAYER = 204;       // one line of title and one under it
constexpr int PLAYER_SMALL = 176;  // a line or two more
constexpr int PLAYER_LEAST = 144;  // a long title with a chapter line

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
BaseTheme::ListRowSpec::Cover find(const GfxRenderer& r, const audio::CoverRef& ref, int design, Maker& maker,
                                   char* path, size_t cap);

}  // namespace audioart

#endif
