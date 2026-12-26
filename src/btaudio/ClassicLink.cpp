// Classic Bluetooth audio: ordinary headphones and speakers as the Bluetooth output of a reader with an ESP32-S31.
// The audio engine sees an audio::LeLink (one device on lane 0, both channels), and the rest of the firmware the
// functions of BluetoothRadio.h.
//
// One task ("bt_link") owns everything about the radio: it takes the asks of the screens and the player (atomics), the
// Bluetooth stack's events (a queue, lib/ClassicBt/include/cf_bt.h) and the clock, and moves on in small steps, none of
// which waits for the headphones. A second task ("bt_send") codes the sound and hands the packets to the stack while a
// stream runs.
//
// One radio: the page turner's Bluetooth (NimBLE, another Bluetooth library altogether), this, Wi-Fi, and the receiver
// of files (src/btfiles), which uses the same library as this.
// They take turns: radioClaimed() keeps the page turner off, and Wi-Fi's start shuts this down first (the esp_wifi_*
// wraps at the end).

#ifndef SIMULATOR

#include <Arduino.h>
#include <Preferences.h>
#include <cf_bt.h>
#include <esp_bt.h>
#include <esp_heap_caps.h>
#include <esp_intr_alloc.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "BluetoothRadio.h"
#include "KnownDevices.h"
#include "Reconnect.h"
#include "SbcStream.h"
#include "audio/AudioLog.h"
#include "audio/AudioOutput.h"
#include "audio/AudioPlayer.h"
#include "audio/AudioSettings.h"
#include "audio/LeAudioLink.h"
#include "btfiles/FileReceiver.h"
#include "util/BackgroundService.h"

