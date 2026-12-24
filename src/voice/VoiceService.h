#pragma once

namespace voice {

// Ends a recording (it is saved) and gives up writing out a note. For the USB drive, sleep and restart.
void releaseCard();

}  // namespace voice
