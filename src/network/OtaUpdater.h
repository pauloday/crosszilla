#pragma once

#include <cstddef>

// The firmware part of Check for updates. OTA_FIRMWARE_URL (platformio.ini) is one image that GitHub Actions replaces
// after every commit to main (.github/workflows/firmware.yml). It carries no version to compare: an image that is not
// the one running is the update.
class OtaUpdater {
  size_t processedSize = 0;
  size_t totalSize = 0;

 public:
  using ProgressCallback = void (*)(void* ctx);

  enum OtaUpdaterError {
    OK = 0,
    NO_UPDATE,
    HTTP_ERROR,
    INTERNAL_UPDATE_ERROR,
    WRONG_DEVICE_ERROR,
  };

  size_t getProcessedSize() const { return processedSize; }

  // 0 until the server has said it.
  size_t getTotalSize() const { return totalSize; }

  OtaUpdater() = default;
  static bool updatesConfigured();
  // Reads only the start of the image. OK: it is another build than the running one.
  OtaUpdaterError checkForUpdate();
  OtaUpdaterError installUpdate(ProgressCallback onProgress = nullptr, void* ctx = nullptr);
};
