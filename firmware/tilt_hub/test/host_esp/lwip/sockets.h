// Stand-in for lwIP's sockets.h on the host board: the address types, from the Mac's (or Linux's) own headers, and
// the hub's UDP socket on Thread (hub_board.h: what it sent and to whom, what arrives next). No real socket is ever
// opened: sendto and recvfrom are the board's. Tests only.
#pragma once
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <cstring>
#include "hub_board.h"
// lwIP's: an IPv6 address as text.
inline char *inet6_ntoa_r(const in6_addr &a, char *buf, int n) { return inet_ntop(AF_INET6, &a, buf, (socklen_t)n) ? buf : nullptr; }
namespace hubhost {
// A datagram the hub sends: kept with its address (sent()), then handed to onSend (the controllers on Thread).
inline ssize_t sendTo(int fd, const void *b, size_t n, int, const sockaddr *to, socklen_t tl) {
  if (fd < 0) return -1;                         // the socket did not start
  Dgram d;
  memcpy(&d.peer, to, tl < sizeof d.peer ? tl : sizeof d.peer);
  d.bytes.assign((const char *)b, n);
  hubBoard().sent.push_back(d);
  if (hubBoard().onSend) { std::function<void(const Dgram &)> fn = hubBoard().onSend; fn(d); }
  return (ssize_t)n;
}
// The next datagram that arrived (arrive()), cut to the room given as a socket does; -1 when none is waiting (on the
// chip the task would wait for one).
inline ssize_t recvFrom(int fd, void *b, size_t n, int, sockaddr *from, socklen_t *fl) {
  if (fd < 0 || hubBoard().inbox.empty()) return -1;
  Dgram d = hubBoard().inbox.front();
  hubBoard().inbox.pop_front();
  size_t k = d.bytes.size() < n ? d.bytes.size() : n;
  memcpy(b, d.bytes.data(), k);
  if (from && fl) { memcpy(from, &d.peer, *fl < sizeof d.peer ? *fl : sizeof d.peer); *fl = sizeof d.peer; }
  return (ssize_t)k;
}
}  // namespace hubhost
#define sendto(...) hubhost::sendTo(__VA_ARGS__)
#define recvfrom(...) hubhost::recvFrom(__VA_ARGS__)
