#include "ConnectScreen.h"

#include <I18n.h>
#include <Memory.h>

#include <vector>

#include "ConnectionText.h"
#include "ServerSync.h"
#include "activities/wiki/WikiSources.h"
#include "mail/MailSync.h"

namespace connections {

namespace {
void connect(AudioTransferActivity::Run& run, WikiSources& sources, const std::string& key) {
  mailsync::Report report{run};
  std::string address;  // of the one that is asked for
  struct Server {
    std::string key;
    Connection connection;
  };
  std::vector<Server> servers;
  {
    RenderLock lock;
    const Connections& all = sources.connections();
    const int only = key.empty() ? -1 : all.find(key);
    int count = 0;
    for (int i = 0; i < all.count(); ++i) {
      if (!all.active(i) || (only >= 0 && i != only)) continue;
      ++count;
      if (all.at(i).type == Connection::Type::Server) {
        servers.push_back({all.key(i), all.at(i)});
      } else if (only >= 0) {
        address = all.at(i).address;
      }
    }
    report.several = count > 1;
  }
  if (key.empty() || !address.empty()) mailsync::sync(run, *sources.mailbox(), mailsync::What::All, address, report);
  for (const Server& one : servers) {
    if (run.cancelled()) return;
    const Problem problem = getFromServer(run, sources, one.connection, one.key);
    if (run.cancelled()) return;
    {
      RenderLock lock;
      const int index = sources.connections().find(one.key);
      if (index >= 0) sources.connections().tried(index, problem);
    }
    const Words wrong = words(problem, Connection::Type::Server);
    if (problem != Problem::None) report.failed(one.connection.name, wrong.title, wrong.body);
  }
}
}  // namespace

std::unique_ptr<Activity> connectScreen(GfxRenderer& renderer, MappedInputManager& mappedInput, WikiSources& sources,
                                        const std::string& key) {
  return makeUniqueNoThrow<AudioTransferActivity>(
      renderer, mappedInput, tr(STR_CONNECTIONS),
      [&sources, key](AudioTransferActivity::Run& run) { connect(run, sources, key); }, MessageIcon::Cloud);
}

}  // namespace connections
