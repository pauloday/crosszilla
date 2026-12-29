#include "HalSystem.h"

#include "Sim.h"

void HalSystem::begin() {}
void HalSystem::restart() { sim::restart(); }
bool HalSystem::getEegoUid(uint32_t&) { return false; }
void HalSystem::checkPanic() {}
void HalSystem::clearPanic() {}
std::string HalSystem::getPanicInfo(bool full) { return {}; }
bool HalSystem::isRebootFromPanic() { return false; }
