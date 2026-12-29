#pragma once

#include <cstddef>
#include <cstdint>

// The sections of the settings list, in display order. End doubles as
// "no section" where one is optional.
enum class SettingsSection : uint8_t { General, Display, Controls, Library, Network, Audio, End };

inline constexpr size_t SETTINGS_SECTION_COUNT = static_cast<size_t>(SettingsSection::End);
