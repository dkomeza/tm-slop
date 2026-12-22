// Thin socket/time shim so the server builds unchanged against lwIP on the
// ESP32 and against POSIX sockets in the Linux simulator.
#pragma once

#include <errno.h>
#include <stdint.h>

#if defined(ESP_PLATFORM) || defined(ARDUINO_ARCH_ESP32)

#include <esp_timer.h>
#include <lwip/sockets.h>

namespace pc {
namespace plat {
inline uint32_t millis() { return (uint32_t)(esp_timer_get_time() / 1000); }
inline int s_socket(int d, int t, int p) { return lwip_socket(d, t, p); }
inline int s_bind(int fd, const struct sockaddr *a, socklen_t l) { return lwip_bind(fd, a, l); }
inline int s_listen(int fd, int backlog) { return lwip_listen(fd, backlog); }
inline int s_accept(int fd, struct sockaddr *a, socklen_t *l) { return lwip_accept(fd, a, l); }
inline int s_recv(int fd, void *b, size_t n) { return (int)lwip_recv(fd, b, n, 0); }
inline int s_send(int fd, const void *b, size_t n) { return (int)lwip_send(fd, b, n, 0); }
inline int s_recvfrom(int fd, void *b, size_t n, struct sockaddr *a, socklen_t *l) {
  return (int)lwip_recvfrom(fd, b, n, 0, a, l);
}
inline int s_sendto(int fd, const void *b, size_t n, const struct sockaddr *a, socklen_t l) {
  return (int)lwip_sendto(fd, b, n, 0, a, l);
}
inline int s_close(int fd) { return lwip_close(fd); }
inline int s_shutdown_wr(int fd) { return lwip_shutdown(fd, SHUT_WR); }
inline int s_select(int n, fd_set *r, fd_set *w, struct timeval *tv) {
  return lwip_select(n, r, w, nullptr, tv);
}
inline int s_setopt(int fd, int level, int name, int value) {
  return lwip_setsockopt(fd, level, name, &value, sizeof(value));
}
inline int s_nonblock(int fd) {
  int fl = lwip_fcntl(fd, F_GETFL, 0);
  return lwip_fcntl(fd, F_SETFL, (fl < 0 ? 0 : fl) | O_NONBLOCK);
}
}  // namespace plat
}  // namespace pc

#else  // ---- POSIX ----------------------------------------------------------

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

namespace pc {
namespace plat {
inline uint32_t millis() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
}
inline int s_socket(int d, int t, int p) { return ::socket(d, t, p); }
inline int s_bind(int fd, const struct sockaddr *a, socklen_t l) { return ::bind(fd, a, l); }
inline int s_listen(int fd, int backlog) { return ::listen(fd, backlog); }
inline int s_accept(int fd, struct sockaddr *a, socklen_t *l) { return ::accept(fd, a, l); }
inline int s_recv(int fd, void *b, size_t n) { return (int)::recv(fd, b, n, 0); }
inline int s_send(int fd, const void *b, size_t n) { return (int)::send(fd, b, n, MSG_NOSIGNAL); }
inline int s_recvfrom(int fd, void *b, size_t n, struct sockaddr *a, socklen_t *l) {
  return (int)::recvfrom(fd, b, n, 0, a, l);
}
inline int s_sendto(int fd, const void *b, size_t n, const struct sockaddr *a, socklen_t l) {
  return (int)::sendto(fd, b, n, MSG_NOSIGNAL, a, l);
}
inline int s_close(int fd) { return ::close(fd); }
inline int s_shutdown_wr(int fd) { return ::shutdown(fd, SHUT_WR); }
inline int s_select(int n, fd_set *r, fd_set *w, struct timeval *tv) {
  return ::select(n, r, w, nullptr, tv);
}
inline int s_setopt(int fd, int level, int name, int value) {
  return ::setsockopt(fd, level, name, &value, sizeof(value));
}
inline int s_nonblock(int fd) {
  int fl = ::fcntl(fd, F_GETFL, 0);
  return ::fcntl(fd, F_SETFL, (fl < 0 ? 0 : fl) | O_NONBLOCK);
}
}  // namespace plat
}  // namespace pc

#endif
