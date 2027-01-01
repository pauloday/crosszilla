#pragma once

#include <I18n.h>

#include <memory>
#include <string>

#include "activities/audio/AudioTransferActivity.h"

class Mailbox;

// Gets and sends the mails, over Wi-Fi.
namespace mailsync {

// What the last screen tells: one that fails does not keep the others from their turn, and the first of them is told of.
struct Report {
  AudioTransferActivity::Run& run;
  bool several = false;  // then it says which one
  bool told = false;
  void failed(const std::string& who, StrId title, StrId text);
};

enum class What : uint8_t {
  All,   // sends what waits, and fetches the inbox
  Send,  // only sends
};
// For all addresses that are on, or only one of them.
void sync(AudioTransferActivity::Run& run, Mailbox& mailbox, What what, const std::string& address, Report& report);

// Sends what waits to go out from an address. Null when there is no memory for it.
std::unique_ptr<Activity> sendScreen(GfxRenderer& renderer, MappedInputManager& mappedInput, Mailbox& mailbox,
                                     const std::string& from);

}  // namespace mailsync
