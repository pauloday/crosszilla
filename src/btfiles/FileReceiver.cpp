#include "FileReceiver.h"

#include <mutex>

#ifndef SIMULATOR
#include <Arduino.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#include <cf_bt.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/message_buffer.h>
#include <freertos/task.h>

#include <algorithm>
#include <atomic>
#include <cstring>

#include "FileName.h"
#include "ObexPush.h"
#include "btaudio/BluetoothRadio.h"
#include "util/BackgroundService.h"
#endif

namespace btfiles {

namespace {
std::mutex mutex;
Status shown;

template <typename F>
void edit(F change) {
  const std::lock_guard<std::mutex> lock(mutex);
  change(shown);
}
}  // namespace

Status status() {
  const std::lock_guard<std::mutex> lock(mutex);
  return shown;
}

#ifdef SIMULATOR

void start() {
  edit([](Status& s) {
    s = Status();
    s.state = State::Ready;
  });
}
void stop() {
  edit([](Status& s) { s.state = State::Off; });
}
void beforeWifi() { stop(); }

#else

namespace {
constexpr const char* PART = "/.bluetooth.part";  // until it is whole
constexpr uint32_t RADIO_WAIT_MS = 8000;           // the page turner going off
constexpr uint32_t READY_WAIT_MS = 6000;           // the stack
constexpr uint32_t END_WAIT_MS = 5000;
constexpr size_t QUEUE = 64 * 1024;  // what a slow moment of the card may hold up
constexpr size_t PIECE = 1024;       // more than one packet of the radio
constexpr uint32_t MIN_FREE = 56000;  // as Bluetooth audio needs (ClassicLink.cpp)

// What comes from the Bluetooth host's task: the first byte says what it is.
enum Kind : uint8_t { LINK_DOWN, LINK_UP, BYTES };

std::atomic<bool> running{false};
std::atomic<bool> ending{false};
std::atomic<int> ready{0};  // 1: can be found, -1: it failed
MessageBufferHandle_t queue = nullptr;

uint32_t now() { return static_cast<uint32_t>(millis()); }

// --- the Bluetooth host's task ---

void post(const Kind kind, const uint8_t* bytes, const size_t length) {
  static uint8_t message[1 + PIECE];
  message[0] = kind;
  if (length) memcpy(message + 1, bytes, length);
  // A full queue makes the sender wait.
  while (!ending && xMessageBufferSend(queue, message, 1 + length, pdMS_TO_TICKS(50)) == 0) {
  }
}
void onLink(const int up) { post(up ? LINK_UP : LINK_DOWN, nullptr, 0); }
void onData(const uint8_t* bytes, uint16_t length) {
  while (length > 0) {
    const uint16_t part = std::min<uint16_t>(length, PIECE);
    post(BYTES, bytes, part);
    bytes += part;
    length -= part;
  }
}
void onEvent(const cf_bt_event_t* ev) {
  if (ev->type != CF_BT_EV_FILES_READY) return;
  if (!ev->ok) LOG_ERR("BTF", "cannot receive files: %lu", static_cast<unsigned long>(ev->code));
  ready = ev->ok ? 1 : -1;
}

// --- the receiver's own task ---

class CardSink final : public ObexPush::Sink {
 public:
  void answer(const uint8_t* bytes, const size_t length) override {
    if (cf_bt_files_answer(bytes, static_cast<uint16_t>(length)) != 0) LOG_ERR("BTF", "cannot answer");
  }

  bool begin(const std::string& name, const uint32_t size) override {
    name_ = fileName(name);
    size_ = size;
    have_ = 0;
    startedAt_ = now();
    const bool open = Storage.openFileForWrite("BTF", PART, file_);
    LOG_INF("BTF", "%s: %lu bytes%s", name_.c_str(), static_cast<unsigned long>(size), open ? "" : ", cannot be written");
    edit([&](Status& s) {
      s.state = open ? State::Receiving : State::Ready;
      s.file = name_;
      s.percent = size_ ? 0 : -1;
      s.lost = !open;
    });
    return open;
  }

  bool write(const uint8_t* bytes, const size_t length) override {
    if (file_.write(bytes, length) != length) return false;
    have_ += length;
    if (size_) {
      const int percent = static_cast<int>(std::min<uint64_t>(100, have_ * 100 / size_));
      edit([percent](Status& s) { s.percent = percent; });
    }
    return true;
  }

