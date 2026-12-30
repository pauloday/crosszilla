#pragma once

#include <memory>
#include <string>

class Activity;
class GfxRenderer;
class Mailbox;
class MappedInputManager;

// Gets and sends the mails, over Wi-Fi, on a screen of its own.
namespace mailsync {

enum class What : uint8_t {
  All,   // sends what waits, and fetches the inbox
  Send,  // only sends
};
// For all addresses that are on, or only one of them. Null when there is no memory for it.
std::unique_ptr<Activity> screen(GfxRenderer& renderer, MappedInputManager& mappedInput, Mailbox& mailbox, What what,
                                 const std::string& address = {});

}  // namespace mailsync
