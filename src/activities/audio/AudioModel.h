#pragma once

#include <cstdint>
#include <string>

#include "audio/AudioPlayer.h"
#include "audio/BookLibrary.h"
#include "audio/PodcastLibrary.h"

// What the audio screens share: the list of audiobooks, and starting things. Main task; where a list a render may be
// reading changes, the render lock is taken here.
namespace audiomodel {

// The audiobooks: those under way first (the last one listened to on top), then the others A to Z, finished ones last.
const audio::BookList& books();
bool booksRead();
// Reads /audiobooks. progress: while books are opened for the first time.
void readBooks(void (*progress)(int done, int total, void* ctx), void* ctx);
// Where the open book is now, put into its row.
void refreshOpenBook();
// The card may have changed (files sent, a download): the lists are read again when they are next shown.
void invalidate();

// Goes on with what was heard last, when nothing is loaded. False when there is nothing, or its file is gone.
bool resumeLast();

// Music. Ids of the whole library, mixed.
bool shuffleLibrary();

// Podcasts. Plays the downloaded episode in row `row` of the index.
bool playEpisode(int row);
// "Nov 25, 2026 · 48 min"
std::string episodeLine(const audio::podcast::Row& row);

}  // namespace audiomodel

