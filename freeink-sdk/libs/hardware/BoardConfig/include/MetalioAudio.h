#pragma once

// Shared by AudioManager and Microphone. Only include in Metalio audio paths.
// One reader and one writer may stream concurrently, and their owners may open
// and close from different tasks; end/powerDown must not race their own I/O.
#include <BoardConfig.h>
#include <HardwareSerial.h>
#include <driver/i2s_std.h>
#include <detail/MetalioPcm.h>

#include <mutex>

namespace freeink { namespace metalio {
constexpr uint32_t AUDIO_RATE = 16000;

// Where the BH1098G module sits. The E-Ink4 (S3) speaker pins come from the board profile; the Plus (S31) has no
// AudioManager support, so its pins are here (vendor config.h, AUDIO_I2S_* and BT_AUDIO_*).
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr int PIN_UART_RX = 38, PIN_UART_TX = 39;
constexpr int PIN_BCLK = 42, PIN_WS = 43, PIN_DOUT = 44;
inline bool setAudioAmplifier(bool on) { return metalioplus::setOutput(metalioplus::PIN_AMP_ENABLE, on); }
inline bool prepareBoard() { return metalioplus::ensureBooted() && setAudioAmplifier(false); }
#else
constexpr int PIN_UART_RX = 47, PIN_UART_TX = 48;
inline bool setAudioAmplifier(bool on) { return setAmplifier(on); }
inline bool prepareBoard() { return ensureBooted() && setAmplifier(false); }
#endif

struct AudioBus {
  i2s_chan_handle_t tx = nullptr;
  i2s_chan_handle_t rx = nullptr;
  const void* speaker = nullptr;
  const void* microphone = nullptr;
  bool txEnabled = false;
  bool rxEnabled = false;
  // The module was put in mode 1 since the start. It keeps the mode (its rail stays on), and selecting it takes 1.7 s
  // or more, so it is done once.
  bool modeSelected = false;
  std::recursive_mutex mutex;  // open and close, not the streaming
  HardwareSerial uart{2};
};

inline AudioBus& audioBus() {
  static AudioBus bus;
  return bus;
}

// Mode 1 makes the module the I2S clock master. False only when the UART itself fails.
inline bool selectAudioMode(HardwareSerial& uart) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // The vendor waits a second for "SET MODE 1" and tries again without it. A module that never answers is not an
  // error here: whether it gives a clock shows in the first reads.
  constexpr int TRIES = 3;
  constexpr uint32_t REPLY_MS = 1000;
  constexpr char REPLY[] = "SET MODE 1";
#else
  constexpr int TRIES = 1;
#endif
  for (int i = 0; i < TRIES; ++i) {
    if (uart.print("AT+RX=2\r\n") != 9) return false;
    uart.flush();
    delay(700);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    while (uart.available() > 0) uart.read();
#endif
    if (uart.print("AT+MODE=1\r\n") != 11) return false;
    uart.flush();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    size_t matched = 0;
    for (const uint32_t start = millis(); millis() - start < REPLY_MS;) {
      if (uart.available() <= 0) {
        delay(10);
        continue;
      }
      const char c = static_cast<char>(uart.read());
      matched = c == REPLY[matched] ? matched + 1 : (c == REPLY[0] ? 1 : 0);
      if (matched == sizeof(REPLY) - 1) return true;
    }
#endif
  }
  return true;
}

inline void destroyAudioBus() {
  auto& b = audioBus();
  if (b.txEnabled) i2s_channel_disable(b.tx);
  if (b.rxEnabled) i2s_channel_disable(b.rx);
  b.txEnabled = b.rxEnabled = false;
  if (b.tx) i2s_del_channel(b.tx);
  if (b.rx) i2s_del_channel(b.rx);
  b.tx = b.rx = nullptr;
}

// Puts the module in mode 1 unless that was done before. Blocks for seconds the first time: callers that want a quick
// start later call it ahead, from a task.
inline bool prepareAudio() {
  auto& b = audioBus();
  const std::lock_guard<std::recursive_mutex> lock(b.mutex);
  if (b.modeSelected) return true;
  if (!prepareBoard()) return false;
  // Vendor InitializeBTAudio/BtDefaultModeTask: UART2, mode 1 supplies clocks.
  b.uart.begin(115200, SERIAL_8N1, PIN_UART_RX, PIN_UART_TX);
  b.modeSelected = selectAudioMode(b.uart);
  b.uart.end();
  return b.modeSelected;
}

inline bool acquireAudio(const void* owner, bool input) {
  auto& b = audioBus();
  const std::lock_guard<std::recursive_mutex> lock(b.mutex);
  const void*& slot = input ? b.microphone : b.speaker;
  if (slot) return slot == owner;
  if (!b.tx) {
    if (!prepareAudio() || !prepareBoard()) return false;

    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_SLAVE);
    chan.auto_clear = true;
    if (i2s_new_channel(&chan, &b.tx, &b.rx) != ESP_OK) {
      destroyAudioBus();
      return false;
    }
    i2s_std_config_t cfg = {};
    cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_RATE);
    cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
    cfg.gpio_cfg.mclk = I2S_GPIO_UNUSED;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    cfg.gpio_cfg.bclk = static_cast<gpio_num_t>(PIN_BCLK);
    cfg.gpio_cfg.ws = static_cast<gpio_num_t>(PIN_WS);
    cfg.gpio_cfg.dout = static_cast<gpio_num_t>(PIN_DOUT);
#else
    cfg.gpio_cfg.bclk = static_cast<gpio_num_t>(BoardConfig::ACTIVE.audio.bclk);
    cfg.gpio_cfg.ws = static_cast<gpio_num_t>(BoardConfig::ACTIVE.audio.lrclk);
    cfg.gpio_cfg.dout = static_cast<gpio_num_t>(BoardConfig::ACTIVE.audio.dout);
#endif
    cfg.gpio_cfg.din = static_cast<gpio_num_t>(BoardConfig::ACTIVE.mic.data);
    if (i2s_channel_init_std_mode(b.tx, &cfg) != ESP_OK ||
        i2s_channel_init_std_mode(b.rx, &cfg) != ESP_OK) {
      destroyAudioBus();
      return false;
    }
  }
  slot = owner;
  return true;
}

