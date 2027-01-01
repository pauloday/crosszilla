#include "MapView.h"

#include <HalStorage.h>

#include <cmath>
#include <cstdio>
#include <string>

namespace {
constexpr char VIEW_FILE[] = "/.crosspoint/map_view.txt";
}

bool mapview::load(double& mercX, double& mercY, int& step) {
  std::string text;
  if (!Storage.exists(VIEW_FILE) || !Storage.readFileToString("MAP", VIEW_FILE, 128, text)) return false;
  double x = 0.0;
  double y = 0.0;
  if (std::sscanf(text.c_str(), "%lf %lf %d", &x, &y, &step) != 3) return false;
  if (!std::isfinite(x) || !std::isfinite(y)) return false;
  mercX = x;
  mercY = y;
  return true;
}

bool mapview::save(const double mercX, const double mercY, const int step) {
  char text[80];
  snprintf(text, sizeof(text), "%.3f %.3f %d\n", mercX, mercY, step);
  return Storage.writeFile(VIEW_FILE, text);
}
