#pragma once
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

// The network of the simulator: nothing but the pages that the script was given ("web" in a scene). They are in the folder
// UISIM_WEB, whose file "index" has a line "<number> <address>" for each; the number is the name of the page's file.
namespace sim_http_fetch {

struct Timeouts {
  unsigned long connectMs = 5000;
  unsigned long readMs = 5000;
};

struct Response {
  int statusCode = 0;
  int curlExitCode = 0;
  std::string body;
  std::map<std::string, std::string> headers;
  std::map<std::string, std::string> combinedHeaders;
};

inline bool fetch(const std::string& url, const char*, const std::map<std::string, std::string>&, const std::string&,
                  const char*, Response& out, bool = true, const Timeouts& = {}) {
  out = {};
  out.curlExitCode = 7;  // no connection
  const char* folder = getenv("UISIM_WEB");
  if (!folder) return false;
  std::ifstream index(std::string(folder) + "/index");
  std::string number, address;
  while (index >> number >> address) {
    if (address != url) continue;
    std::ostringstream body;
    body << std::ifstream(std::string(folder) + "/" + number, std::ios::binary).rdbuf();
    out.body = body.str();
    out.headers["content-length"] = std::to_string(out.body.size());
    out.statusCode = 200;
    out.curlExitCode = 0;
    return true;
  }
  fprintf(stderr, "[SIM] no such page in the scene: %s\n", url.c_str());
  return false;
}

}  // namespace sim_http_fetch