namespace {

using audio::LeBudState;
using audio::LeLinkStatus;
using audio::log::trace;

constexpr const char* kLocalName = "CrossFade reader";
constexpr uint32_t kTurnerWaitMs = 6000;     // the page turner's Bluetooth going off
constexpr uint32_t kReadyWaitMs = 4000;      // the stack's audio profile coming up
constexpr uint32_t kConnectWaitMs = 25000;   // paging, pairing and the audio channel
constexpr uint32_t kStreamWaitMs = 6000;     // the headphones taking the stream
constexpr uint32_t kSearchSeconds = 10;
constexpr uint32_t kNameWaitMs = 5000;       // one device's name
constexpr uint32_t kNamesMaxMs = 12000;      // all of them, after a search
constexpr uint32_t kUnusedOffMs = 60000;     // nothing connected and nothing asked: the radio goes off
constexpr uint32_t kIdleOffMs = 600000;      // connected without a sound
constexpr uint32_t kReconnectMs = 120000;
constexpr uint32_t kOpenDelayMs = 1000;      // a player screen opened: the radio starts once it is drawn
constexpr uint32_t kLeftOffMs = 120000;      // ... and it was left without a play
constexpr uint32_t kEchoMs = 1500;           // a volume report this soon after a write is its echo
constexpr uint32_t kStatsEveryMs = 10000;
// Measured on the page turner's stack, 35 KB went (lib/BlePageTurner/src/RadioPolicy.h); classic Bluetooth's host puts
// what it can into PSRAM as well (scripts/classic_bt/sdkconfig.defaults) but has more tasks. Under this the stack's own
// allocations would fail half way.
constexpr uint32_t kMinFree = 56000;
constexpr uint32_t kMinLargest = 16000;

// --- Asks (any task) ---------------------------------------------------------------------------------------------
std::atomic<bool> s_cmdConnect{false}, s_cmdOff{false}, s_cmdStart{false}, s_cmdStop{false}, s_cmdForget{false},
    s_cmdDiscover{false}, s_cmdOpen{false};
std::atomic<int> s_cmdChoose{-1};
std::atomic<int> s_wantVcs{-1};
std::atomic<bool> s_volumeDirty{false};
std::atomic<int> s_key{0};  // a key of the headphones, for the main loop

// --- Said by the task (any task reads) -----------------------------------------------------------------------------
std::atomic<bool> s_claim{false};           // the radio is held or wanted
std::atomic<bool> s_pageTurnerDown{false};
std::atomic<bool> s_wifiBlock{false};
std::atomic<bool> s_lent{false};  // to the file receiver (src/btfiles)
std::atomic<bool> s_wifiRan{false};
std::atomic<bool> s_busy{false};
std::atomic<bool> s_playerOpen{false};
std::atomic<uint32_t> s_lastSoundMs{0};

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
LeLinkStatus s_status;                       // under s_mux
btaudio::known::Row s_rows[btaudio::known::kListMax];  // under s_mux
int s_nrows = 0;                             // under s_mux
TaskHandle_t s_task = nullptr;
std::atomic<bool> s_taskMaking{false};

// --- The task's own --------------------------------------------------------------------------------------------------
QueueHandle_t s_events = nullptr;
btaudio::known::Store s_store;
std::atomic<bool> s_loaded{false};
btaudio::known::Nearby s_near[btaudio::known::kListMax];
int s_nNear = 0;

enum class Radio : uint8_t { Off, WaitTurner, Starting, Up };
enum class Link : uint8_t { Down, Connecting, Up, Dropping };
enum class Stream : uint8_t { None, Checking, Starting, On, Suspending };
Radio s_radio = Radio::Off;
Link s_link = Link::Down;
Stream s_stream = Stream::None;
uint32_t s_radioAt = 0, s_linkAt = 0, s_streamAt = 0, s_streamAskAt = 0, s_retryAt = 0, s_usedAt = 0;

bool s_wantConnect = false;
bool s_wantStream = false;
bool s_wantDiscover = false;
bool s_streamOnItsOwn = false;  // the player no longer waits in its play: LeLinkStatus::autoStreams tells it
bool s_failSaid = false;
bool s_byOpen = false;       // connected because a player was opened, no play since
uint32_t s_openAt = 0, s_leftAt = 0;

bool s_searching = false;    // the inquiry runs
bool s_naming = false;       // names are being asked for after it
int s_nameAt = -1;
uint32_t s_nameAskedAt = 0, s_namingSince = 0;

uint8_t s_peer[6] = {};      // connected, or being connected
uint16_t s_handle = 0, s_mtu = 0;
bool s_haveConfig = false;
cf_bt_sbc_t s_config = {};
btaudio::Reconnect s_rc;

// Volume. Until the headphones have confirmed a volume the reader set, the sound itself is turned down (softVcs), so
// nothing starts loud on headphones left at full volume.
bool s_absolute = false;     // they report (and take) an absolute volume
bool s_confirmed = false;    // ... and have confirmed one
int s_sent127 = -1;
uint32_t s_sentAt = 0;
std::atomic<int32_t> s_gainQ15{0};

// --- The sound path --------------------------------------------------------------------------------------------------
btaudio::PcmPacer s_pacer;
btaudio::SbcPacker s_packer;
void* s_soundMem = nullptr;
TaskHandle_t s_sendTask = nullptr;
std::atomic<bool> s_streaming{false};
std::atomic<bool> s_sending{false};  // the send task is inside a pass
struct SendStats {
  std::atomic<uint32_t> packets{0}, full{0}, refused{0}, codeUs{0}, codeMaxUs{0};
} s_sendStats;

// Something else has the radio.
bool barred() { return s_wifiBlock.load() || s_lent.load(); }

uint32_t nowMs() { return static_cast<uint32_t>(millis()); }
bool past(const uint32_t since, const uint32_t ms) { return nowMs() - since >= ms; }

void copyText(char* dst, const size_t cap, const char* src) {
  size_t n = 0;
  for (; src && src[n] && n + 1 < cap; n++) dst[n] = src[n];
  dst[n] = '\0';
}
void addrText(const uint8_t a[6], char out[18]) {
  snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", a[0], a[1], a[2], a[3], a[4], a[5]);
}
btaudio::known::Addr toKnown(const uint8_t a[6]) {
  btaudio::known::Addr k{};
  memcpy(k.val, a, 6);
  return k;
}
// By address only: two headphones of one model have one name and are two devices.
int findKnown(const uint8_t a[6]) { return btaudio::known::find(s_store, 0, toKnown(a), ""); }
const btaudio::known::Device* chosen() { return s_store.current >= 0 ? &s_store.dev[s_store.current] : nullptr; }

bool wiredChosen() { return !audio::Output::earbudsFor(audio::settings().output); }
bool refusedForWired(const char* what) {
  if (!wiredChosen()) return false;
  trace("bt: %s refused: the wired USB-C output is chosen", what);
  return true;
}

// --- Status ----------------------------------------------------------------------------------------------------------
template <typename F>
void edit(F change) {
  portENTER_CRITICAL(&s_mux);
  change(s_status);
  s_status.version++;
  portEXIT_CRITICAL(&s_mux);
}

void state(const LeBudState st, const char* detail, const bool notSeen = false) {
  char d[sizeof(audio::LeBudStatus::detail)];
  copyText(d, sizeof(d), detail);
  edit([&](LeLinkStatus& s) {
    audio::LeBudStatus& b = s.bud[0];
    b.state = st;
    b.notSeen = notSeen;
    memcpy(b.detail, d, sizeof(d));
    if (st == LeBudState::Absent || st == LeBudState::Failed) {
      b.volumeSet = false;
      b.security = audio::LeSecurity::None;
      b.volume = -1;
    }
  });
}

// The chosen device's name and the list, after any change of the store, the last search or a name.
void showDevices() {
  btaudio::known::Row rows[btaudio::known::kListMax];
  // A marker no remembered device has, so that rows are matched by address and never by name.
  for (int i = 0; i < s_nNear; i++) s_near[i].quirk = 0xFF;
  const int n = btaudio::known::build_rows(s_store, s_near, s_nNear, rows, btaudio::known::kListMax);
  for (int i = 0; i < n; i++) {
    if (rows[i].name[0]) continue;
    const btaudio::known::Addr& a = rows[i].known >= 0 ? s_store.dev[rows[i].known].chosen : s_near[rows[i].near].addr;
    char t[18];
    addrText(a.val, t);
    copyText(rows[i].name, sizeof(rows[i].name), t);
  }
  char name[32] = "";
  for (int i = 0; i < n; i++)
    if (rows[i].chosen) copyText(name, sizeof(name), rows[i].name);
  portENTER_CRITICAL(&s_mux);
  memcpy(s_rows, rows, sizeof(rows));
  s_nrows = n;
  memcpy(s_status.name, name, sizeof(name));
  s_status.saved = s_store.current >= 0;
  s_status.version++;
  portEXIT_CRITICAL(&s_mux);
}

void load() {  // NVS; the first caller is setup(), before any other task asks (main.cpp)
  if (s_loaded.load()) return;
  Preferences p;
  btaudio::known::reset(s_store);
  if (p.begin("bt_audio", true)) {
    btaudio::known::Store st;
    if (p.getBytesLength("known") == sizeof(st) && p.getBytes("known", &st, sizeof(st)) == sizeof(st) &&
        btaudio::known::valid(st))
      s_store = st;
    p.end();
  }
  edit([](LeLinkStatus& s) {
    s.available = true;
    s.radio = true;
    s.single = true;
  });
  showDevices();
  s_loaded = true;
}

void save() {
  Preferences p;
  if (!p.begin("bt_audio", false)) return;
  p.putBytes("known", &s_store, sizeof(s_store));
  p.end();
}

void showBusy() {
  s_busy = (s_radio != Radio::Off && s_radio != Radio::Up) || s_link == Link::Connecting || s_link == Link::Dropping ||
           s_stream == Stream::Checking || s_stream == Stream::Starting || s_searching || s_naming || s_rc.active();
}

void showDiscovering(const bool on) {
  bool was = false;
  portENTER_CRITICAL(&s_mux);
  was = s_status.discovering;
  if (was != on) {
    s_status.discovering = on;
    s_status.version++;
  }
  portEXIT_CRITICAL(&s_mux);
}

void showReconnect() {
  const audio::LeReconnect now = s_rc.active()   ? audio::LeReconnect::Looking
                                 : s_rc.gaveUp() ? audio::LeReconnect::GaveUp
                                                 : audio::LeReconnect::None;
  bool same = true;
  portENTER_CRITICAL(&s_mux);
  same = s_status.reconnect == now;
  portEXIT_CRITICAL(&s_mux);
  if (!same) edit([now](LeLinkStatus& s) { s.reconnect = now; });
}

void showUnavailable(const char* why, const bool memory) {
  char w[sizeof(LeLinkStatus::why)];
  copyText(w, sizeof(w), why);
  edit([&](LeLinkStatus& s) {
    s.available = w[0] == '\0';
    s.lowMemory = memory;
    memcpy(s.why, w, sizeof(w));
  });
}

// --- Volume
// ------------------------------------------------------------------------------------------------------------ Volume
// in software, for a device without a volume control of its own: the sound is scaled by (v / 255)^2. 255 is unity.
void setSoft(const int vcs) {
  const int32_t v = vcs < 0 ? 0 : vcs > 255 ? 255 : vcs;
  s_gainQ15 = (v * v * 32768 + 32512) / 65025;
}

void applyVolume() {
  if (s_link != Link::Up || !s_volumeDirty.exchange(false)) return;
  const int want = s_wantVcs.load();
  if (want < 0) return;
  if (!s_confirmed) setSoft(want);
  if (s_absolute) {
    const int v = (want * 127 + 127) / 255;
    if (cf_bt_volume(static_cast<uint8_t>(v)) == 0) {
      s_sent127 = v;
      s_sentAt = nowMs();
    }
    return;
  }
  edit([want](LeLinkStatus& s) {
    s.softVolume = true;
    s.bud[0].volume = want;
    s.bud[0].volumeByBud = false;
    s.bud[0].volumeChanges++;
  });
}

void volumeReported(const int v127, const bool answer) {
  const bool first = !s_absolute;
  s_absolute = true;
  const int vcs = (v127 * 255 + 63) / 127;
  if (answer) {
    if (!s_confirmed) trace("bt: the headphones' own volume is used (now %d of 127)", v127);
    s_confirmed = true;
    s_gainQ15 = 32768;
  }
  const bool echo = answer || first || v127 == s_sent127 || (s_sent127 >= 0 && !past(s_sentAt, kEchoMs));
  if (first) s_volumeDirty = true;  // theirs may be anything: the reader's is set
  if (!echo) {
    s_sent127 = -1;
    s_wantVcs = vcs;
    // Changed on the headphones, which take their own volume then: no second turning down by the reader.
    if (s_confirmed) s_gainQ15 = 32768;
  }
  edit([&](LeLinkStatus& s) {
    s.softVolume = !s_confirmed;
    s.bud[0].volume = vcs;
    s.bud[0].volumeByBud = !echo;
    s.bud[0].volumeChanges++;
  });
}

// --- The sound path --------------------------------------------------------------------------------------------------
void sendTask(void*) {
  static int16_t pcm[btaudio::PcmPacer::kChunk * 2];
  for (;;) {
    if (!s_streaming.load()) {
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);  // streamOn() wakes it
      continue;
    }
    s_sending = true;
    // At most what a full patience holds, so a stop is not kept waiting.
    for (int n = 0; n < 40 && s_streaming.load() && s_pacer.take(esp_timer_get_time(), pcm); n++) {
      const int64_t t0 = esp_timer_get_time();
      const bool complete = s_packer.add(pcm);
      const uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - t0);
      s_sendStats.codeUs += us;
      if (us > s_sendStats.codeMaxUs.load()) s_sendStats.codeMaxUs = us;
      if (!complete) continue;
      const int r = cf_bt_send(s_handle, s_packer.data(), static_cast<uint16_t>(s_packer.octets()),
                               static_cast<uint16_t>(s_packer.frames()), s_packer.timestamp());
      if (r == 0)
        s_sendStats.packets++;
      else if (r > 0)
        s_sendStats.full++;  // the radio has not kept up for a third of a second: this packet is left out
      else
        s_sendStats.refused++;
    }
    s_sending = false;
    vTaskDelay(pdMS_TO_TICKS(4));
  }
}

