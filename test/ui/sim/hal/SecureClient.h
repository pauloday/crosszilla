#pragma once
// Stand-in for the SDK's TLS client: a plain connection to a server on this computer, at 10000 + the port.
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <functional>
namespace freeink {
class SecureClient {
 public:
  ~SecureClient() { stop(); }
  void setCACert(const char*) {}
  void setInsecure() {}
  void setAbortCallback(std::function<bool()>) {}
  int connect(const char*, uint16_t port) {
    stop();
    fd_ = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(10000 + port);
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd_, reinterpret_cast<sockaddr*>(&to), sizeof(to)) != 0) { stop(); return 0; }
    fcntl(fd_, F_SETFL, O_NONBLOCK);
    return 1;
  }
  size_t write(const uint8_t* data, size_t size) { return fd_ < 0 ? 0 : send(fd_, data, size, MSG_NOSIGNAL); }
  int read(uint8_t* out, size_t size) {
    if (fd_ < 0) return -1;
    // The simulator's time runs ahead of the server's.
    pollfd ready{fd_, POLLIN, 0};
    poll(&ready, 1, 1000);
    const ssize_t got = recv(fd_, out, size, 0);
    if (got == 0 || (got < 0 && errno != EAGAIN)) { stop(); return -1; }
    return got < 0 ? 0 : got;
  }
  uint8_t connected() { return fd_ >= 0; }
  void stop() { if (fd_ >= 0) close(fd_); fd_ = -1; }
 private:
  int fd_ = -1;
};
}
