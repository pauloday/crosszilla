#pragma once

#include <string>

#include "Connections.h"
#include "activities/audio/AudioTransferActivity.h"

class WikiSources;

namespace connections {

// Downloads the zip that a server answers with, and unpacks what the connection asks for onto the card, over the files
// that are there (docs/data.md). `key` is the connection's.
Problem getFromServer(AudioTransferActivity::Run& run, WikiSources& sources, const Connection& connection,
                      const std::string& key);

}  // namespace connections
