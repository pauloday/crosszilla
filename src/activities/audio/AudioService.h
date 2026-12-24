#pragma once

#include <ArduinoJson.h>

#include "audio/AudioConfig.h"

// The player as a service of the firmware: it goes on whatever screen is open. main.cpp calls these; the player itself
// is audio::Player.
namespace audioservice {

#if CROSSFADE_AUDIO

// At start-up, once the card is mounted: the folders audio lives in.
void makeFolders();
// Before another part of the firmware takes the USB port or the card (USB Drive): what plays is paused and saved.
// True when the USB port has already been a host for earphones, which only a restart gives back.
bool releaseForUsbDrive();
// Tells the Bluetooth link whether an audio screen is open, so a remembered device is connected in time for a play.
void screenOpen(bool open);
// What is loaded in the player, for the start after a sleep (activities/ScreenState.h), and that loaded again, paused.
void keep(JsonObject out);
void reopen(JsonObjectConst in);

#endif

}  // namespace audioservice
