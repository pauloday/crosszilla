#include "WebServer.h"

// A server that nobody asks for anything: the screens that run one only need it to be there.
WebServer::WebServer(int) {}
WebServer::~WebServer() {}
void WebServer::begin() {}
void WebServer::stop() {}
void WebServer::handleClient() {}
void WebServer::on(const char*, int, std::function<void()>) {}
void WebServer::on(const char*, int, std::function<void()>, std::function<void()>) {}
void WebServer::onNotFound(std::function<void()>) {}
void WebServer::collectHeaders(const char**, size_t) {}
void WebServer::addHandler(RequestHandler* handler) { delete handler; }
WebServer& WebServer::addMiddleware(Middleware*) { return *this; }
WebServer& WebServer::addMiddleware(Middleware::Function) { return *this; }
WebServer& WebServer::removeMiddleware(Middleware*) { return *this; }
void WebServer::send(int, const char*, const char*) {}
void WebServer::send_P(int, const char*, const char*, size_t) {}
void WebServer::sendHeader(const char*, const char*, bool) {}
void WebServer::sendContent(const String&) {}
void WebServer::sendContent(const char*) {}
void WebServer::sendContent(const char*, size_t) {}
void WebServer::setContentLength(size_t) {}
int WebServer::method() { return HTTP_GET; }
String WebServer::uri() { return "/"; }
bool WebServer::hasArg(const char*) { return false; }
String WebServer::arg(const char*) { return ""; }
String WebServer::arg(int) { return ""; }
int WebServer::args() { return 0; }
String WebServer::argName(int) { return ""; }
String WebServer::header(const char*) { return ""; }
String WebServer::header(int) { return ""; }
String WebServer::headerName(int) { return ""; }
int WebServer::headers() { return 0; }
bool WebServer::hasHeader(const char*) { return false; }
String WebServer::urlDecode(const String& text) { return text; }
NetworkClient WebServer::client() { return {}; }
long WebServer::clientContentLength() { return 0; }
HTTPUpload& WebServer::upload() {
  static HTTPUpload none{};
  return none;
}
size_t WebServer::_currentClientWrite(const char*, size_t) { return 0; }
size_t WebServer::_currentClientWrite_P(const char*, size_t) { return 0; }
