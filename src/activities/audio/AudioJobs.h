#pragma once

#include <memory>
#include <string>

#include "AudioTransferActivity.h"
#include "apps/audiobooks/LibriVox.h"

#if CROSSFADE_AUDIO

// The transfers the audio screens start, each for an AudioTransferActivity.
namespace audiojobs {

using Job = AudioTransferActivity::Job;

// Fetches the subscribed shows' feeds, and pictures of new shows. feedUrl: only that show.
Job updateFeeds(std::string feedUrl = {});
// One episode to the card; goes on from the part an earlier try left.
Job downloadEpisode(std::string showFolder, uint32_t episodeId, std::string title);
// A LibriVox book, chapter by chapter, in a folder of its own under /audiobooks.
Job downloadBook(std::shared_ptr<apps::audiobooks::librivox::Book> book);
// The chapters still missing of a book whose download was stopped. path: its folder.
Job downloadRest(std::string path);

}  // namespace audiojobs

#endif
