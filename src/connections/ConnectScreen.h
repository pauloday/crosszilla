#pragma once

#include <memory>
#include <string>

class Activity;
class GfxRenderer;
class MappedInputManager;
class WikiSources;

namespace connections {

// Gets and sends the mails, and gets what the servers have, on a screen of its own: for all connections that are on, or
// only the one with this key. Null when there is no memory for it.
std::unique_ptr<Activity> connectScreen(GfxRenderer& renderer, MappedInputManager& mappedInput, WikiSources& sources,
                                        const std::string& key = {});

}  // namespace connections
