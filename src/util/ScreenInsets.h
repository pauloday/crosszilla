#pragma once

#include <cstddef>
#include <cstdint>

// Panel pixels the case hides on each edge, in the panel's portrait frame. The
// saved values are written into BoardConfig::ACTIVE.viewableInsets at boot, so
// every inset reader follows. Call from the UI task only. The caller redraws,
// and an open reader must reopen its section (compare revision()).
namespace screeninsets {

struct Insets {
  uint8_t top = 0;
  uint8_t right = 0;
  uint8_t bottom = 0;
  uint8_t left = 0;
};

// The values in effect now.
Insets current();

// Call once after SETTINGS.loadFromFile().
void applyFromSettings();

// Applies at once, each value clamped to 0..CrossPointSettings::MAX_SCREEN_INSET.
// The values are only remembered in memory until save(), so a screen can step
// them without writing the SD card on every tap.
void set(Insets insets);

// Writes the values in effect to settings. Values equal to the board default are
// stored as "default" so a corrected profile in a later firmware still reaches
// this reader.
void save();

// Panel px as design px (two to one): "2.5" for 5, "3" for 6. `size` of 8 is plenty.
void formatDesignPx(uint8_t panelPx, char* out, size_t size);

// Increases on every change.
uint32_t revision();

}  // namespace screeninsets
