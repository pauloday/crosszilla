#pragma once

#include <HalStorage.h>

class Print;
class ZipFile;

class JpegToBmpConverter {
  static bool jpegFileToBmpStreamInternal(HalFile& jpegFile, Print& bmpOut, int targetWidth, int targetHeight,
                                          bool oneBit, bool crop = true, bool originalThresholds = false,
                                          bool gray8 = false, bool reducedDecode = false, Print* grayOut = nullptr,
                                          bool* grayWritten = nullptr);

 public:
  static bool jpegFileToBmpStream(HalFile& jpegFile, Print& bmpOut, bool crop = true, bool originalThresholds = false);
  // The same picture as 8-bit grayscale, with the same size and crop
  static bool jpegFileToGray8BmpStream(HalFile& jpegFile, Print& bmpOut, bool crop = true);
  // Convert to 1-bit BMP (black and white only, no grays) for fast home screen rendering
  // With `grayOut`, the same decode also writes the 8-bit copy there, as
  // jpegFileToGray8BmpStreamWithSize would. `grayWritten` says whether it did.
  static bool jpegFileTo1BitBmpStreamWithSize(HalFile& jpegFile, Print& bmpOut, int targetMaxWidth,
                                              int targetMaxHeight, Print* grayOut = nullptr,
                                              bool* grayWritten = nullptr);
  // Convert to an 8-bit grayscale BMP with the 1-bit thumbnail's size and crop
  static bool jpegFileToGray8BmpStreamWithSize(HalFile& jpegFile, Print& bmpOut, int targetMaxWidth,
                                               int targetMaxHeight);
};