bool soundReady() {
  if (!s_soundMem) {
    const size_t need = btaudio::PcmPacer::bytes() + btaudio::SbcPacker::bytes();
    s_soundMem = heap_caps_aligned_alloc(16, need, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_soundMem) return false;
    s_pacer.init(s_soundMem);
    s_packer.init(static_cast<uint8_t*>(s_soundMem) + btaudio::PcmPacer::bytes());
  }
  // Core 1, above the engine's block task (5): it wakes every 4 ms for well under one. No flash calls: PSRAM stack.
  if (!s_sendTask && xTaskCreatePinnedToCoreWithCaps(sendTask, "bt_send", 4096, nullptr, 6, &s_sendTask, 1,
                                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
    s_sendTask = nullptr;
  return s_sendTask != nullptr;
}

void soundOff() {
  s_streaming = false;
  for (int i = 0; i < 100 && s_sending.load(); i++) vTaskDelay(pdMS_TO_TICKS(2));
}

void logStats() {
  static uint32_t at = 0;
  if (!s_streaming.load() || !past(at, kStatsEveryMs)) return;
  at = nowMs();
  const uint32_t packets = s_sendStats.packets.exchange(0), full = s_sendStats.full.exchange(0),
                 refused = s_sendStats.refused.exchange(0), us = s_sendStats.codeUs.exchange(0),
                 most = s_sendStats.codeMaxUs.exchange(0);
  const auto p = s_pacer.takeStats();
  audio::log::line("bt 10 s: %lu packets of %d frames, left out %lu, refused %lu | late %lu, gaps %lu, resyncs %lu | "
                   "coding %lu ms, longest frame %lu us | internal RAM free %u, lowest %u",
                   (unsigned long)packets, s_packer.framesPerPacket(), (unsigned long)full, (unsigned long)refused,
                   (unsigned long)p.late, (unsigned long)p.gaps, (unsigned long)p.resyncs, (unsigned long)(us / 1000),
                   (unsigned long)most, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                   (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
}

// --- Stream -----------------------------------------------------------------------------------------------------------
void askMedia(const int ctrl, const Stream next) {
  s_stream = next;
  s_retryAt = nowMs();
  cf_bt_media(ctrl);  // refused: asked again by step()
}

void beginStream() {
  if (s_link != Link::Up || !s_haveConfig || s_stream != Stream::None) return;
  s_streamAt = nowMs();
  state(LeBudState::Starting, "starting the sound");
  askMedia(CF_BT_CHECK, Stream::Checking);
}

void streamOn() {
  btaudio::SbcConfig c;
  c.joint = (s_config.modes & 1) != 0;
  c.bitpool = s_config.maxBitpool < btaudio::kBestBitpool ? s_config.maxBitpool : btaudio::kBestBitpool;
  c.mtu = s_mtu;
  if (!soundReady() || !s_packer.configure(c)) {
    trace("bt: the stream cannot run (bitpool %u, channel %u octets)", c.bitpool, c.mtu);
    s_wantStream = false;
    askMedia(CF_BT_SUSPEND, Stream::Suspending);
    return;
  }
  s_pacer.start(esp_timer_get_time());
  s_stream = Stream::On;
  s_lastSoundMs = nowMs();
  s_streaming = true;
  xTaskNotifyGive(s_sendTask);
  // The play that asked waits 3 s in place (AudioOutputLe.cpp); after that it goes on when autoStreams moves.
  const bool own = s_streamOnItsOwn || past(s_streamAskAt, 2500);
  s_streamOnItsOwn = false;
  state(LeBudState::Streaming, "");
  if (own) edit([](LeLinkStatus& s) { s.autoStreams++; });
  trace("bt: sound on: SBC 48 kHz %s, bitpool %u, %d octets a frame, %d frames a packet (channel %u) | internal RAM "
        "free %u, largest %u",
        c.joint ? "joint stereo" : "stereo", c.bitpool, s_packer.frameOctets(), s_packer.framesPerPacket(), s_mtu,
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

void streamEnded(const char* why) {
  const bool was = s_stream != Stream::None;
  soundOff();
  s_stream = Stream::None;
  if (was) trace("bt: sound off (%s)", why);
  if (s_link == Link::Up) state(LeBudState::Connected, "");
}

void suspended(const char* why) {
  streamEnded(why);
  if (s_wantStream) beginStream();  // a play was asked meanwhile
}

// --- Radio and link ---------------------------------------------------------------------------------------------------
void onBtEvent(const cf_bt_event_t* ev) {  // the Bluetooth host's task
  if (s_events) xQueueSend(s_events, ev, 0);
}

void clearLink() {
  s_link = Link::Down;
  s_handle = s_mtu = 0;
  s_haveConfig = false;
  s_absolute = s_confirmed = false;
  s_sent127 = -1;
  s_gainQ15 = 0;
  edit([](LeLinkStatus& s) { s.softVolume = false; });
}

void giveUp(const char* why, const bool memory) {
  trace("bt: Bluetooth did not start: %s | internal RAM free %u, largest %u", why,
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
  if (s_radio != Radio::Off && s_radio != Radio::WaitTurner) cf_bt_stop();
  s_radio = Radio::Off;
  s_claim = false;
  s_wantConnect = s_wantStream = s_wantDiscover = false;
  s_rc.cancel();
  showDiscovering(false);
  state(LeBudState::Failed, why);
  showUnavailable(why, memory);  // Connect tries again
}

void startRadio() {
  const uint32_t freeNow = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const uint32_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  if (freeNow < kMinFree || largest < kMinLargest) {
    char w[48];
    snprintf(w, sizeof(w), "Not enough memory: %u KB free, %u KB needed", (unsigned)(freeNow / 1024),
             (unsigned)(kMinFree / 1024));
    giveUp(w, true);
    return;
  }
  if (!s_events) s_events = xQueueCreateWithCaps(64, sizeof(cf_bt_event_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!s_events) {
    giveUp("Not enough memory", true);
    return;
  }
  xQueueReset(s_events);
  const uint32_t t0 = nowMs();
  const int e = cf_bt_start(kLocalName, &onBtEvent);
  if (e != 0) {
    char w[48];
    snprintf(w, sizeof(w), "Bluetooth: %s failed (0x%x)", cf_bt_failed_step(), (unsigned)e);
    giveUp(w, e == ESP_ERR_NO_MEM);
    return;
  }
  s_radio = Radio::Starting;
  s_radioAt = nowMs();
  trace("bt: classic Bluetooth started in %lu ms | internal RAM free %u (was %u), largest %u (was %u)",
        (unsigned long)(nowMs() - t0), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)freeNow,
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (unsigned)largest);
}

// Devices that are no longer remembered (forgotten, or dropped to make room), whose bonds go at the next start of the
// radio. Other unknown bonds stay: they are the phones and computers that send files (btfiles).
uint8_t s_gone[btaudio::known::kMax][6];
int s_nGone = 0;

void bondGoes(const uint8_t a[6]) {
  for (int i = 0; i < s_nGone; i++)
    if (memcmp(s_gone[i], a, 6) == 0) return;
  if (s_nGone < btaudio::known::kMax) memcpy(s_gone[s_nGone++], a, 6);
}

void dropGoneBonds() {
  for (int i = 0; i < s_nGone; i++)
    if (findKnown(s_gone[i]) < 0) cf_bt_unpair(s_gone[i]);
  s_nGone = 0;
}

void connectTo(const uint8_t a[6]) {
  memcpy(s_peer, a, 6);
  s_link = Link::Connecting;
  s_linkAt = nowMs();
  s_haveConfig = false;
  state(LeBudState::Connecting, "connecting");
  char t[18];
  addrText(a, t);
  trace("bt: connecting to %s", t);
  if (cf_bt_connect(a) != 0) s_linkAt = nowMs() - kConnectWaitMs;  // step() takes it from there
}

void connectFailed(const char* why, const bool notSeen) {
  trace("bt: not connected: %s", why);
  clearLink();
  s_usedAt = nowMs();
  if (s_rc.active()) {
    s_rc.tried(nowMs());
    state(LeBudState::Absent, why);
    return;
  }
  s_wantConnect = s_wantStream = false;
  s_byOpen = false;
  state(LeBudState::Failed, why, notSeen);
}

void linkUp(const cf_bt_event_t& ev) {
  const int known = findKnown(ev.addr);
  if (known < 0) {
    // Not one the reader remembers (paired once, forgotten since): it is let go.
    trace("bt: an unknown device connected by itself: let go");
    memcpy(s_peer, ev.addr, 6);
    s_link = Link::Dropping;
    s_linkAt = nowMs();
    cf_bt_disconnect(ev.addr);
    bondGoes(ev.addr);  // forgotten, and the reader restarted before its bond was gone
    return;
  }
  memcpy(s_peer, ev.addr, 6);
  s_handle = ev.handle;
  s_mtu = ev.mtu;
  s_link = Link::Up;
  s_linkAt = s_usedAt = nowMs();
  s_lastSoundMs = nowMs();
  s_wantConnect = false;
  s_rc.cancel();
  if (s_store.current != known || !s_store.dev[known].stamp) {
    s_store.current = static_cast<int8_t>(known);
    s_store.dev[known].stamp = btaudio::known::next_stamp(s_store);
  }
  save();
  // Low first; the player's own volume follows when the output sees the connection.
  const int want = s_wantVcs.load();
  setSoft(want >= 0 && want < audio::le::kFirstVolumeMax ? want : audio::le::kFirstVolumeMax);
  state(LeBudState::Connected, "");
  edit([](LeLinkStatus& s) {
    s.bud[0].volumeSet = true;
    s.startRefused[0] = '\0';
  });
  showDevices();
  s_volumeDirty = want >= 0;
  if (!s_store.dev[known].name[0]) cf_bt_ask_name(ev.addr);
  trace("bt: connected to \"%s\", channel %u octets%s", s_store.dev[known].name, s_mtu,
        s_haveConfig ? "" : ", no configuration yet");
  if (s_wantStream) beginStream();
}

void linkDown(const cf_bt_event_t& ev) {
  const Link was = s_link;
  const bool hadStream = s_stream != Stream::None;
  soundOff();
  s_stream = Stream::None;
  if (was == Link::Connecting) {
    connectFailed("no connection: is it on and near?", true);
    return;
  }
  clearLink();
  s_usedAt = nowMs();
  state(LeBudState::Absent, ev.code ? "the connection was lost" : "");
  if (was == Link::Dropping) return;  // asked for
  trace("bt: %s", ev.code ? "the connection was lost" : "the headphones ended the connection");
  if (ev.code) {
    s_wantStream = s_wantStream || hadStream;
    s_streamOnItsOwn = s_wantStream;
    s_rc.lost(nowMs(), false, kReconnectMs);
  } else {
    s_wantStream = false;
  }
}

void note(const uint8_t a[6], const char* name) {
  const int known = findKnown(a);
  if (known >= 0 && name[0] && strcmp(s_store.dev[known].name, name) != 0) {
    copyText(s_store.dev[known].name, sizeof(s_store.dev[known].name), name);
    if (!s_streaming.load()) save();
  }
  for (int i = 0; i < s_nNear; i++)
    if (memcmp(s_near[i].addr.val, a, 6) == 0 && name[0]) copyText(s_near[i].name, sizeof(s_near[i].name), name);
  showDevices();
}

void onEvent(const cf_bt_event_t& ev) {
  switch (ev.type) {
    case CF_BT_EV_READY:
      if (s_radio != Radio::Starting) break;
      if (!ev.ok) {
        giveUp("Bluetooth: no audio profile", false);
        break;
      }
      s_radio = Radio::Up;
      s_usedAt = nowMs();
      dropGoneBonds();
      break;
    case CF_BT_EV_FOUND: {
      int i = 0;
      while (i < s_nNear && memcmp(s_near[i].addr.val, ev.addr, 6) != 0) i++;
      if (i == s_nNear) {
        if (s_nNear == btaudio::known::kListMax) break;
        s_near[s_nNear++] = btaudio::known::Nearby{toKnown(ev.addr), {}, false, 0xFF};
      }
      note(ev.addr, ev.name);
      break;
    }
    case CF_BT_EV_SCAN:
      if (ev.ok || !s_searching) break;
      s_searching = false;
      s_naming = true;
      s_nameAt = -1;
      s_namingSince = nowMs();
      trace("bt: search over: %d devices", s_nNear);
      break;
    case CF_BT_EV_NAME:
      if (ev.ok) note(ev.addr, ev.name);
      if (s_naming) s_nameAskedAt = 0;
      break;
    case CF_BT_EV_AUTH:
      trace("bt: pairing %s (%lu)", ev.ok ? "done" : "failed", (unsigned long)ev.code);
      if (ev.ok) {
        if (ev.name[0]) note(ev.addr, ev.name);
        edit([](LeLinkStatus& s) { s.bud[0].security = audio::LeSecurity::Encrypted; });
      } else {
        // An old pairing the headphones no longer know: the next try pairs afresh.
        cf_bt_unpair(ev.addr);
      }
      break;
    case CF_BT_EV_PASSKEY:
      edit([](LeLinkStatus& s) { s.refusal = audio::LeRefusal::Passkey; });
      break;
    case CF_BT_EV_LINK:
      if (ev.ok == CF_BT_LINK_UP)
        linkUp(ev);
      else if (ev.ok == CF_BT_LINK_DOWN && (s_link != Link::Down) && memcmp(ev.addr, s_peer, 6) == 0)
        linkDown(ev);
      else if (ev.ok == CF_BT_LINK_CONNECTING && s_link == Link::Down) {  // the headphones came by themselves
        memcpy(s_peer, ev.addr, 6);
        s_link = Link::Connecting;
        s_linkAt = nowMs();
        state(LeBudState::Connecting, "connecting");
      }
      break;
    case CF_BT_EV_CONFIG:
      s_haveConfig = ev.ok != 0;
      s_config = ev.sbc;
      if (s_link == Link::Up && s_wantStream) beginStream();
      break;
    case CF_BT_EV_CTRL:
      if (ev.code == CF_BT_CHECK && s_stream == Stream::Checking && ev.ok)
        askMedia(CF_BT_PLAY, Stream::Starting);
      else if (ev.code == CF_BT_PLAY && s_stream == Stream::Starting && ev.ok)
        streamOn();
      else if (ev.code == CF_BT_SUSPEND && s_stream == Stream::Suspending)
        suspended(ev.ok ? "stopped" : "stop refused");
      break;
    case CF_BT_EV_AUDIO:
      if (!ev.ok && s_stream == Stream::On) {
        s_wantStream = false;
        streamEnded("the headphones stopped it");
      }
      break;
    case CF_BT_EV_CONTROL:
      if (!ev.ok && s_absolute) {
        s_absolute = s_confirmed = false;
        if (s_wantVcs.load() >= 0) setSoft(s_wantVcs.load());
      }
      break;
    case CF_BT_EV_VOLUME:
      if (s_link == Link::Up) volumeReported(static_cast<int>(ev.code), false);
      break;
    case CF_BT_EV_VOLUME_SET:
      if (s_link == Link::Up) volumeReported(static_cast<int>(ev.code), true);
      break;
    case CF_BT_EV_KEY:
      s_key = static_cast<int>(ev.code);
      break;
    case CF_BT_EV_DELAY:
      trace("bt: the headphones play %lu ms later", (unsigned long)(ev.code / 10));
      break;
    default:
      break;
  }
}

void drain(const uint32_t waitMs) {
  cf_bt_event_t ev;
  if (!s_events) {
    vTaskDelay(pdMS_TO_TICKS(waitMs));
    return;
  }
  TickType_t wait = pdMS_TO_TICKS(waitMs);
  while (xQueueReceive(s_events, &ev, wait) == pdTRUE) {
    wait = 0;
    onEvent(ev);
  }
}

void searchOff() {
  if (s_searching && s_radio == Radio::Up) cf_bt_search_stop();
  s_searching = s_naming = false;
  s_wantDiscover = false;
  showDiscovering(false);
}

void radioOff(const char* why) {
  s_wantConnect = s_wantStream = false;
  s_streamOnItsOwn = false;
  s_byOpen = false;
  s_rc.cancel();
  searchOff();
  soundOff();
  if (s_radio == Radio::Starting || s_radio == Radio::Up) {
    if (s_link == Link::Up || s_link == Link::Connecting) {
      // Let go properly, so the headphones do not take it for a lost connection; not for longer than this.
      s_link = Link::Dropping;
      cf_bt_disconnect(s_peer);
      const uint32_t t0 = nowMs();
      while (s_link != Link::Down && !past(t0, 1200)) drain(20);
    }
    cf_bt_stop();
    xQueueReset(s_events);
    trace("bt: Bluetooth off (%s) | internal RAM free %u, largest %u", why,
          (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
          (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
  }
  s_radio = Radio::Off;
  s_stream = Stream::None;
  clearLink();
  s_claim = false;
}

void forgetChosen() {
  const btaudio::known::Device* d = chosen();
  if (!d) return;
  uint8_t a[6];
  memcpy(a, d->chosen.val, 6);
  radioOff("the device was forgotten");
  bondGoes(a);
  btaudio::known::remove(s_store, s_store.current);
  save();
  state(LeBudState::Absent, "");
  showDevices();
}

void choose(const int row) {
  btaudio::known::Row r{};
  bool there = false;
  portENTER_CRITICAL(&s_mux);
  if (row >= 0 && row < s_nrows) {
    r = s_rows[row];
    there = true;
  }
  portEXIT_CRITICAL(&s_mux);
  if (!there) return;
  searchOff();
  int at = r.known;
  if (at < 0) {
    if (r.near < 0 || r.near >= s_nNear) return;
    const btaudio::known::Nearby& n = s_near[r.near];
    bool evicted = false;
    btaudio::known::Device old{};
    at = btaudio::known::place(s_store, &evicted, &old);
    btaudio::known::Device& d = s_store.dev[at];
    d.used = 1;
    copyText(d.name, sizeof(d.name), n.name);
    d.chosen = n.addr;
    if (evicted) {
      if (s_radio == Radio::Up)
        cf_bt_unpair(old.chosen.val);
      else
        bondGoes(old.chosen.val);
    }
  }
  s_store.current = static_cast<int8_t>(at);
  s_store.dev[at].stamp = btaudio::known::next_stamp(s_store);
  save();
  edit([](LeLinkStatus& s) { s.refusal = audio::LeRefusal::None; });
  showDevices();
  s_rc.cancel();
  s_wantConnect = true;
  trace("bt: \"%s\" chosen", s_store.dev[at].name);
}

void commands() {
  if (s_cmdOff.load()) {
    radioOff("asked");
    state(LeBudState::Absent, "");
    s_cmdConnect = s_cmdStart = s_cmdDiscover = s_cmdOpen = false;
    s_cmdChoose = -1;
    s_cmdOff = false;  // last: the asker waits for it
  }
  if (barred()) {
    s_cmdConnect = s_cmdStart = s_cmdDiscover = s_cmdOpen = false;
    s_cmdChoose = -1;
    return;
  }
  if (s_cmdForget.exchange(false)) forgetChosen();
  const int row = s_cmdChoose.exchange(-1);
  if (row >= 0) choose(row);
  const bool connect = s_cmdConnect.exchange(false);
  const bool start = s_cmdStart.exchange(false);
  if (s_cmdDiscover.exchange(false)) {
    s_wantDiscover = true;
    showDiscovering(true);
  }
  if (connect || start || s_wantDiscover) {
    bool shown = false;
    portENTER_CRITICAL(&s_mux);
    shown = !s_status.available;
    portEXIT_CRITICAL(&s_mux);
    if (shown) showUnavailable("", false);
  }
  if ((connect || start) && chosen()) {
    s_byOpen = false;
    if (s_link != Link::Up) {
      if (s_rc.active() || s_rc.gaveUp()) s_rc.cancel();
      s_wantConnect = true;
      edit([](LeLinkStatus& s) { s.refusal = audio::LeRefusal::None; });
    }
  }
  if (start && chosen()) {
    s_wantStream = true;
    s_streamAskAt = nowMs();
    s_streamOnItsOwn = s_link != Link::Up;
    if (s_link == Link::Up) beginStream();
  }
  if (s_cmdStop.exchange(false)) {
    s_wantStream = false;
    if (s_stream != Stream::None && s_stream != Stream::Suspending) {
      soundOff();
      askMedia(CF_BT_SUSPEND, Stream::Suspending);
      s_streamAt = nowMs();
    }
  }
  if (s_cmdOpen.exchange(false)) s_openAt = nowMs() | 1;
  if (s_openAt && past(s_openAt, kOpenDelayMs)) {
    s_openAt = 0;
    if (s_playerOpen.load() && chosen() && s_radio == Radio::Off && !wiredChosen()) {
      trace("bt: a player was opened: connecting");
      s_wantConnect = true;
      s_byOpen = true;
    }
  }
  if (s_playerOpen.load()) s_leftAt = nowMs();
}

void stepRadio() {
  switch (s_radio) {
    case Radio::Off:
      if (!s_wantConnect && !s_wantDiscover) return;
      s_pageTurnerDown = false;
      s_claim = true;
      // Wi-Fi's start sets its block first and then looks at the claim; this is the other way round, so one sees the other.
      if (barred()) {
        s_wantConnect = s_wantStream = s_wantDiscover = false;
        showDiscovering(false);
        s_claim = false;
        return;
      }
      s_radio = Radio::WaitTurner;
      s_radioAt = nowMs();
      if (s_wantConnect) state(LeBudState::Connecting, "starting Bluetooth");
      return;
    case Radio::WaitTurner:
      if (s_pageTurnerDown.load() && esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE)
        startRadio();
      else if (past(s_radioAt, kTurnerWaitMs))
        giveUp("The page turner's Bluetooth is still on", false);
      return;
    case Radio::Starting:
      if (past(s_radioAt, kReadyWaitMs)) giveUp("Bluetooth did not answer", false);
      return;
    case Radio::Up:
      break;
  }
}

void stepSearch() {
  if (s_wantDiscover && !s_searching && !s_naming && s_link != Link::Connecting && s_link != Link::Dropping) {
    s_wantDiscover = false;
    s_nNear = 0;
    showDevices();
    if (cf_bt_search(kSearchSeconds) == 0) {
      s_searching = true;
      s_namingSince = nowMs();
      trace("bt: searching");
    } else {
      showDiscovering(false);
    }
  }
  if (s_searching && past(s_namingSince, (kSearchSeconds + 5) * 1000)) {  // its end was never reported
    s_searching = false;
    s_naming = true;
    s_nameAt = -1;
    s_namingSince = nowMs();
  }
  if (!s_naming) return;
  s_usedAt = nowMs();
  // One at a time: the devices that did not give their name with their answer.
  if (s_nameAskedAt && !past(s_nameAskedAt, kNameWaitMs)) return;
  s_nameAt++;
  while (s_nameAt < s_nNear && s_near[s_nameAt].name[0]) s_nameAt++;
  if (s_nameAt >= s_nNear || s_wantConnect || past(s_namingSince, kNamesMaxMs)) {
    s_naming = false;
    s_nameAskedAt = 0;
    if (!s_wantDiscover) showDiscovering(false);
    return;
  }
  s_nameAskedAt = nowMs() | 1;
  if (cf_bt_ask_name(s_near[s_nameAt].addr.val) != 0) s_nameAskedAt = 0;
}

void stepLink() {
  const btaudio::known::Device* d = chosen();
  switch (s_link) {
    case Link::Down:
      if (!d) {
        s_wantConnect = false;
        return;
      }
      if (s_wantConnect) {
        if (s_searching || s_naming) {
          searchOff();
          return;
        }
        s_wantConnect = false;
        connectTo(d->chosen.val);
      } else if (s_rc.active() && !s_searching && !s_naming) {
        switch (s_rc.poll(nowMs(), false, false)) {
          case btaudio::Reconnect::Do::TryAll:
            connectTo(d->chosen.val);
            break;
          case btaudio::Reconnect::Do::GiveUp:
            trace("bt: the headphones did not come back");
            s_wantStream = s_streamOnItsOwn = false;
            s_usedAt = nowMs();
            state(LeBudState::Absent, "not found");
            break;
          default:
            break;
        }
      }
      return;
    case Link::Connecting:
      if (!past(s_linkAt, kConnectWaitMs)) return;
      cf_bt_disconnect(s_peer);
      connectFailed("no answer: is it on and near?", true);
      return;
    case Link::Up:
      // Another device was chosen.
      if (s_wantConnect && d && memcmp(d->chosen.val, s_peer, 6) != 0) {
        soundOff();
        s_stream = Stream::None;
        s_link = Link::Dropping;
        s_linkAt = nowMs();
        state(LeBudState::Connecting, "connecting");
        cf_bt_disconnect(s_peer);
        return;
      }
      s_wantConnect = false;
      if (!s_haveConfig && past(s_linkAt, 3000)) {
        // The stack always names the configuration; should it not have, the endpoint's own one is what was agreed.
        s_config = cf_bt_sbc_t{1, 1, 1, 1, 1, 2, 35};
        s_haveConfig = true;
        trace("bt: no configuration was reported: the stack's default is taken");
        if (s_wantStream) beginStream();
      }
      return;
    case Link::Dropping:
      if (past(s_linkAt, 5000)) clearLink();
      return;
  }
}

void stepStream() {
  if (s_stream != Stream::Checking && s_stream != Stream::Starting && s_stream != Stream::Suspending) return;
  if (past(s_streamAt, kStreamWaitMs)) {
    if (s_stream == Stream::Suspending) {
      suspended("no answer to the stop");
    } else {
      s_wantStream = false;
      streamEnded("the headphones did not take the stream");
    }
    return;
  }
  // "Not ready yet" is a common first answer straight after the connection: ask again.
  if (!past(s_retryAt, 700)) return;
  askMedia(s_stream == Stream::Checking ? CF_BT_CHECK : s_stream == Stream::Starting ? CF_BT_PLAY : CF_BT_SUSPEND,
           s_stream);
}

void stepIdle() {
  if (s_radio != Radio::Up) return;
  if (s_link == Link::Down && !s_wantConnect && !s_wantDiscover && !s_searching && !s_naming && !s_rc.active() &&
      past(s_usedAt, kUnusedOffMs)) {
    // The status stays as it is ("could not connect" is still true).
    radioOff("nothing connected");
    return;
  }
  if (s_link != Link::Up) return;
  if (s_byOpen && s_stream == Stream::None && !s_playerOpen.load() && past(s_leftAt, kLeftOffMs)) {
    radioOff("the player was left without a play");
    state(LeBudState::Absent, "");
  } else if (past(s_lastSoundMs.load(), kIdleOffMs)) {
    radioOff("no sound for 10 minutes");
    state(LeBudState::Absent, "");
  }
}

void linkTask(void*) {
  for (;;) {
    drain(s_radio == Radio::Off ? 50 : 20);
    commands();
    stepRadio();
    if (s_radio == Radio::Up) {
      stepSearch();
      stepLink();
      stepStream();
      applyVolume();
      logStats();
    }
    stepIdle();
    showReconnect();
    showBusy();
  }
}

void ensureTask() {
  if (s_task) return;
  bool expected = false;
  if (!s_taskMaking.compare_exchange_strong(expected, true)) return;
  load();
  // Internal RAM: it reads and writes NVS. Core 0, with the Bluetooth host.
  if (xTaskCreatePinnedToCore(linkTask, "bt_link", 6144, nullptr, 3, &s_task, 0) != pdPASS) s_task = nullptr;
  s_taskMaking = false;
}

// Shuts the link down and waits for it. True: it is down (or was never up).
bool offAndWait(const char* why, const uint32_t ms) {
  if (!s_task || !s_claim.load()) return true;
  s_cmdOff = true;
  const uint32_t t0 = nowMs();
  while (s_cmdOff.load() && !past(t0, ms)) vTaskDelay(pdMS_TO_TICKS(10));
  const bool down = !s_cmdOff.load();
  trace("bt: %s before %s after %lu ms", down ? "down" : "NOT down", why, (unsigned long)(nowMs() - t0));
  return down;
}

// --- The audio engine's link -----------------------------------------------------------------------------------------
class ClassicLink final : public audio::LeLink {
 public:
  void connect() override {
    if (refusedForWired("Connect")) return;
    ensureTask();
    s_cmdConnect = true;
  }
  void disconnect() override {
    if (s_task && s_claim.load()) s_cmdOff = true;
  }
  void startStream() override {
    ensureTask();
    s_cmdStart = true;
  }
  void stopStream() override {
    if (s_task) s_cmdStop = true;
  }
  void forget() override {
    ensureTask();
    s_cmdForget = true;
  }
  void requestVolume(const uint8_t vcs) override {
    s_wantVcs = vcs;
    s_volumeDirty = true;
  }
  void discover() override {
    if (refusedForWired("a search")) return;
    ensureTask();
    s_cmdDiscover = true;
  }
  int devices(audio::LeDevice* out, const int max) const override {
    load();
    portENTER_CRITICAL(&s_mux);
    const int n = s_nrows < max ? s_nrows : max;
    for (int i = 0; i < n; i++) {
      memcpy(out[i].name, s_rows[i].name, sizeof(out[i].name));
      out[i].pair = false;
      out[i].chosen = s_rows[i].chosen;
      out[i].saved = s_rows[i].saved;
      out[i].nearby = s_rows[i].nearby;
    }
    portEXIT_CRITICAL(&s_mux);
    return n;
  }
  void choose(const int index) override {
    if (refusedForWired("a choice")) return;
    ensureTask();
    s_cmdChoose = index;
  }
  void status(LeLinkStatus& out) const override {
    load();
    portENTER_CRITICAL(&s_mux);
    out = s_status;
    portEXIT_CRITICAL(&s_mux);
    if (barred()) {
      out.available = false;
      out.wifi = true;
    }
  }

  bool clock(uint32_t& eventNow) const override {
    if (!s_streaming.load()) return false;
    eventNow = s_pacer.eventNow();
    return true;
  }
  audio::LeLaneView lane(const int lane) const override {
    audio::LeLaneView v;
    if (lane != 0 || !s_streaming.load()) return v;
    v.streaming = true;
    v.firstEvent = s_pacer.eventNow() + 1;
    v.gainQ15 = s_gainQ15.load();
    return v;
  }
  void putPcm(const uint32_t event, const int16_t* stereo) override {
    if (!s_streaming.load()) return;
    s_pacer.put(event, stereo, 32768);  // the volume is in it already (LeStream)
    s_lastSoundMs.store(nowMs(), std::memory_order_relaxed);
  }
  void dropUnsent() override {
    if (s_streaming.load()) s_pacer.dropUnsent();
  }
  uint32_t framesQueued() const override { return s_streaming.load() ? s_pacer.queued() : 0; }
  bool radioUp() const override { return s_claim.load(); }
};

ClassicLink g_link;

// --- Main loop -----------------------------------------------------------------------------------------------------------
// The headphones' keys. Many send only one of play and pause whatever the state, as nobody tells them it.
void tick() {
  const int key = s_key.exchange(0);
  if (!key) return;
  audio::Player& player = audio::Player::get();
  if (!player.active()) return;
  switch (key) {
    case 0x44:  // play
    case 0x46:  // pause
      player.togglePause();
      break;
    case 0x45:  // stop
      player.pause();
      break;
    case 0x4B:  // forward
      player.skip(1);
      break;
    case 0x4C:  // backward
      player.skip(-1);
      break;
    default:
      break;
  }
}
}  // namespace

audio::LeLink* audio::defaultLeLink() { return &g_link; }

namespace btaudio {

void routeChanged(const bool earbuds) {
  if (!earbuds) offAndWait("the wired route", 4000);
}
void beforeSleep() { offAndWait("sleep", 4000); }

void beforeWifi() {
  btfiles::beforeWifi();
  s_wifiRan = true;
  if (!s_wifiBlock.exchange(true)) {
    trace("bt: Wi-Fi starts: Bluetooth audio waits until it has stopped");
    edit([](LeLinkStatus& s) { s.wifiStopped = s.wifiStopped || s_claim.load(); });
  }
  offAndWait("Wi-Fi", 4000);
}
void afterWifi(const char* how) {
  if (!s_wifiBlock.exchange(false)) return;
  trace("bt: Wi-Fi off (%s): Bluetooth audio can be used again", how);
  edit([](LeLinkStatus&) {});  // the screens look again
}
bool radioClaimed() { return s_claim.load() || s_lent.load(); }

void lendRadio() {
  s_pageTurnerDown = false;
  s_lent = true;
  offAndWait("receiving files", 4000);
}
bool lentRadioFree() {
  return !s_claim.load() && s_pageTurnerDown.load() &&
         esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_IDLE;
}
void giveRadioBack() {
  s_lent = false;
  edit([](LeLinkStatus&) {});  // the screens look again
}

void pageTurnerDown(const bool down) { s_pageTurnerDown = down; }

void connectAndPair() { g_link.connect(); }
void off() {
  if (s_task) s_cmdOff = true;
}
void playerScreen(const bool open) {
  if (s_playerOpen.exchange(open) == open || !open) return;
  if (wiredChosen() || barred()) return;
  load();
  if (s_store.current < 0) return;
  ensureTask();
  s_cmdOpen = true;
}

}  // namespace btaudio

// Wi-Fi and Bluetooth audio take turns, whoever starts Wi-Fi (-Wl,--wrap, scripts/link_classic_bt.py).
extern "C" {
esp_err_t __real_esp_wifi_init(const void* config);
esp_err_t __wrap_esp_wifi_init(const void* config) {
  btaudio::beforeWifi();
  const esp_err_t rc = __real_esp_wifi_init(config);
  if (rc != ESP_OK) btaudio::afterWifi("it could not be set up");
  return rc;
}
esp_err_t __real_esp_wifi_start(void);
esp_err_t __wrap_esp_wifi_start(void) {
  btaudio::beforeWifi();
  const esp_err_t rc = __real_esp_wifi_start();
  if (rc != ESP_OK) btaudio::afterWifi("it did not start");
  return rc;
}
esp_err_t __real_esp_wifi_stop(void);
esp_err_t __wrap_esp_wifi_stop(void) {
  const esp_err_t rc = __real_esp_wifi_stop();
  if (rc == ESP_OK) btaudio::afterWifi("stopped");
  return rc;
}
esp_err_t __real_esp_wifi_deinit(void);
esp_err_t __wrap_esp_wifi_deinit(void) {
  const esp_err_t rc = __real_esp_wifi_deinit();
  if (rc == ESP_OK) btaudio::afterWifi("shut down");
  return rc;
}
// The Bluetooth library's interrupt handlers are in flash (scripts/classic_bt/to_flash.sh), which cannot be read while
// it is written: without the IRAM flag the interrupts wait until then.
esp_err_t cf_bt_intr_alloc(const int source, const int flags, const intr_handler_t handler, void* arg,
                           intr_handle_t* handle) {
  return esp_intr_alloc(source, flags & ~ESP_INTR_FLAG_IRAM, handler, arg, handle);
}
// lib/BlePageTurner/src/SdkRadio.cpp asks before it starts its stack.
bool bluetoothAudioClaimsRadio(void) { return btaudio::radioClaimed(); }
}

extern void (*audioEarbudsRouteHook)(bool earbuds);
namespace {
bool keepsAwake() { return s_busy.load(); }
struct HookSetup {
  HookSetup() {
    audioEarbudsRouteHook = &btaudio::routeChanged;
    background::add({&tick, &keepsAwake, &btaudio::beforeSleep});
  }
} s_hookSetup;
}  // namespace

#endif  // SIMULATOR
