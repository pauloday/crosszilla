#pragma once

// Classic Bluetooth behind a small C interface: audio (A2DP source, AVRCP), and receiving files (Object Push).
//
// The implementation (scripts/classic_bt/main/cf_bt.c) is compiled together with ESP-IDF's Bluedroid host and the
// ESP32-S31's BR/EDR controller into one prebuilt archive, lib/ClassicBt/esp32s31/cf_libbredr_app.a, in which every
// symbol but the cf_bt_* ones below is local. The firmware's own Bluetooth library (NimBLE and the LE controller,
// for the page turner) therefore stays as it is. The two use the same radio: only one may be started at a time.
//
// Threads: every call is made from one task (the link's), except cf_bt_send(). The callback runs on the Bluetooth
// host's task and must only copy the event away.

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  CF_BT_EV_READY = 0,     // ok: the audio profile and its SBC endpoint are registered; connecting is possible
  CF_BT_EV_FOUND,         // addr, cod, rssi, name (may be ""): an audio device answered the search
  CF_BT_EV_SCAN,          // ok: 1 the search runs, 0 it ended
  CF_BT_EV_NAME,          // addr, ok, name: answer to cf_bt_ask_name()
  CF_BT_EV_AUTH,          // addr, ok, code (the stack's status), name: pairing ended
  CF_BT_EV_PASSKEY,       // addr: the device asks for a passkey (not supported)
  CF_BT_EV_LINK,          // addr, ok (cf_bt_link_t), handle, mtu, code (1: the link was lost)
  CF_BT_EV_CONFIG,        // handle, sbc: the agreed SBC configuration
  CF_BT_EV_CONFIG_REPLY,  // ok: cf_bt_configure() took effect
  CF_BT_EV_CTRL,          // code (cf_bt_ctrl_t), ok: answer to cf_bt_media()
  CF_BT_EV_AUDIO,         // ok: 1 media started, 0 suspended (by either side)
  CF_BT_EV_CONTROL,       // ok: the remote-control channel came up / went down
  CF_BT_EV_VOLUME,        // code 0..127: the device's own volume, now or after a change (it takes absolute volume)
  CF_BT_EV_VOLUME_SET,    // code 0..127: the volume the device set after cf_bt_volume()
  CF_BT_EV_KEY,           // code: AVRCP passthrough code pressed on the device
  CF_BT_EV_DELAY,         // code: the device's reported delay, in 1/10 ms
  CF_BT_EV_FILES_READY,   // ok: others can find the reader and send it files; else code is the stack's status
} cf_bt_event_type_t;

typedef enum { CF_BT_LINK_DOWN = 0, CF_BT_LINK_CONNECTING, CF_BT_LINK_UP, CF_BT_LINK_DISCONNECTING } cf_bt_link_t;

typedef enum { CF_BT_CHECK = 1, CF_BT_PLAY = 2, CF_BT_SUSPEND = 3 } cf_bt_ctrl_t;

// Bits as in the A2DP specification's SBC codec information element.
typedef struct {
  uint8_t rates;      // 8: 16 kHz, 4: 32, 2: 44.1, 1: 48
  uint8_t modes;      // 8: mono, 4: dual channel, 2: stereo, 1: joint stereo
  uint8_t blocks;     // 8: 4 blocks, 4: 8, 2: 12, 1: 16
  uint8_t subbands;   // 2: 4 subbands, 1: 8
  uint8_t alloc;      // 2: SNR, 1: loudness
  uint8_t minBitpool;
  uint8_t maxBitpool;
} cf_bt_sbc_t;

typedef struct {
  uint8_t type;  // cf_bt_event_type_t
  uint8_t ok;
  uint8_t addr[6];
  int8_t rssi;
  uint16_t handle;
  uint16_t mtu;
  uint32_t code;
  uint32_t cod;
  cf_bt_sbc_t sbc;
  char name[32];
} cf_bt_event_t;

typedef void (*cf_bt_callback_t)(const cf_bt_event_t* ev);

int cf_bt_start(const char* localName, cf_bt_callback_t cb);  // 0, or the ESP-IDF error; blocks for some 100 ms
const char* cf_bt_failed_step(void);  // the step cf_bt_start() failed at, for the log
void cf_bt_stop(void);  // everything down and its memory given back; blocks
int cf_bt_running(void);

int cf_bt_search(int seconds);  // looks for audio devices (up to 60 s)
int cf_bt_search_stop(void);
int cf_bt_connect(const uint8_t addr[6]);
int cf_bt_disconnect(const uint8_t addr[6]);
int cf_bt_ask_name(const uint8_t addr[6]);
int cf_bt_configure(uint16_t handle, const cf_bt_sbc_t* one);  // asks for one exact configuration
int cf_bt_media(int ctrl);                                     // cf_bt_ctrl_t; the answer is CF_BT_EV_CTRL
int cf_bt_volume(uint8_t v127);
int cf_bt_bonded(uint8_t (*addrs)[6], int max);
int cf_bt_unpair(const uint8_t addr[6]);

// One packet of whole SBC frames. 0: taken. 1: the stack's queue is full (try later). -1: not possible now.
int cf_bt_send(uint16_t handle, const uint8_t* sbc, uint16_t octets, uint16_t frames, uint32_t timestamp);

// Receiving files, instead of audio: cf_bt_files_start() is another cf_bt_start(), and cf_bt_stop() ends both. The reader
// can be found by any device until then, and a device that sends has to pair. What it sends is OBEX, which the caller
// reads and answers. These two are called on the Bluetooth host's task, one at a time and in order. data() may wait: the
// sender waits too then.
typedef struct {
  void (*link)(int up);  // a sender connected or left
  void (*data)(const uint8_t* bytes, uint16_t length);
} cf_bt_files_t;
int cf_bt_files_start(const char* localName, cf_bt_callback_t cb, const cf_bt_files_t* files);
int cf_bt_files_answer(const uint8_t* bytes, uint16_t length);  // 0: sent to the one that is connected

#ifdef __cplusplus
}
#endif
