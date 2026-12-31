#pragma once

#include <cstdint>
#include <string>

// What the script says about the outside of the reader, and how it drives it. Sim.cpp has the commands.
namespace sim {

// The folder that stands for the SD card, and the one that stands for the settings kept in flash.
const std::string& cardFolder();
const std::string& flashFolder();

int batteryPercent();
bool usbConnected();

// Every new picture on the panel.
void framePainted();

// The reader is off: the last picture stays. Returns when a key is pressed, by starting the program again.
[[noreturn]] void sleepUntilKey();
[[noreturn]] void restart();
bool wokenByKey();

// Input, in panel pixels of the screen as it is turned now. HalGPIO.cpp.
void touchDown(float x, float y);
void touchMove(float x, float y);
void touchUp();
enum class Key : uint8_t { Previous, Next, Home, Boot, Power };
void keyDown(Key key);
void keyUp(Key key);
void beginPass();

// Writes the panel as a gray PGM file, turned as the screen is now. HalDisplay.cpp.
bool savePicture(const std::string& path);

}  // namespace sim
