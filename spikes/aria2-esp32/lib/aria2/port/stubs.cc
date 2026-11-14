// POSIX pieces aria2 links against that ESP-IDF lacks (declared in esp_port.h).
#include <errno.h>
#include <stdio.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>

#include <signal.h>
#include <unistd.h>
#include <sys/uio.h>

namespace aria2 {
int daemon(int, int) {  // option_processing.cc, for --daemon: no processes to detach from
  errno = ENOSYS;
  return -1;
}
}  // namespace aria2

extern "C" a2_sighandler_t signal(int, a2_sighandler_t) {
  errno = ENOSYS;
  return SIG_ERR;
}

extern "C" int execlp(const char *, const char *, ...) {  // --on-download-* hooks
  errno = ENOSYS;
  return -1;
}

// SocketCore::writeVector(): one write() per piece; stops at the first short one.
extern "C" ssize_t writev(int fd, const struct iovec *iov, int iovcnt) {
  ssize_t total = 0;
  for (int i = 0; i < iovcnt; i++) {
    if (iov[i].iov_len == 0) continue;
    ssize_t n = write(fd, iov[i].iov_base, iov[i].iov_len);
    if (n < 0) return total > 0 ? total : -1;
    total += n;
    if ((size_t)n < iov[i].iov_len) break;
  }
  return total;
}

extern "C" const char *gai_strerror(int ecode) {
  static char buf[32];
  snprintf(buf, sizeof(buf), "getaddrinfo error %d", ecode);
  return buf;
}

extern "C" int a2_getnameinfo(const struct sockaddr *sa, socklen_t salen, char *host, socklen_t hostlen,
                              char *serv, socklen_t servlen, int) {
  const void *addr;
  uint16_t port;
  if (sa->sa_family == AF_INET && salen >= sizeof(sockaddr_in)) {
    auto in = reinterpret_cast<const sockaddr_in *>(sa);
    addr = &in->sin_addr;
    port = ntohs(in->sin_port);
  } else if (sa->sa_family == AF_INET6 && salen >= sizeof(sockaddr_in6)) {
    auto in6 = reinterpret_cast<const sockaddr_in6 *>(sa);
    addr = &in6->sin6_addr;
    port = ntohs(in6->sin6_port);
  } else {
    return EAI_FAMILY;
  }
  if (host && hostlen && !inet_ntop(sa->sa_family, addr, host, hostlen)) return EAI_FAIL;
  if (serv && servlen && snprintf(serv, servlen, "%u", port) >= (int)servlen) return EAI_FAIL;
  return 0;
}

