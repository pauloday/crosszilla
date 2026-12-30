#pragma once

#include <I18n.h>
#include <functional>
#include <string>
#include <vector>

#include "AudioNet.h"
#include "activities/Activity.h"
#include "components/StatusMessage.h"
#include "network/HttpDownloader.h"

// A transfer over Wi-Fi with its own screen: connects, runs the job (updating podcasts, downloading an episode or a
// book, fetching mails) with what it is doing, a bar and Cancel, and closes when all went well. Otherwise it says what did not.
class AudioTransferActivity final : public Activity {
 public:
  // What a job works with. It runs on the main task: progress() and cancelled() read the keys and the touch meanwhile.
  class Run {
   public:
    // What is done now, and of what ("Downloading", the episode's title).
    void say(const char* title, const char* item);
    // percent -1: not known.
    void progress(int percent);
    bool cancelled();
    // `resume`: a part from an earlier try is gone on from. The bar goes from `from` to `to` percent.
    HttpDownloader::DownloadError save(const std::string& url, const std::string& path, bool resume, int from = 0,
                                       int to = 100, const std::vector<HttpDownloader::Header>& headers = {});
    // The words of the end screen; none: the screen closes.
    void end(std::string title, std::string text) {
      endTitle = std::move(title);
      endText = std::move(text);
    }

   private:
    friend class AudioTransferActivity;
    explicit Run(AudioTransferActivity& host) : host_(host) {}
    AudioTransferActivity& host_;
    std::string endTitle;
    std::string endText;
  };
  using Job = std::function<void(Run&)>;

  AudioTransferActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string header, Job job,
                        const MessageIcon endIcon = MessageIcon::Podcast)
      : Activity("AudioTransfer", renderer, mappedInput),
        header_(std::move(header)),
        job_(std::move(job)),
        endIcon_(endIcon) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  const char* wifiUse() const override { return tr(STR_DOWNLOAD); }
  bool preventAutoSleep() override { return state_ != State::Ended; }
  bool skipLoopDelay() override { return true; }

 private:
  enum class State : uint8_t { Connecting, Ready, Running, Ended };
  void connect();
  void pump();
  void giveUp();

  audionet::Session session_;
  std::string header_;
  Job job_;
  const MessageIcon endIcon_;  // over the words of the end screen
  State state_ = State::Connecting;
  std::string title_;
  std::string item_;
  int percent_ = -1;
  int shownPercent_ = -1;
  uint32_t shownAt_ = 0;
  uint32_t pumpedAt_ = 0;
  bool cancel_ = false;
  bool goHome_ = false;
};

