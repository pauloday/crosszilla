#pragma once

// What the map showed last, kept on the card: the place at its middle (Web Mercator metres) and the zoom level.
namespace mapview {
bool load(double& mercX, double& mercY, int& step);
bool save(double mercX, double mercY, int step);
}  // namespace mapview
