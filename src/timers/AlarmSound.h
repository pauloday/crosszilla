#pragma once

// The sound of a timer that is up, from the reader's own speaker. What was playing pauses while it lasts: only one can
// have the speaker, and someone with headphones on would not hear it. It goes on by itself until stop().
namespace alarmsound {

void start();  // main task
void stop();   // main task; what was playing goes on

}  // namespace alarmsound
