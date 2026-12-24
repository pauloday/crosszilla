#pragma once

#include "components/NavStrip.h"

// ESP.restart() with an RTC_NOINIT flag that survives the reboot, so setup()
// skips the boot splash and routes straight to a destination. Used to clear
// heap fragmentation accumulated during a wifi session. The live frontlight
// state rides along in the same flag so the reboot is invisible: the light
// comes back exactly as it was, regardless of the Restore Light on Wake
// preference.

void silentRestart();                // home screen
void silentRestartToReader();        // currently-open EPUB (APP_STATE.openEpubPath)
void silentRestartToSettings();      // Settings > Network
void silentRestartToSettingsList();  // Settings root list
void silentRestartToUsbDrive();     // USB Drive, after the port was a host for earphones
void silentRestartToAudio();        // the audio home
// Reboot into the File Transfer > Join Network flow on a pristine heap, so the
// WiFi + TLS working set has the contiguous RAM it needs on tight boards. A
// no-op on touch boards (a soft reset would cycle their externally-powered
// rails); the caller then proceeds without a reboot.
void silentRestartToJoinNetwork();

// While a tap on the icon strip closes a screen: a restart on the way out goes to that place instead. NOWHERE ends it.
void setSilentRestartPlace(navstrip::Place place);

// Reboots immediately after an activity releases exclusive raw storage. The
// RTC target ensures setup() lands on Home (or the tapped place) instead of resuming a reader.
// The note draws, so the caller holds the render lock or passes false.
void restartToHomeAfterStorageHandoff(bool showNote);
