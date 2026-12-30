// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 gtty contributors
// BSD sockets as the system has them: its own on Linux and macOS, Winsock on Windows.
// Included in place of <sys/socket.h> and its company; what differs is wrapped here.
//
// Linux spells two things as flags that macOS/BSD spell as separate calls:
//   SOCK_CLOEXEC / SOCK_NONBLOCK in socket()  -> fcntl() after the fact
//   MSG_NOSIGNAL in send()                    -> SO_NOSIGPIPE on the socket
// socketFd() and sendFlags() hide the difference; call prepareAccepted() on sockets
// obtained from accept().
//
// Windows has its own names for closing and polling a socket and for the error of the
// last call: closeFd(), pollFds() and lastError() are those, and are close(), poll() and
// errno everywhere else. A socket is kept in an int on every system, -1 for none, and
// buffers are passed as char* (Winsock's declarations want that; the others take
// anything).
#pragma once

#include <cerrno>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <sys/types.h>  // ssize_t
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace gtty::net {

// Before the first socket of the program; calling it again does nothing. socketFd()
// calls it, so only code that starts with something else (getaddrinfo) has to.
inline void init() {
#ifdef _WIN32
  static const int started = [] {
    WSADATA data;
    return WSAStartup(MAKEWORD(2, 2), &data);
  }();
  (void)started;
#endif
}

// errno of the socket call that just failed. On Windows, Winsock's code as the errno
// value of the same meaning, so that callers compare with EAGAIN and its like and
// strerror() has a text for it.
inline int lastError() {
#ifdef _WIN32
  switch (WSAGetLastError()) {
    case 0: return 0;
    case WSAEWOULDBLOCK: return EWOULDBLOCK;
    case WSAEINPROGRESS: case WSAEALREADY: return EINPROGRESS;
    case WSAEINTR: return EINTR;
    case WSAECONNREFUSED: return ECONNREFUSED;
    case WSAECONNRESET: return ECONNRESET;
    case WSAECONNABORTED: return ECONNABORTED;
    case WSAETIMEDOUT: return ETIMEDOUT;
    case WSAEHOSTUNREACH: return EHOSTUNREACH;
    case WSAENETUNREACH: return ENETUNREACH;
    case WSAENETDOWN: return ENETDOWN;
    case WSAEADDRINUSE: return EADDRINUSE;
    case WSAEADDRNOTAVAIL: return EADDRNOTAVAIL;
    case WSAEACCES: return EACCES;
    case WSAENOTCONN: return ENOTCONN;
    case WSAEMSGSIZE: return EMSGSIZE;
    case WSAEINVAL: return EINVAL;
    case WSAEMFILE: return EMFILE;
    default: return EIO;
  }
#else
  return errno;
#endif
}

// Whether a connect() on a non-blocking socket that failed with `err` is only under
// way (to be waited for with pollFds() and read with socketError()).
inline bool connectPending(int err) {
#ifdef _WIN32
  return err == EWOULDBLOCK || err == EINPROGRESS;  // Winsock says "would block" here
#else
  return err == EINPROGRESS;
#endif
}

// SO_ERROR of the socket, as an errno value: what a non-blocking connect() came to.
inline int socketError(int fd) {
#ifdef _WIN32
  int soerr = 0;
  int len = sizeof soerr;
  if (::getsockopt(static_cast<SOCKET>(fd), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soerr), &len) != 0) return EIO;
  if (soerr == 0) return 0;
  WSASetLastError(soerr);
  return lastError();
#else
  int soerr = 0;
  socklen_t len = sizeof soerr;
  ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &len);
  return soerr;
#endif
}

inline void closeFd(int fd) {
#ifdef _WIN32
  ::closesocket(static_cast<SOCKET>(fd));
#else
  ::close(fd);
#endif
}

