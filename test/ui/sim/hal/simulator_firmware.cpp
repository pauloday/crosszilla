#include "network/FirmwareFlasher.h"
#include "network/OtaBootSwitch.h"
#include "network/OtaUpdater.h"

// Updates: there is none, and nothing can be flashed.
namespace firmware_flash {
Result flashFromSdPath(const char*, ProgressCb, void*, bool) { return Result::WRITE_FAIL; }
Result validateImageFile(const char*, size_t) { return Result::WRITE_FAIL; }
bool isRunningImage(const uint8_t (&)[IMAGE_START_SIZE]) { return false; }
const char* resultName(Result) { return "UNSUPPORTED_IN_SIMULATOR"; }
}  // namespace firmware_flash

namespace ota_boot {
uint32_t computeSeqCrc(uint32_t) { return 0; }
bool switchTo(const esp_partition_t*) { return false; }
}  // namespace ota_boot

bool OtaUpdater::updatesConfigured() { return false; }
OtaUpdater::OtaUpdaterError OtaUpdater::checkForUpdate() { return NO_UPDATE; }
OtaUpdater::OtaUpdaterError OtaUpdater::installUpdate(ProgressCallback, void*) { return INTERNAL_UPDATE_ERROR; }
