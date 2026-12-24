// The output's Bluetooth route, through LeLink (see AudioOutput.h and LeAudioStream.h).

#ifndef SIMULATOR

#include "AudioOutput.h"

#include <Arduino.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "AudioLog.h"
#include "AudioOutputShared.h"
#include "LeAudioStream.h"

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <memory>

namespace audio {

namespace {

LeStream g_leStream;


// What a stream on these lanes plays, for the log.
const char* lanesText(const uint8_t lanes) { return lanes ? "stereo, one device" : "no stream"; }

constexpr uint32_t kStreamStartWaitMs = 3000;  // Enable + CIS + the bud's Receiver Start Ready took about 1 s (Build B)
constexpr uint32_t kFlushWaitMs = 60;
constexpr unsigned long kStatsEveryMs = 10000;

std::atomic<bool> g_leFeederBusy{false};
uint32_t g_loggedStates = 0xFFFFFFFFu;  // bud states and lanes last written to the log (leWatch only)
std::atomic<bool> g_runMarked{false};   // 4b: this stream's "Stream running" [MEM] line is written

void leWait(const uint32_t ms) {
  vTaskDelay(pdMS_TO_TICKS(ms));
}

const char* stateName(const LeBudState s) {
  switch (s) {
    case LeBudState::Absent:
      return "absent";
    case LeBudState::Searching:
      return "searching";
    case LeBudState::Connecting:
      return "connecting";
    case LeBudState::Securing:
      return "securing";
    case LeBudState::Configuring:
      return "configuring";
    case LeBudState::Connected:
      return "connected";
    case LeBudState::Starting:
      return "starting";
    case LeBudState::Streaming:
      return "streaming";
    case LeBudState::Stopping:
      return "stopping";
    case LeBudState::Failed:
      return "failed";
  }
  return "?";
}

bool budPresent(const LeBudStatus& b) {
  return b.volumeSet &&
         (b.state == LeBudState::Connected || b.state == LeBudState::Starting || b.state == LeBudState::Streaming);
}


// Moves sound from the output ring into the earbuds' FIFO, 5 ms at a time, and follows the link. Core 0 next to the
// decoder, like the USB feeder; it only ever sleeps between steps, never inside one.
void leFeederTask(void*) {
  Output& out = Output::get();
  for (;;) {
    if (out.route() != OutputRoute::LeAudio) {
      out.leWatch();
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }
    g_leFeederBusy = true;
    const FeedStep step = out.leFeedOnce();
    g_leFeederBusy = false;
    switch (step) {
      case FeedStep::Sent:
        break;  // straight on: more may fit (the 60 ms FIFO fills in a few steps, then it says Full)
      case FeedStep::Full:
        vTaskDelay(pdMS_TO_TICKS(3));  // the encoder takes 10 ms of sound every 10 ms
        break;
      case FeedStep::Dry:
        vTaskDelay(pdMS_TO_TICKS(2));
        break;
      case FeedStep::Inactive:
      case FeedStep::Idle:
        vTaskDelay(pdMS_TO_TICKS(5));
        break;
    }
  }
}

// The sending task on core 1 (the main loop and the screen share it), above the screen and input tasks so a long
// redraw cannot hold a block back: each pass hands over what the link needs up to 60 ms ahead, then sleeps 2 ms.
// 4c: the task is asked to stop when the link's radio goes off (lePlatformEncoderRelease): it parks itself between
// two passes and is deleted from there, which frees its stack whichever RAM it is in.
std::atomic<bool> g_encoderQuit{false};
std::atomic<bool> g_encoderParked{false};
bool g_encoderStackPsram = false;

void leEncoderTask(void*) {
  Output& out = Output::get();
  for (;;) {
    if (g_encoderQuit.load()) {
      g_encoderParked = true;
      vTaskSuspend(nullptr);
    }
    if (out.route() == OutputRoute::LeAudio) {
      out.leEncodeOnce();
      vTaskDelay(pdMS_TO_TICKS(2));
    } else {
      vTaskDelay(pdMS_TO_TICKS(50));  // USB route: nothing to encode
    }
  }
}

TaskHandle_t g_encoderTask = nullptr;
TaskHandle_t g_feederTask = nullptr;

}  // namespace

// What AudioOutput.cpp asks of the earbuds route (the same two answers AudioOutputNoLe.cpp gives without it).
uint32_t Output::leRate() const { return le::kRate; }
uint32_t Output::leQueuedMs() { return g_leStream.queuedMs(); }

uint32_t Output::startBytes() const { return route_.load() == OutputRoute::LeAudio ? le::kRate * 4 / 2 : 48000 / 4; }

LeLink* Output::leLink() const { return g_leStream.link(); }

bool Output::leFeederBusy() const { return g_leFeederBusy.load(); }

void Output::setRoute(const OutputRoute route) {
  const OutputRoute old = route_.load();
  if (old == route) return;
  // Nothing may play across the change (the player paused already; this makes sure), and the ring belongs to the
  // new route's feeder from here on.
  if (old == OutputRoute::LeAudio) {
    if (leStarted_.load()) {
      leSetRunning(false, 0);
      leFlush();
    }
    if (LeLink* link = leLink()) link->disconnect();
  } else if (started()) {
    setRunning(false, 0);
    flushRing();
    if (old == OutputRoute::Speaker) closeStream();
  }
  route_.store(route);
  {
    SpinLock::Guard guard(outdetail::statusLock);
    outdetail::bump();
  }
  if (route == OutputRoute::LeAudio) {
    leVolumeApplied_ = -1;  // the earbuds get the player's volume again (the link holds the first write low)
    leVolumeRequested_ = -1;
    lePresent_ = false;  // judged afresh: earbuds let go when the route left are not "unplugged" now
    leLanesSeen_ = 0;
    leBudsSet_ = 0;
    leWatchedOnce_ = false;
    leWatch();
  }
  log::line("output route: %s", route == OutputRoute::LeAudio   ? "Bluetooth earbuds"
                                : route == OutputRoute::Speaker ? "speaker"
                                                                : "USB-C earphones");
}

bool Output::leStart() {
  if (leStarted_.load()) return true;
  if (!allocRing()) {
    log::line("earbuds: no memory for the output ring");
    return false;
  }
  if (!g_leStream.init()) {
    log::line("earbuds: no memory for the %lu ms FIFO",
              static_cast<unsigned long>(LeStream::kFifoFrames * 1000 / le::kRate));
    return false;
  }
  if (!g_leStream.link()) g_leStream.setLink(defaultLeLink());
  lePlatformStart();
  leStarted_ = true;
  leWatchedOnce_ = false;
  leWatch();
  LeLinkStatus ls;
  g_leStream.link()->status(ls);
  log::line("Bluetooth output on: \"%s\", FIFO %lu ms, %lu blocks of 10 ms ahead", ls.name,
            static_cast<unsigned long>(LeStream::kFifoFrames * 1000 / le::kRate),
            static_cast<unsigned long>(LeStream::kAhead));
  return true;
}

bool Output::leOpenStream(const uint32_t rate) {
  if (!leStarted_.load() && !leStart()) return false;
  if (rate != le::kRate) {
    log::line("earbuds: asked for %lu Hz, they run at %lu Hz", static_cast<unsigned long>(rate),
              static_cast<unsigned long>(le::kRate));
    return false;
  }
  LeLink* link = leLink();
  if (!link) return false;
  LeLinkStatus ls;
  link->status(ls);
  const uint8_t up = g_leStream.lanes();
  if (up == 3 || (up != 0 && !ls.joining)) return true;
  if (up != 0) {  // 4c.2: one earbud streams and the link is still setting the other up: both start together
    log::line("earbuds: one streams, the other is being set up; play starts when both are ready");
    return false;
  }
  bool present = false;
  int presentCount = 0;
  for (const auto& b : ls.bud) {
    present = present || budPresent(b);
    presentCount += budPresent(b) ? 1 : 0;
  }
  if (!present) {
    link->startStream();  // not connected: the link looks for the earbuds; this play holds its place meanwhile
    log::line("earbuds not connected: looking for them; play starts when they stream");
    return false;
  }
  link->startStream();
  // 4c.2: both are connected: the link starts them one after the other (about 10 s for the second on the radio), and
  // play waits for both. Not there within the wait: this play holds its place and goes on when the link says so.
  const bool both = presentCount >= 2;
  const unsigned long t0 = millis();
  while ((both ? g_leStream.lanes() != 3 : g_leStream.lanes() == 0) && millis() - t0 < kStreamStartWaitMs) leWait(10);
  leWatch();
  const uint8_t lanes = g_leStream.lanes();
  if (both && lanes != 3) {
    log::line("earbuds connected: starting both; play starts when they stream");
    return false;
  }
  if (lanes && lanes != 3) {  // 4c.3: one earbud came up while the link is still setting the other up: wait for it
    LeLinkStatus now;
    link->status(now);
    if (now.joining) {
      log::line("earbuds: one streams, the other is being set up; play starts when both are ready");
      return false;
    }
  }
  if (lanes) {
    log::line("earbuds stream on in %lu ms (%s)", millis() - t0, lanesText(lanes));
  } else {
    log::line("earbuds stream did not start within %lu ms", static_cast<unsigned long>(kStreamStartWaitMs));
  }
  return lanes != 0;
}

bool Output::leSetRunning(const bool running, const uint32_t fadeMs) {
  if (running) {
    if (!leStarted_.load() || g_leStream.lanes() == 0) return false;
    if (g_leStream.lanes() != 3) {  // 4c.3: a resume while the second earbud is still being set up waits too
      LeLinkStatus ls;
      if (LeLink* link = leLink()) {
        link->status(ls);
        if (ls.joining) return false;
      }
    }
    // A seek's flush is done by the encoder; until then the FIFO takes nothing (it would be thrown away).
    for (uint32_t waited = 0; g_leStream.flushPending() && waited < kFlushWaitMs; waited += 2) leWait(2);
    leCpuLock(true);
    leDry_ = false;
    requestFade(true, fadeMs);
    running_ = true;
    return true;
  }
  // Fade out, then wait until the FIFO and the frames queued in the link have gone on air (platformQueuedMs).
  if (running_.load() && fadeMs > 0) fadeOutAndDrain();
  running_ = false;
  leCpuLock(false);
  return true;
}

void Output::leFlush() {
  running_ = false;
  for (int i = 0; i < 100 && leFeederBusy(); i++) leWait(2);
  ring_.clear();
  noteFlush();                // the feeder drops the chunk it was holding
  g_leStream.requestFlush();  // the encoder drops the FIFO and the link's frames not yet on air
  leCpuLock(false);
}

void Output::leApplyVolume() {
  LeLink* link = leLink();
  if (!link) return;
  const int adopt = leAdoptVcs_.exchange(-1);
  if (adopt >= 0) {
    leVolumeRequested_ = adopt;
    link->requestVolume(static_cast<uint8_t>(adopt));
    return;
  }
  const int want = volume_.load();
  if (want == leVolumeApplied_.load()) return;
  leVolumeApplied_ = want;
  const uint8_t vcs = le::vcsFromPercent(want);
  leVolumeRequested_ = vcs;
  link->requestVolume(vcs);
  log::line("earbuds volume %d%% asked (%u/255)", want, vcs);
}

void Output::leWatch() {
  const bool onRoute = route_.load() == OutputRoute::LeAudio;
  if (!onRoute && !leEncoderHeld_) return;  // nothing to follow, and nothing to give back
  if (leWatchBusy_.exchange(true)) return;  // another task is at it
  LeLink* link = leLink();
  // 4c: the radio is off (Disconnect, the wired output, sleep, Wi-Fi): the encoders and their task go back too. They
  // are made again when earbuds next stream.
  if (leEncoderHeld_ && link && !link->radioUp()) lePlatformEncoderRelease();
  if (!onRoute) {
    leWatchBusy_ = false;
    return;
  }
  LeLinkStatus ls;
  if (link) link->status(ls);
  if (leWatchedOnce_ && ls.version == leVersionSeen_ && link) {
    leWatchBusy_ = false;
    return;
  }
  const bool first = !leWatchedOnce_;
  leVersionSeen_ = ls.version;
  leWatchedOnce_ = true;

  uint8_t lanes = 0;
  bool present = false;
  for (int i = 0; i < le::kLanes; i++) {
    if (leStreaming(ls.bud[i])) lanes |= static_cast<uint8_t>(1u << i);
    present = present || budPresent(ls.bud[i]);
  }
  // 4c: a give-back that did not finish (the task had not parked in time) is finished first, so the encoders are
  // never left parked under a stream.
  if (lanes && g_encoderQuit.load()) lePlatformEncoderRelease();
  if (lanes && !leEncoderHeld_) lePlatformEncoder();  // c.9.2: the buds stream: the radio is up and has its RAM
  // The buds' own volume: a change the bud made itself (a touch gesture) becomes the player's volume. The echoes of
  // our writes, the link's low first write on a new connection included, do not.
  int adopted = -1;
  uint8_t budsSet = 0;
  for (int i = 0; i < le::kLanes; i++) {
    const LeBudStatus& b = ls.bud[i];
    if (budPresent(b)) budsSet |= static_cast<uint8_t>(1u << i);
    if (b.volumeChanges == leVolumeSeen_[i]) continue;
    leVolumeSeen_[i] = b.volumeChanges;
    if (!budPresent(b) || b.volume < 0 || !b.volumeByBud) continue;
    if (adopted < 0) {
      adopted = le::percentFromVcs(static_cast<uint8_t>(b.volume));
      volume_ = adopted;
      leVolumeApplied_ = adopted;
      leAdoptVcs_ = b.volume;  // the other bud follows it, at the same value (no percent rounding)
    }
  }
  // A bud newly connected (its volume set low first by the link) gets the player's volume, so both buds match.
  if (budsSet & ~leBudsSet_) leVolumeApplied_ = -1;
  leBudsSet_ = budsSet;
  if (!lanes) g_runMarked = false;  // 4b: the next stream gets its own "Stream running" [MEM] line
  const bool gone = lePresent_ && !present;
  // A bud still connected but no stream left (until 4d: the left bud's link carried the group and went; since 4d the
  // other bud's lane goes on alone, `lanes` stays non-zero and play goes on, so only both lanes gone or the group
  // being started again land here): stop and hold too.
  const bool streamLost = !gone && leLanesSeen_ && !lanes && running_.load();
  leLanesSeen_ = lanes;
  const bool wasRunning = running_.load();
  if (gone || streamLost) {
    running_ = false;  // nothing to play into: the engine stalls and the player pauses
    // c.9.4: what is left in the FIFO and the link belongs to the stream that went; sent at the next stream start it
    // played old sound (c.9.3: 5 stale frames when the left bud came back).
    g_leStream.requestFlush();
  }
  {
    SpinLock::Guard guard(outdetail::statusLock);
    OutputStatus& st = outdetail::leStatus;
    st.route = OutputRoute::LeAudio;
    st.state = !link || !ls.available ? OutputState::Unavailable : present ? OutputState::Ready : OutputState::NoDevice;
    strncpy(st.product, link ? ls.name : "Bluetooth earbuds", sizeof(st.product) - 1);
    st.product[sizeof(st.product) - 1] = '\0';
    st.rates[0] = le::kRate;
    st.rateCount = 1;
    st.streamRate = lanes ? le::kRate : 0;
    st.volumeControl = true;
    st.leLanes = lanes;
    st.leRadio = link && ls.radio;
    st.leAutoStreams = ls.autoStreams;
    if (gone || streamLost) st.unplugged = true;
    if (adopted >= 0) {
      st.deviceVolume = adopted;
      st.deviceVolumeSerial++;
    }
    outdetail::bump();
  }
  lePresent_ = present;
  leWatchBusy_ = false;
  if (streamLost) {
    leCpuLock(false);
    log::line("earbuds stream stopped (%s / %s): playback stops, the place is kept",
              ls.bud[0].detail[0] ? ls.bud[0].detail : stateName(ls.bud[0].state),
              ls.bud[1].detail[0] ? ls.bud[1].detail : stateName(ls.bud[1].state));
  }
  if (gone) {
    leCpuLock(false);
    log::line("earbuds gone (%s / %s)%s", ls.bud[0].detail[0] ? ls.bud[0].detail : stateName(ls.bud[0].state),
              ls.bud[1].detail[0] ? ls.bud[1].detail : stateName(ls.bud[1].state),
              wasRunning ? ": playback stops, the place is kept" : "");
  }
  if (adopted >= 0)
    log::line("earbuds volume now %d%% (%d/255), set by the earbuds", adopted, le::vcsFromPercent(adopted));
  const uint32_t states = static_cast<uint32_t>(ls.bud[0].state) | static_cast<uint32_t>(ls.bud[1].state) << 8 |
                          static_cast<uint32_t>(ls.bud[0].security) << 16 |
                          static_cast<uint32_t>(ls.bud[1].security) << 18 | static_cast<uint32_t>(lanes) << 20;
  if (link && (first || states != g_loggedStates)) {
    g_loggedStates = states;
    log::line("earbuds: left %s%s, right %s%s, %s", stateName(ls.bud[0].state),
              ls.bud[0].security == LeSecurity::Encrypted ? " (encrypted)" : "", stateName(ls.bud[1].state),
              ls.bud[1].security == LeSecurity::Encrypted ? " (encrypted)" : "", lanesText(lanes));
  }
}

FeedStep Output::leFeedOnce() {
  leWatch();
  leApplyVolume();
  const FeedStep step = feedStep(g_leStream);
  if (step == FeedStep::Dry) {
    if (!leDry_) countUnderrun();  // the ring ran empty while playing: the decoder was behind
    leDry_ = true;
  } else if (step != FeedStep::Idle) {
    leDry_ = false;
  }
  return step;
}

int Output::leEncodeOnce() {
  // c.9.4: "playing" ends when the fade-out of a pause has taken its last sound: while the FIFO and the link play out
  // that tail, an empty FIFO is the end of it, not a dry spell (c.9.3 counted dry 2-4 and FIFO min 0 at each pause).
  const bool playing = running_.load() && !(fadedOut_.load());
  const int done = leEncoderHeld_ ? g_leStream.sendPass(playing) : 0;
  leLogStats();
  return done;
}

void Output::leLogStats() {
  const unsigned long now = millis();
  if (now - leStatsAt_ < kStatsEveryMs) return;
  leStatsAt_ = now;
  LeStream::Stats st;
  g_leStream.takeStats(st);
  const uint32_t frames = st.blocks;
  if (frames == 0 && st.dry == 0 && st.lateSkips == 0 && st.flushes == 0) return;  // nothing happened
  // 4b: the first 10-second report of a stream that carried sound: the link's [MEM] line for the running stream.
  if (frames != 0 && !g_runMarked.exchange(true) && leLink()) leLink()->memMark("Stream running");
  const uint32_t fifoMinMs = st.fifoMinFrames == 0xFFFFFFFFu ? 0 : st.fifoMinFrames * 1000 / le::kRate;
  const unsigned long stackLeft = g_encoderTask ? uxTaskGetStackHighWaterMark(g_encoderTask) : 0;
  log::line("bt 10 s: blocks %lu, FIFO min %lu ms, dry %lu, padded %lu, late %lu, flushes %lu, stack left %lu",
            static_cast<unsigned long>(frames), static_cast<unsigned long>(fifoMinMs),
            static_cast<unsigned long>(st.dry), static_cast<unsigned long>(st.padded),
            static_cast<unsigned long>(st.lateSkips), static_cast<unsigned long>(st.flushes), stackLeft);
}


void Output::lePlatformStart() {
  if (g_feederTask) return;
  // Feeder: core 0 next to the decoder (priority 4), like the USB feeder (6). c.9.2: its stack in PSRAM (it makes no
  // flash or NVS calls), so the radio finds the internal RAM; the encoder comes when the buds stream.
  if (xTaskCreatePinnedToCoreWithCaps(leFeederTask, "le_feed", 4096, nullptr, 6, &g_feederTask, 0,
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
    xTaskCreatePinnedToCore(leFeederTask, "le_feed", 4096, nullptr, 6, &g_feederTask, 0);
}

// The task that hands the blocks to the link, made when the first stream starts, after the radio has taken its internal
// RAM. Core 1, above the main loop and the screen (1) and button capture (2), and above the decoder (4): at 3 a task
// holding the SD card's lock (the render task) inherited the waiting decoder's 4 and took core 1 from it.
void Output::lePlatformEncoder() {
  constexpr size_t kKeepInternal = 24 * 1024;
  constexpr uint32_t kStack = 10240;
  const auto fits = [](const size_t total, const size_t block) {
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= total + kKeepInternal &&
           heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) >= block;
  };
  leEncoderHeld_ = true;
  g_encoderQuit = false;
  g_encoderParked = false;
  // The stack in PSRAM, so that internal RAM stays for the radio; internal RAM only if PSRAM has no room and 24 KB stay
  // free after it. The task makes no flash or NVS call (log::line only queues).
  BaseType_t ok = xTaskCreatePinnedToCoreWithCaps(leEncoderTask, "le_send", kStack, nullptr, 5, &g_encoderTask, 1,
                                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  const bool stackIn =
      ok != pdPASS && fits(kStack, kStack) &&
      xTaskCreatePinnedToCore(leEncoderTask, "le_send", kStack, nullptr, 5, &g_encoderTask, 1) == pdPASS;
  if (stackIn) ok = pdPASS;
  g_encoderStackPsram = !stackIn;
  if (ok != pdPASS) g_encoderTask = nullptr;
  log::line("Bluetooth sound path: task %s | internal RAM free %u, largest %u",
            ok == pdPASS ? "started" : "NOT started (no memory)",
            static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
            static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
}

// 4c: the task given back while the link's radio is off. Called under leWatch's guard, so nothing makes them again
// meanwhile; no stream runs (the radio is off), and the task is parked between two passes before anything is freed.
void Output::lePlatformEncoderRelease() {
  if (g_encoderTask) {
    g_encoderQuit = true;
    for (int i = 0; i < 100 && !g_encoderParked.load(); i++) vTaskDelay(pdMS_TO_TICKS(5));
    // It suspends itself in the very next step after saying so; 20 ms is far more than that takes. (No
    // eTaskGetState here: it would add that routine to internal RAM for this one use.)
    if (g_encoderParked.load()) vTaskDelay(pdMS_TO_TICKS(20));
    if (!g_encoderParked.load()) {
      static bool said = false;
      if (!said) log::line("earbuds encoder: its task did not stop within 500 ms; it is kept");
      said = true;
      return;  // asked again at the next look
    }
    if (g_encoderStackPsram)
      vTaskDeleteWithCaps(g_encoderTask);
    else
      vTaskDelete(g_encoderTask);
    g_encoderTask = nullptr;
  }
  g_encoderQuit = false;
  g_encoderParked = false;
  leEncoderHeld_ = false;
  log::line("Bluetooth sound path: task given back (the radio is off) | internal RAM free %u, largest %u",
            static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
            static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
}

// Full CPU speed while the earbuds play is the main loop's doing: the player reports itself as keeping the device awake
// and the loop holds off its idle slow-down for as long.
void Output::leCpuLock(bool) {}

void Output::leSimPump() {}


}  // namespace audio

#endif  // SIMULATOR
