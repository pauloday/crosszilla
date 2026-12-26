#pragma once

#include <I18n.h>

#include <cstddef>
#include <cstdint>

// The sections of the settings list, in display order. End doubles as
// "no section" where one is optional.
enum class SettingsSection : uint8_t { General, Display, Controls, Library, Network, Audio, End };

inline constexpr size_t SETTINGS_SECTION_COUNT = static_cast<size_t>(SettingsSection::End);

inline constexpr StrId SETTINGS_SECTION_TITLES[SETTINGS_SECTION_COUNT] = {
    StrId::STR_SETTINGS_GENERAL, StrId::STR_CAT_DISPLAY, StrId::STR_CAT_CONTROLS,
    StrId::STR_LIBRARY,          StrId::STR_SETTINGS_NETWORK,  StrId::STR_AUDIO,
};