  bool end() override {
    const bool closed = file_.close();
    std::string path;
    bool saved = false;
    // The next free name; a book that is there already is left alone.
    for (int n = 1; closed && !saved && n < 100; ++n) {
      path = "/" + numbered(name_, n);
      if (Storage.exists(path.c_str())) continue;
      saved = Storage.rename(PART, path.c_str());
      break;
    }
    if (!saved) Storage.remove(PART);
    LOG_INF("BTF", "%s: %s, %llu bytes in %lu ms", path.c_str(), saved ? "saved" : "not saved",
            static_cast<unsigned long long>(have_), static_cast<unsigned long>(now() - startedAt_));
    edit([&](Status& s) {
      s.state = State::Ready;
      if (saved) s.file = path.substr(1);
      s.saved += saved;
      s.lost = !saved;
    });
    return saved;
  }

  void drop() override {
    file_.close();
    Storage.remove(PART);
    LOG_INF("BTF", "%s: stopped after %llu bytes", name_.c_str(), static_cast<unsigned long long>(have_));
    edit([](Status& s) {
      s.state = State::Ready;
      s.lost = true;
    });
  }

 private:
  HalFile file_;
  std::string name_;
  uint32_t size_ = 0;
  uint64_t have_ = 0;
  uint32_t startedAt_ = 0;
};

bool waitFor(bool (*done)(), const uint32_t ms) {
  const uint32_t since = now();
  while (!done()) {
    if (ending || now() - since >= ms) return false;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  return true;
}

// False: Bluetooth could not be started.
bool receive() {
  if (!waitFor(btaudio::lentRadioFree, RADIO_WAIT_MS)) {
    if (!ending) LOG_ERR("BTF", "the radio is still in use");
    return false;
  }
  const uint32_t free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  if (free < MIN_FREE) {
    LOG_ERR("BTF", "not enough memory: %lu", static_cast<unsigned long>(free));
    return false;
  }
  const auto packet = static_cast<uint8_t*>(heap_caps_malloc(ObexPush::PACKET_MAX, MALLOC_CAP_SPIRAM));
  if (!queue) queue = xMessageBufferCreateWithCaps(QUEUE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!packet || !queue) {
    LOG_ERR("BTF", "OOM: buffers");
    heap_caps_free(packet);
    return false;
  }
  xMessageBufferReset(queue);
  ready = 0;
  const cf_bt_files_t calls = {onLink, onData};
  const int error = cf_bt_files_start(RADIO_NAME, onEvent, &calls);
  if (error != 0) LOG_ERR("BTF", "%s failed: 0x%x", cf_bt_failed_step(), static_cast<unsigned>(error));
  bool good = error == 0 && waitFor([] { return ready != 0; }, READY_WAIT_MS) && ready > 0;
  if (good) {
    LOG_INF("BTF", "ready, internal RAM free %u (was %lu)", static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
            static_cast<unsigned long>(free));
    edit([](Status& s) { s.state = State::Ready; });
    CardSink sink;
    ObexPush obex(sink, packet);
    static uint8_t message[1 + PIECE];
    bool sound = true;  // the sender keeps to OBEX
    while (!ending) {
      const size_t length = xMessageBufferReceive(queue, message, sizeof(message), pdMS_TO_TICKS(50));
      if (length == 0) continue;
      if (message[0] != BYTES) {
        obex.reset();
        sound = true;
      } else if (sound && !obex.feed(message + 1, length - 1)) {
        LOG_ERR("BTF", "the sender does not speak OBEX");
        obex.reset();
        sound = false;
      }
    }
    obex.reset();
  }
  if (error == 0) cf_bt_stop();
  heap_caps_free(packet);
  return good;
}

void task(void*) {
  const bool failed = !receive() && !ending;
  edit([failed](Status& s) { s.state = failed ? State::Failed : State::Off; });
  btaudio::giveRadioBack();
  running = false;
  vTaskDelete(nullptr);
}

void endAndWait() {
  stop();
  const uint32_t since = now();
  while (running && now() - since < END_WAIT_MS) vTaskDelay(pdMS_TO_TICKS(10));
}

[[maybe_unused]] const bool registered = background::add({nullptr, nullptr, &endAndWait});
}  // namespace

void start() {
  endAndWait();
  edit([](Status& s) {
    s = Status();
    s.state = State::Starting;
  });
  if (running) {  // the last one has not ended
    edit([](Status& s) { s.state = State::Failed; });
    return;
  }
  ending = false;
  running = true;
  btaudio::lendRadio();
  // Internal RAM: the start of Bluetooth reads NVS. Core 0, with the Bluetooth host.
  if (xTaskCreatePinnedToCore(task, "bt_files", 8192, nullptr, 3, nullptr, 0) != pdPASS) {
    LOG_ERR("BTF", "OOM: task");
    btaudio::giveRadioBack();
    running = false;
    edit([](Status& s) { s.state = State::Failed; });
  }
}

void stop() { ending = true; }

void beforeWifi() {
  if (!running) return;
  endAndWait();
  edit([](Status& s) { s.state = State::Failed; });
}

#endif

}  // namespace btfiles
