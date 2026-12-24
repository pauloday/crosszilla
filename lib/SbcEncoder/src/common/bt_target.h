// CrossFade: what the encoder's sources need of Bluedroid's common/bt_target.h, so that they build on their own.
#pragma once

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#ifndef FALSE
#define FALSE 0
#endif
#ifndef TRUE
#define TRUE (!FALSE)
#endif

#define SBC_ENC_INCLUDED TRUE
#define SBC_DEC_INCLUDED TRUE  // test/bt_audio only: the decoder is not in the firmware
#define BT_BLE_DYNAMIC_ENV_MEMORY FALSE
#define SBC_DYNAMIC_MEMORY FALSE
#define APPL_TRACE_EVENT(...) ((void)0)