// A pollfd for `fd`, and the fd of one: Winsock's has a field of another type.
inline pollfd pollEntry(int fd, short events) {
  pollfd p{};
#ifdef _WIN32
  p.fd = static_cast<SOCKET>(fd);
#else
  p.fd = fd;
#endif
  p.events = events;
  return p;
}
inline int pollFdOf(const pollfd& p) { return static_cast<int>(p.fd); }

// poll(). (WSAPoll() takes the same structure and flags.)
inline int pollFds(pollfd* fds, size_t count, int timeoutMs) {
#ifdef _WIN32
  if (count == 0) { ::Sleep(timeoutMs > 0 ? static_cast<DWORD>(timeoutMs) : 0); return 0; }
  return ::WSAPoll(fds, static_cast<ULONG>(count), timeoutMs);
#else
  return ::poll(fds, count, timeoutMs);
#endif
}

inline void setNonBlocking(int fd) {
#ifdef _WIN32
  u_long on = 1;
  ::ioctlsocket(static_cast<SOCKET>(fd), FIONBIO, &on);
#else
  int flags = ::fcntl(fd, F_GETFL);
  if (flags >= 0) ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
#endif
}

// Let a listening socket take its port again right after the last program to hold it
// has gone. Not on Windows, where the port is free at once anyway and the same option
// would let a second program listen on a port that is in use.
inline void reuseAddr(int fd) {
#ifdef _WIN32
  (void)fd;
#else
  int one = 1;
  ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#endif
}

// Suppress SIGPIPE for writes to this socket on platforms without MSG_NOSIGNAL.
inline void noSigPipe(int fd) {
#ifdef SO_NOSIGPIPE
  int one = 1;
  ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#else
  (void)fd;
#endif
}

// Flags for send() that keep a write to a closed peer from raising SIGPIPE.
inline constexpr int sendFlags() {
#ifdef MSG_NOSIGNAL
  return MSG_NOSIGNAL;
#else
  return 0;  // handled by SO_NOSIGPIPE in socketFd()/noSigPipe(); no SIGPIPE on Windows
#endif
}

// A socket from accept(): no SIGPIPE, close-on-exec, non-blocking.
inline void prepareAccepted(int fd) {
  noSigPipe(fd);
#ifndef _WIN32
  ::fcntl(fd, F_SETFD, FD_CLOEXEC);
#endif
  setNonBlocking(fd);
}

// socket() with close-on-exec and, optionally, O_NONBLOCK already set.
inline int socketFd(int family, int type, int protocol, bool nonblock = false) {
#if defined(_WIN32)
  init();
  const SOCKET s = ::socket(family, type, protocol);
  if (s == INVALID_SOCKET) return -1;
  const int fd = static_cast<int>(s);
  if (nonblock) setNonBlocking(fd);
  if (type == SOCK_DGRAM) {
    // A datagram to a port nobody listens on comes back as an error from a later
    // receive ("connection reset"), and goes on doing so: switched off.
    BOOL report = FALSE;
    DWORD done = 0;
    ::WSAIoctl(s, _WSAIOW(IOC_VENDOR, 12) /* SIO_UDP_CONNRESET */, &report, sizeof report, nullptr, 0, &done, nullptr, nullptr);
  }
  return fd;
#elif defined(SOCK_CLOEXEC) && defined(SOCK_NONBLOCK)
  int fd = ::socket(family, type | SOCK_CLOEXEC | (nonblock ? SOCK_NONBLOCK : 0), protocol);
  if (fd < 0) return fd;
  noSigPipe(fd);
  return fd;
#else
  int fd = ::socket(family, type, protocol);
  if (fd < 0) return fd;
  int fdFlags = ::fcntl(fd, F_GETFD);
  if (fdFlags >= 0) ::fcntl(fd, F_SETFD, fdFlags | FD_CLOEXEC);
  if (nonblock) setNonBlocking(fd);
  noSigPipe(fd);
  return fd;
#endif
}

}  // namespace gtty::net
