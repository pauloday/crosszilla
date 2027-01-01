#pragma once

#include <functional>
#include <memory>

#include "WString.h"

#ifndef WEBSOCKETS_SERVER_CLIENT_MAX
#define WEBSOCKETS_SERVER_CLIENT_MAX 2
#endif

// Dummy WebSockets object types
enum WStype_t {
  WStype_DISCONNECTED,
  WStype_CONNECTED,
  WStype_TEXT,
  WStype_BIN,
  WStype_ERROR,
  WStype_FRAGMENT_TEXT_START,
  WStype_FRAGMENT_BIN_START,
  WStype_FRAGMENT,
  WStype_FRAGMENT_FIN,
  WStype_PING,
  WStype_PONG,
};

class WebSocketsServer {
public:
  explicit WebSocketsServer(int) {}
  void begin() {}
  void loop() {}
  template <typename T> void onEvent(T) {}
  void broadcastTXT(const String &) {}
  void broadcastTXT(const char *) {}
  void sendTXT(uint8_t, const String &) {}
  void sendTXT(uint8_t, const char *) {}
  bool clientIsConnected(uint8_t) { return false; }
  void disconnect(uint8_t) {}
  void close() {}
};
