#include "ReaderFontSizes.h"

#include <cmath>
#include <cstdlib>
#include <iterator>
#include <numeric>

#include "BoardFontSizes.h"
#include "components/UITheme.h"

std::vector<uint8_t> readerFontPointSizes(const SdCardFontRegistry* registry, const char* sdFamilyName) {
  if (registry && sdFamilyName && sdFamilyName[0] != '\0') {
    if (const auto* family = registry->findFamily(sdFamilyName)) {
      if (family->vector) {
        std::vector<uint8_t> sizes(MAX_VECTOR_READER_POINT_SIZE - MIN_VECTOR_READER_POINT_SIZE + 1);
        std::iota(sizes.begin(), sizes.end(), MIN_VECTOR_READER_POINT_SIZE);
        return sizes;
      }
      auto sizes = family->availableSizes();
      if (!sizes.empty()) return sizes;
    }
  }
  return {std::begin(BUILTIN_READER_SIZES), std::end(BUILTIN_READER_SIZES)};
}

uint8_t snapToNearestPointSize(const uint8_t* sizes, const size_t count, const uint8_t pt) {
  if (!sizes || count == 0) return pt;

  uint8_t best = sizes[0];
  uint8_t bestDelta = best > pt ? best - pt : pt - best;
  for (size_t i = 1; i < count; i++) {
    const uint8_t delta = sizes[i] > pt ? sizes[i] - pt : pt - sizes[i];
    // Strictly-less keeps the smaller size on a tie, since `sizes` is ascending.
    if (delta < bestDelta) {
      best = sizes[i];
      bestDelta = delta;
    }
  }
  return best;
}

namespace {
float realPoints(const uint8_t pt) {
  return pt * RASTER_POINTS_DPI / static_cast<float>(BoardConfig::DEFAULT_DEVICE.pixelsPerInch);
}
}  // namespace

bool readerSizesInRealPoints() {
  return BoardConfig::DEFAULT_DEVICE.pixelsPerInch != 0 && UITheme::getInstance().isKaft();
}

int readerSizeLabel(const uint8_t pt) {
  return readerSizesInRealPoints() ? static_cast<int>(lroundf(realPoints(pt))) : pt;
}

std::vector<uint8_t> readerSizeSteps(const std::vector<uint8_t>& sizes) {
  if (!readerSizesInRealPoints() || sizes.empty()) return sizes;
  std::vector<uint8_t> steps;
  const float pixelsPerPoint = BoardConfig::DEFAULT_DEVICE.pixelsPerInch / RASTER_POINTS_DPI;
  for (int real = readerSizeLabel(sizes.front()); real <= readerSizeLabel(sizes.back()); ++real) {
    const auto target = static_cast<uint8_t>(std::clamp(lroundf(real * pixelsPerPoint), 1L, 255L));
    const uint8_t pick = snapToNearestPointSize(sizes, target);
    if (steps.empty() || steps.back() != pick) steps.push_back(pick);
  }
  return steps;
}

int readerSizeStepIndex(const std::vector<uint8_t>& steps, const uint8_t pt) {
  if (steps.empty()) return 0;
  const int label = readerSizeLabel(pt);
  for (size_t i = 0; i < steps.size(); ++i) {
    if (readerSizeLabel(steps[i]) == label) return static_cast<int>(i);
  }
  const uint8_t nearest = snapToNearestPointSize(steps, pt);
  return static_cast<int>(std::find(steps.begin(), steps.end(), nearest) - steps.begin());
}
