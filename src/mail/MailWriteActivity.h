#pragma once

#include <string>

#include "activities/wiki/WritingActivity.h"

class Mailbox;

// Writes a mail: an answer, or one to someone whose address was typed. Send keeps it in the outbox and sends that.
class MailWriteActivity final : public WritingActivity {
 public:
  struct Draft {
    std::string from;  // one of the addresses that are on
    std::string to;
    std::string name;  // of who is answered; empty for a new mail
    std::string subject;
    std::string answers;  // the message id
  };
  MailWriteActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Mailbox& mailbox, Draft draft);

 protected:
  std::string title() const override;
  void drawContent(const Rect& area) override;
  Entry entry() const override;
  void onDone() override;

 private:
  Mailbox& mailbox_;
  const Draft draft_;
};
