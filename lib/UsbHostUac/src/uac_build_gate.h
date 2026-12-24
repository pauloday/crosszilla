/*
 * Only chips with the USB OTG controller have the ESP-IDF USB Host Library.
 * Elsewhere (the simulator) the sources compile to nothing.
 */
#pragma once

#if defined(ESP_PLATFORM)
#include "soc/soc_caps.h"
#endif

#if defined(ESP_PLATFORM) && defined(SOC_USB_OTG_SUPPORTED) && SOC_USB_OTG_SUPPORTED
#define UAC_HOST_BUILD 1
#else
#define UAC_HOST_BUILD 0
#endif