inline bool startAudio(const void* owner, bool input) {
  auto& b = audioBus();
  const std::lock_guard<std::recursive_mutex> lock(b.mutex);
  if ((input ? b.microphone : b.speaker) != owner) return false;
  bool& enabled = input ? b.rxEnabled : b.txEnabled;
  if (enabled) return true;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Receive takes its clocks from transmit in a full-duplex slave pair; the vendor also enables transmit first. It
  // sends silence (auto_clear).
  if (input && !b.txEnabled) {
    if (i2s_channel_enable(b.tx) != ESP_OK) return false;
    b.txEnabled = true;
  }
#endif
  if (i2s_channel_enable(input ? b.rx : b.tx) != ESP_OK) return false;
  enabled = true;
  return true;
}

inline void stopAudio(const void* owner, bool input) {
  auto& b = audioBus();
  const std::lock_guard<std::recursive_mutex> lock(b.mutex);
  if ((input ? b.microphone : b.speaker) != owner) return;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (!input && b.rxEnabled) return;  // the microphone still takes its clocks from transmit
#endif
  bool& enabled = input ? b.rxEnabled : b.txEnabled;
  if (enabled) i2s_channel_disable(input ? b.rx : b.tx);
  enabled = false;
}

inline void releaseAudio(const void* owner, bool input) {
  auto& b = audioBus();
  const std::lock_guard<std::recursive_mutex> lock(b.mutex);
  const void*& slot = input ? b.microphone : b.speaker;
  if (slot != owner) return;
  stopAudio(owner, input);
  slot = nullptr;
  if (!b.speaker && !b.microphone) destroyAudioBus();
}

// Opens one direction and waits for the module's clock. A module that lost its mode (reset, power) gives none: it is
// put in mode 1 again, once. When it still gives none the direction stays open, and its owner's own time limit decides.
inline bool openAudio(const void* owner, bool input) {
  constexpr uint32_t CLOCK_WAIT_MS = 120;
  auto& b = audioBus();
  const std::lock_guard<std::recursive_mutex> lock(b.mutex);
  const bool selectedBefore = b.modeSelected;
  for (bool again = false;; again = true) {
    if (!acquireAudio(owner, input)) return false;
    if (!startAudio(owner, input)) {
      releaseAudio(owner, input);
      return false;
    }
    int32_t frame[2];
    size_t bytes = 0;
    if (input) {
      i2s_channel_read(b.rx, frame, sizeof(frame), &bytes, CLOCK_WAIT_MS);
    } else {
      // More silence than the DMA buffers hold (6 x 240 frames): the rest only fits once some of it was sent.
      static const int32_t silence[2 * 48] = {};
      size_t total = 0;
      for (int i = 0; i < 31 && total == static_cast<size_t>(i) * sizeof(silence); ++i) {
        i2s_channel_write(b.tx, silence, sizeof(silence), &bytes, CLOCK_WAIT_MS);
        total += bytes;
      }
      bytes = total == 31 * sizeof(silence) ? total : 0;
    }
    const bool busy = input ? b.speaker != nullptr : b.microphone != nullptr;
    if (bytes > 0 || again || !selectedBefore || busy) return true;
    releaseAudio(owner, input);
    b.modeSelected = false;
  }
}
} }  // namespace freeink::metalio
