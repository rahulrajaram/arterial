#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linux/io_uring.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <openssl/bio.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#define ART_OK       0
#define ART_ERR     -1
#define ART_TIMEOUT -2

#define ART_ALPN_MAX 512

typedef struct {
    SSL_CTX *ctx;
    SSL *ssl;
    int fd;
    unsigned char alpn_wire[ART_ALPN_MAX];
    size_t alpn_wire_len;
} art_tls_conn;

typedef struct {
    int fd;
    int eof;
} art_bio_state;

static int64_t art_now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000);
}

static void art_set_err(char *errbuf, uint64_t errlen, const char *msg) {
    if (!errbuf || errlen == 0) return;
    snprintf(errbuf, (size_t)errlen, "%s", msg ? msg : "unknown error");
}

static void art_set_errno_err(char *errbuf, uint64_t errlen, const char *ctx, int err) {
    if (!errbuf || errlen == 0) return;
    char tmp[256];
    tmp[0] = '\0';
#if defined(_GNU_SOURCE) && !defined(__APPLE__)
    const char *s = strerror_r(err, tmp, sizeof(tmp));
    snprintf(errbuf, (size_t)errlen, "%s: %s (errno %d)", ctx, s ? s : "error", err);
#else
    if (strerror_r(err, tmp, sizeof(tmp)) != 0) {
        snprintf(tmp, sizeof(tmp), "errno %d", err);
    }
    snprintf(errbuf, (size_t)errlen, "%s: %s", ctx, tmp);
#endif
}

static void art_clear_ssl_errors(void) {
    ERR_clear_error();
}

static void art_set_ssl_err(char *errbuf, uint64_t errlen, const char *ctx, SSL *ssl, int ret) {
    if (!errbuf || errlen == 0) return;
    if (ssl) {
        long vr = SSL_get_verify_result(ssl);
        if (vr != X509_V_OK) {
            snprintf(errbuf, (size_t)errlen, "%s: certificate verify failed: %s",
                     ctx, X509_verify_cert_error_string(vr));
            art_clear_ssl_errors();
            return;
        }
        int ssl_err = SSL_get_error(ssl, ret);
        unsigned long e = ERR_get_error();
        if (e != 0) {
            char detail[256];
            ERR_error_string_n(e, detail, sizeof(detail));
            snprintf(errbuf, (size_t)errlen, "%s: %s", ctx, detail);
            art_clear_ssl_errors();
            return;
        }
        if (ssl_err == SSL_ERROR_SYSCALL && errno != 0) {
            art_set_errno_err(errbuf, errlen, ctx, errno);
            return;
        }
        snprintf(errbuf, (size_t)errlen, "%s: ssl error %d", ctx, ssl_err);
        return;
    }
    unsigned long e = ERR_get_error();
    if (e != 0) {
        char detail[256];
        ERR_error_string_n(e, detail, sizeof(detail));
        snprintf(errbuf, (size_t)errlen, "%s: %s", ctx, detail);
        art_clear_ssl_errors();
        return;
    }
    snprintf(errbuf, (size_t)errlen, "%s: TLS failure", ctx);
}

static int art_poll_fd_events(int fd, short events, int timeout_ms, int64_t deadline_ms, int has_deadline) {
    if (fd < 0) return -1;
    for (;;) {
        int wait_ms = timeout_ms;
        if (has_deadline) {
            int64_t rem = deadline_ms - art_now_ms();
            if (rem <= 0) return 0;
            wait_ms = rem > 2147483647LL ? 2147483647 : (int)rem;
        }
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = events;
        pfd.revents = 0;
        int rc = poll(&pfd, 1, wait_ms);
        if (rc < 0) {
            if (errno == EINTR) {
                if (timeout_ms == 0) return 0;
                continue;
            }
            return -1;
        }
        if (rc == 0) return 0;
        if (pfd.revents & POLLNVAL) return -1;
        return 1;
    }
}

static int art_poll_simple(int fd, short events, int timeout_ms) {
    if (timeout_ms < 0) {
        return art_poll_fd_events(fd, events, -1, 0, 0);
    }
    if (timeout_ms == 0) {
        return art_poll_fd_events(fd, events, 0, 0, 0);
    }
    return art_poll_fd_events(fd, events, timeout_ms, art_now_ms() + timeout_ms, 1);
}

static int art_set_nonblock(int fd, int on) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return -1;
    int next = on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
    if (next == flags) return 0;
    return fcntl(fd, F_SETFL, next);
}

static int art_is_ip_literal(const char *host) {
    if (!host || host[0] == '\0') return 0;
    struct in_addr v4;
    struct in6_addr v6;
    if (inet_pton(AF_INET, host, &v4) == 1) return 1;
    if (inet_pton(AF_INET6, host, &v6) == 1) return 1;
    return 0;
}

static int art_fill_sockaddr_fast(const char *host, int32_t port, struct sockaddr_storage *ss, socklen_t *slen) {
    if (!host || host[0] == '\0' || port < 0 || port > 65535) return 0;
    struct in_addr v4;
    if (inet_pton(AF_INET, host, &v4) == 1) {
        struct sockaddr_in *sin = (struct sockaddr_in *)ss;
        memset(sin, 0, sizeof(*sin));
        sin->sin_family = AF_INET;
        sin->sin_port = htons((uint16_t)port);
        sin->sin_addr = v4;
        *slen = sizeof(*sin);
        return 1;
    }
    struct in6_addr v6;
    if (inet_pton(AF_INET6, host, &v6) == 1) {
        struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)ss;
        memset(sin6, 0, sizeof(*sin6));
        sin6->sin6_family = AF_INET6;
        sin6->sin6_port = htons((uint16_t)port);
        sin6->sin6_addr = v6;
        *slen = sizeof(*sin6);
        return 1;
    }
    return 0;
}

static int art_resolve_addr(const char *host, int32_t port, int socktype, int passive, struct addrinfo **out, char *errbuf, uint64_t errlen) {
    if (port < 0 || port > 65535) {
        art_set_err(errbuf, errlen, "port out of range (0..65535)");
        return -1;
    }
    char portbuf[16];
    snprintf(portbuf, sizeof(portbuf), "%d", port);
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = socktype;
    if (passive && (!host || host[0] == '\0')) {
        hints.ai_flags = AI_PASSIVE;
        hints.ai_family = AF_INET;
    }
    const char *node = (host && host[0] != '\0') ? host : NULL;
    int rc = getaddrinfo(node, portbuf, &hints, out);
    if (rc != 0) {
        if (errbuf && errlen > 0) {
            snprintf(errbuf, (size_t)errlen, "resolve %s:%d: %s", node ? node : "*", port, gai_strerror(rc));
        }
        return -1;
    }
    return 0;
}

int64_t art_tcp_listen(const char *host, int32_t port, int32_t backlog, int32_t reuseport, char *errbuf, uint64_t errlen) {
    if (backlog <= 0) backlog = 128;
    struct addrinfo *res = NULL;
    if (art_resolve_addr(host, port, SOCK_STREAM, 1, &res, errbuf, errlen) != 0) {
        return ART_ERR;
    }
    int fd = -1;
    int last_errno = 0;
    for (struct addrinfo *ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, ai->ai_protocol);
        if (fd < 0) {
            last_errno = errno;
            continue;
        }
        int one = 1;
        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        if (reuseport) {
            if (setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one)) != 0) {
                last_errno = errno;
                close(fd);
                fd = -1;
                continue;
            }
        }
        if (bind(fd, ai->ai_addr, ai->ai_addrlen) == 0 && listen(fd, backlog) == 0) {
            break;
        }
        last_errno = errno;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        art_set_errno_err(errbuf, errlen, "tcp-listen", last_errno ? last_errno : EADDRNOTAVAIL);
        return ART_ERR;
    }
    return (int64_t)fd;
}

int64_t art_tcp_accept(int32_t listen_fd, int32_t timeout_ms, char *errbuf, uint64_t errlen) {
    if (listen_fd < 0) {
        art_set_err(errbuf, errlen, "invalid listen socket");
        return ART_ERR;
    }
    int has_deadline = (timeout_ms > 0);
    int64_t deadline = has_deadline ? art_now_ms() + timeout_ms : 0;
    for (;;) {
        if (timeout_ms >= 0) {
            int pr = art_poll_fd_events(listen_fd, POLLIN, timeout_ms, deadline, has_deadline);
            if (pr == 0) return ART_TIMEOUT;
            if (pr < 0) {
                art_set_errno_err(errbuf, errlen, "tcp-accept poll", errno);
                return ART_ERR;
            }
        }
        int cfd = accept4(listen_fd, NULL, NULL, SOCK_CLOEXEC);
        if (cfd >= 0) return (int64_t)cfd;
        if (errno == EINTR) continue;
        if ((errno == EAGAIN || errno == EWOULDBLOCK) && timeout_ms >= 0) {
            if (timeout_ms == 0) return ART_TIMEOUT;
            continue;
        }
        art_set_errno_err(errbuf, errlen, "tcp-accept", errno);
        return ART_ERR;
    }
}

int64_t art_tcp_connect(const char *host, int32_t port, int32_t timeout_ms, char *errbuf, uint64_t errlen) {
    if (!host || host[0] == '\0') {
        art_set_err(errbuf, errlen, "tcp-connect requires a host");
        return ART_ERR;
    }
    struct addrinfo *res = NULL;
    if (art_resolve_addr(host, port, SOCK_STREAM, 0, &res, errbuf, errlen) != 0) {
        return ART_ERR;
    }
    int has_deadline = (timeout_ms > 0);
    int64_t deadline = has_deadline ? art_now_ms() + timeout_ms : 0;
    int last_errno = 0;
    int timed_out = 0;
    int fd = -1;
    for (struct addrinfo *ai = res; ai != NULL; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, ai->ai_protocol);
        if (s < 0) {
            last_errno = errno;
            continue;
        }
        if (timeout_ms >= 0) {
            if (art_set_nonblock(s, 1) != 0) {
                last_errno = errno;
                close(s);
                continue;
            }
        }
        int rc;
        do {
            rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        } while (rc < 0 && errno == EINTR && timeout_ms < 0);
        if (rc == 0) {
            if (timeout_ms >= 0) (void)art_set_nonblock(s, 0);
            fd = s;
            break;
        }
        if (timeout_ms >= 0 && (errno == EINPROGRESS || errno == EINTR)) {
            int pr = art_poll_fd_events(s, POLLOUT, timeout_ms, deadline, has_deadline);
            if (pr == 0) {
                timed_out = 1;
                close(s);
                continue;
            }
            if (pr < 0) {
                last_errno = errno;
                close(s);
                continue;
            }
            int so_err = 0;
            socklen_t len = sizeof(so_err);
            if (getsockopt(s, SOL_SOCKET, SO_ERROR, &so_err, &len) != 0) {
                last_errno = errno;
                close(s);
                continue;
            }
            if (so_err != 0) {
                last_errno = so_err;
                close(s);
                continue;
            }
            (void)art_set_nonblock(s, 0);
            fd = s;
            break;
        }
        last_errno = errno;
        close(s);
    }
    freeaddrinfo(res);
    if (fd >= 0) return (int64_t)fd;
    if (timed_out && last_errno == 0) return ART_TIMEOUT;
    art_set_errno_err(errbuf, errlen, "tcp-connect", last_errno ? last_errno : ECONNREFUSED);
    return ART_ERR;
}

int64_t art_udp_open(const char *host, int32_t port, char *errbuf, uint64_t errlen) {
    if ((!host || host[0] == '\0') && port == 0) {
        int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (fd < 0) {
            art_set_errno_err(errbuf, errlen, "udp-open", errno);
            return ART_ERR;
        }
        return (int64_t)fd;
    }
    struct addrinfo *res = NULL;
    if (art_resolve_addr(host, port, SOCK_DGRAM, 1, &res, errbuf, errlen) != 0) {
        return ART_ERR;
    }
    int fd = -1;
    int last_errno = 0;
    for (struct addrinfo *ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, ai->ai_protocol);
        if (fd < 0) {
            last_errno = errno;
            continue;
        }
        int one = 1;
        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        if (bind(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
            break;
        }
        last_errno = errno;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        art_set_errno_err(errbuf, errlen, "udp-open", last_errno ? last_errno : EADDRNOTAVAIL);
        return ART_ERR;
    }
    return (int64_t)fd;
}

int64_t art_udp_send(int32_t fd, const uint8_t *buf, uint64_t len, const char *host, int32_t port, char *errbuf, uint64_t errlen) {
    if (fd < 0) {
        art_set_err(errbuf, errlen, "invalid udp socket");
        return ART_ERR;
    }
    struct sockaddr_storage ss;
    socklen_t slen = 0;
    struct addrinfo *res = NULL;
    const struct sockaddr *dst = NULL;
    if (art_fill_sockaddr_fast(host, port, &ss, &slen)) {
        dst = (const struct sockaddr *)&ss;
    } else {
        if (art_resolve_addr(host, port, SOCK_DGRAM, 0, &res, errbuf, errlen) != 0) {
            return ART_ERR;
        }
        dst = res->ai_addr;
        slen = res->ai_addrlen;
    }
    ssize_t sent;
    do {
        sent = sendto(fd, buf, (size_t)len, MSG_NOSIGNAL, dst, slen);
    } while (sent < 0 && errno == EINTR);
    if (res) freeaddrinfo(res);
    if (sent < 0) {
        art_set_errno_err(errbuf, errlen, "udp-send", errno);
        return ART_ERR;
    }
    return (int64_t)sent;
}

int64_t art_udp_recv(int32_t fd, uint8_t *buf, uint64_t cap, int32_t timeout_ms, char *peer_buf, uint64_t peer_cap, int32_t *peer_port_out, char *errbuf, uint64_t errlen) {
    if (fd < 0) {
        art_set_err(errbuf, errlen, "invalid udp socket");
        return ART_ERR;
    }
    if (peer_buf && peer_cap > 0) peer_buf[0] = '\0';
    if (peer_port_out) *peer_port_out = 0;
    int has_deadline = (timeout_ms > 0);
    int64_t deadline = has_deadline ? art_now_ms() + timeout_ms : 0;
    for (;;) {
        if (timeout_ms >= 0) {
            int pr = art_poll_fd_events(fd, POLLIN, timeout_ms, deadline, has_deadline);
            if (pr == 0) return ART_TIMEOUT;
            if (pr < 0) {
                art_set_errno_err(errbuf, errlen, "udp-recv poll", errno);
                return ART_ERR;
            }
        }
        struct sockaddr_storage ss;
        socklen_t slen = sizeof(ss);
        ssize_t got = recvfrom(fd, buf, (size_t)cap, 0, (struct sockaddr *)&ss, &slen);
        if (got >= 0) {
            if (ss.ss_family == AF_INET) {
                struct sockaddr_in *sin = (struct sockaddr_in *)&ss;
                if (peer_buf && peer_cap > 0) inet_ntop(AF_INET, &sin->sin_addr, peer_buf, (socklen_t)peer_cap);
                if (peer_port_out) *peer_port_out = (int32_t)ntohs(sin->sin_port);
            } else if (ss.ss_family == AF_INET6) {
                struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)&ss;
                if (peer_buf && peer_cap > 0) inet_ntop(AF_INET6, &sin6->sin6_addr, peer_buf, (socklen_t)peer_cap);
                if (peer_port_out) *peer_port_out = (int32_t)ntohs(sin6->sin6_port);
            }
            return (int64_t)got;
        }
        if (errno == EINTR) continue;
        if ((errno == EAGAIN || errno == EWOULDBLOCK) && timeout_ms >= 0) {
            if (timeout_ms == 0) return ART_TIMEOUT;
            continue;
        }
        art_set_errno_err(errbuf, errlen, "udp-recv", errno);
        return ART_ERR;
    }
}

int32_t art_sock_close(int32_t fd) {
    if (fd < 0) return 0;
    return close(fd) == 0 ? 0 : -1;
}

int32_t art_sock_local_port(int32_t fd) {
    if (fd < 0) return -1;
    struct sockaddr_storage ss;
    socklen_t slen = sizeof(ss);
    if (getsockname(fd, (struct sockaddr *)&ss, &slen) != 0) return -1;
    if (ss.ss_family == AF_INET) {
        return (int32_t)ntohs(((struct sockaddr_in *)&ss)->sin_port);
    }
    if (ss.ss_family == AF_INET6) {
        return (int32_t)ntohs(((struct sockaddr_in6 *)&ss)->sin6_port);
    }
    return -1;
}

int64_t art_sock_read(int32_t fd, uint8_t *buf, uint64_t cap, int32_t timeout_ms, char *errbuf, uint64_t errlen) {
    if (fd < 0) {
        art_set_err(errbuf, errlen, "socket is closed");
        return ART_ERR;
    }
    if (cap == 0) return 0;
    int has_deadline = (timeout_ms > 0);
    int64_t deadline = has_deadline ? art_now_ms() + timeout_ms : 0;
    for (;;) {
        if (timeout_ms >= 0) {
            int pr = art_poll_fd_events(fd, POLLIN, timeout_ms, deadline, has_deadline);
            if (pr == 0) return ART_TIMEOUT;
            if (pr < 0) {
                art_set_errno_err(errbuf, errlen, "socket read poll", errno);
                return ART_ERR;
            }
        }
        ssize_t got = recv(fd, buf, (size_t)cap, 0);
        if (got >= 0) return (int64_t)got;
        if (errno == EINTR) continue;
        if ((errno == EAGAIN || errno == EWOULDBLOCK) && timeout_ms >= 0) {
            if (timeout_ms == 0) return ART_TIMEOUT;
            continue;
        }
        art_set_errno_err(errbuf, errlen, "socket read", errno);
        return ART_ERR;
    }
}

int64_t art_sock_write(int32_t fd, const uint8_t *buf, uint64_t len, char *errbuf, uint64_t errlen) {
    if (fd < 0) {
        art_set_err(errbuf, errlen, "socket is closed");
        return ART_ERR;
    }
    uint64_t off = 0;
    while (off < len) {
        ssize_t sent = send(fd, buf + off, (size_t)(len - off), MSG_NOSIGNAL);
        if (sent > 0) {
            off += (uint64_t)sent;
            continue;
        }
        if (sent < 0 && errno == EINTR) continue;
        if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            int pr = art_poll_simple(fd, POLLOUT, -1);
            if (pr > 0) continue;
        }
        art_set_errno_err(errbuf, errlen, "socket write", sent < 0 ? errno : EPIPE);
        return ART_ERR;
    }
    return (int64_t)len;
}

int32_t art_sock_listen(int32_t fd) {
    if (fd < 0) return -1;
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int rc;
    do {
        rc = poll(&pfd, 1, 0);
    } while (rc < 0 && errno == EINTR);
    if (rc < 0) return -1;
    if (rc == 0) return 0;
    if (pfd.revents & POLLNVAL) return -1;
    return (pfd.revents & (POLLIN | POLLHUP | POLLERR)) ? 1 : 0;
}

int64_t art_epoll_create(char *errbuf, uint64_t errlen) {
    int epfd = epoll_create1(EPOLL_CLOEXEC);
    if (epfd < 0) {
        art_set_errno_err(errbuf, errlen, "epoll-create", errno);
        return ART_ERR;
    }
    return (int64_t)epfd;
}

int32_t art_epoll_ctl(int32_t epfd, int32_t op, int32_t fd, uint32_t events, uint64_t data, char *errbuf, uint64_t errlen) {
    if (epfd < 0 || fd < 0) {
        art_set_err(errbuf, errlen, "epoll-ctl: invalid descriptor");
        return ART_ERR;
    }
    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = events;
    ev.data.u64 = data;
    if (epoll_ctl(epfd, op, fd, &ev) != 0) {
        art_set_errno_err(errbuf, errlen, "epoll-ctl", errno);
        return ART_ERR;
    }
    return ART_OK;
}

int64_t art_epoll_wait(int32_t epfd, uint64_t *out_pairs, int32_t max_events, int32_t timeout_ms, char *errbuf, uint64_t errlen) {
    if (epfd < 0) {
        art_set_err(errbuf, errlen, "epoll-wait: invalid epoll descriptor");
        return ART_ERR;
    }
    if (max_events <= 0) return 0;
    if (max_events > 1024) max_events = 1024;
    struct epoll_event evs[1024];
    int has_deadline = (timeout_ms > 0);
    int64_t deadline = has_deadline ? art_now_ms() + timeout_ms : 0;
    for (;;) {
        int wait_ms = timeout_ms;
        if (has_deadline) {
            int64_t rem = deadline - art_now_ms();
            if (rem <= 0) return 0;
            wait_ms = rem > 2147483647LL ? 2147483647 : (int)rem;
        }
        int n = epoll_wait(epfd, evs, max_events, wait_ms);
        if (n >= 0) {
            for (int i = 0; i < n; i++) {
                out_pairs[2 * i] = (uint64_t)evs[i].events;
                out_pairs[2 * i + 1] = evs[i].data.u64;
            }
            return (int64_t)n;
        }
        if (errno == EINTR) {
            if (timeout_ms == 0) return 0;
            continue;
        }
        art_set_errno_err(errbuf, errlen, "epoll-wait", errno);
        return ART_ERR;
    }
}

int32_t art_sock_set_nonblock(int32_t fd, int32_t enable, char *errbuf, uint64_t errlen) {
    if (fd < 0) {
        art_set_err(errbuf, errlen, "socket-set-nonblock: invalid descriptor");
        return ART_ERR;
    }
    if (art_set_nonblock(fd, enable ? 1 : 0) != 0) {
        art_set_errno_err(errbuf, errlen, "socket-set-nonblock", errno);
        return ART_ERR;
    }
    return ART_OK;
}

int32_t art_sock_set_nodelay(int32_t fd, int32_t enable, char *errbuf, uint64_t errlen) {
    if (fd < 0) {
        art_set_err(errbuf, errlen, "socket-set-nodelay: invalid descriptor");
        return ART_ERR;
    }
    int v = enable ? 1 : 0;
    if (setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &v, sizeof(v)) != 0) {
        art_set_errno_err(errbuf, errlen, "socket-set-nodelay", errno);
        return ART_ERR;
    }
    return ART_OK;
}

int64_t art_tcp_accept_nb(int32_t listen_fd, int32_t nodelay, char *errbuf, uint64_t errlen) {
    if (listen_fd < 0) {
        art_set_err(errbuf, errlen, "tcp-accept-nb: invalid listen socket");
        return ART_ERR;
    }
    int fl = fcntl(listen_fd, F_GETFL, 0);
    if (fl < 0) {
        art_set_errno_err(errbuf, errlen, "tcp-accept-nb fcntl", errno);
        return ART_ERR;
    }
    if (!(fl & O_NONBLOCK)) {
        art_set_err(errbuf, errlen, "tcp-accept-nb: listen socket must be nonblocking");
        return ART_ERR;
    }
    for (;;) {
        int cfd = accept4(listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (cfd >= 0) {
            if (nodelay) {
                int one = 1;
                (void)setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
            }
            return (int64_t)cfd;
        }
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return ART_TIMEOUT;
        art_set_errno_err(errbuf, errlen, "tcp-accept-nb", errno);
        return ART_ERR;
    }
}

int64_t art_sock_read_nb(int32_t fd, uint8_t *buf, uint64_t cap, char *errbuf, uint64_t errlen) {
    if (fd < 0) {
        art_set_err(errbuf, errlen, "socket-read-nb: socket is closed");
        return ART_ERR;
    }
    if (cap == 0) return 0;
    for (;;) {
        ssize_t got = recv(fd, buf, (size_t)cap, MSG_DONTWAIT);
        if (got >= 0) return (int64_t)got;
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return ART_TIMEOUT;
        art_set_errno_err(errbuf, errlen, "socket-read-nb", errno);
        return ART_ERR;
    }
}

int64_t art_sock_write_nb(int32_t fd, const uint8_t *buf, uint64_t len, char *errbuf, uint64_t errlen) {
    if (fd < 0) {
        art_set_err(errbuf, errlen, "socket-write-nb: socket is closed");
        return ART_ERR;
    }
    if (len == 0) return 0;
    for (;;) {
        ssize_t sent = send(fd, buf, (size_t)len, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (sent >= 0) return (int64_t)sent;
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return ART_TIMEOUT;
        art_set_errno_err(errbuf, errlen, "socket-write-nb", errno);
        return ART_ERR;
    }
}

/* ---------- OpenSSL 3.5.9 custom MSG_NOSIGNAL BIO ---------- */

static CRYPTO_ONCE art_bio_once = CRYPTO_ONCE_STATIC_INIT;
static BIO_METHOD *art_bio_meth = NULL;

static int art_bio_create(BIO *b) {
    art_bio_state *st = (art_bio_state *)calloc(1, sizeof(art_bio_state));
    if (!st) return 0;
    st->fd = -1;
    st->eof = 0;
    BIO_set_data(b, st);
    BIO_set_init(b, 0);
    return 1;
}

static int art_bio_destroy(BIO *b) {
    if (!b) return 0;
    art_bio_state *st = (art_bio_state *)BIO_get_data(b);
    if (st) {
        free(st);
        BIO_set_data(b, NULL);
    }
    return 1;
}

static int art_bio_write(BIO *b, const char *buf, int len) {
    art_bio_state *st = (art_bio_state *)BIO_get_data(b);
    if (!st || st->fd < 0 || !buf || len <= 0) return 0;
    BIO_clear_retry_flags(b);
    ssize_t sent = send(st->fd, buf, (size_t)len, MSG_NOSIGNAL);
    if (sent > 0) return (int)sent;
    if (sent < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
        BIO_set_retry_write(b);
        return -1;
    }
    return -1;
}

static int art_bio_read(BIO *b, char *buf, int len) {
    art_bio_state *st = (art_bio_state *)BIO_get_data(b);
    if (!st || st->fd < 0 || !buf || len <= 0) return 0;
    BIO_clear_retry_flags(b);
    ssize_t got = recv(st->fd, buf, (size_t)len, 0);
    if (got > 0) return (int)got;
    if (got == 0) {
        st->eof = 1;
        return 0;
    }
    if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
        BIO_set_retry_read(b);
        return -1;
    }
    return -1;
}

static long art_bio_ctrl(BIO *b, int cmd, long num, void *ptr) {
    (void)num;
    (void)ptr;
    art_bio_state *st = (art_bio_state *)BIO_get_data(b);
    switch (cmd) {
        case BIO_CTRL_FLUSH:
        case BIO_CTRL_DUP:
            return 1;
        case BIO_CTRL_EOF:
            return st ? st->eof : 1;
        case BIO_CTRL_GET_CLOSE:
            return BIO_NOCLOSE;
        case BIO_CTRL_SET_CLOSE:
            return 1;
        default:
            return 0;
    }
}

static void art_bio_init_once(void) {
    BIO_METHOD *m = BIO_meth_new(BIO_TYPE_SOURCE_SINK, "arterial_sock");
    if (!m) return;
    BIO_meth_set_write(m, art_bio_write);
    BIO_meth_set_read(m, art_bio_read);
    BIO_meth_set_ctrl(m, art_bio_ctrl);
    BIO_meth_set_create(m, art_bio_create);
    BIO_meth_set_destroy(m, art_bio_destroy);
    art_bio_meth = m;
}

static BIO *art_new_sock_bio(int fd) {
    CRYPTO_THREAD_run_once(&art_bio_once, art_bio_init_once);
    if (!art_bio_meth) return NULL;
    BIO *b = BIO_new(art_bio_meth);
    if (!b) return NULL;
    art_bio_state *st = (art_bio_state *)BIO_get_data(b);
    if (!st) {
        BIO_free(b);
        return NULL;
    }
    st->fd = fd;
    st->eof = 0;
    BIO_set_init(b, 1);
    return b;
}

/* ---------- OpenSSL 3.5.9 ALPN helpers ---------- */

static int art_encode_alpn(const char *csv, unsigned char *out, size_t cap, size_t *out_len, char *errbuf, uint64_t errlen) {
    *out_len = 0;
    if (!csv || csv[0] == '\0') return 0;
    size_t pos = 0;
    const char *p = csv;
    while (*p != '\0') {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (*p == '\0') break;
        const char *start = p;
        while (*p != '\0' && *p != ',') p++;
        const char *end = p;
        while (end > start && (end[-1] == ' ' || end[-1] == '\t')) end--;
        size_t n = (size_t)(end - start);
        if (n == 0 || n > 255) {
            art_set_err(errbuf, errlen, "invalid ALPN protocol length");
            return -1;
        }
        if (pos + 1 + n > cap) {
            art_set_err(errbuf, errlen, "ALPN protocol list too long");
            return -1;
        }
        out[pos++] = (unsigned char)n;
        memcpy(out + pos, start, n);
        pos += n;
    }
    *out_len = pos;
    return 0;
}

static int art_alpn_select_cb(SSL *ssl, const unsigned char **out, unsigned char *outlen,
                              const unsigned char *in, unsigned int inlen, void *arg) {
    (void)ssl;
    art_tls_conn *conn = (art_tls_conn *)arg;
    if (!conn || conn->alpn_wire_len == 0) {
        return SSL_TLSEXT_ERR_NOACK;
    }
    unsigned char *sel = NULL;
    unsigned char sellen = 0;
    int rc = SSL_select_next_proto(&sel, &sellen,
                                   conn->alpn_wire, (unsigned int)conn->alpn_wire_len,
                                   in, inlen);
    if (rc == OPENSSL_NPN_NEGOTIATED) {
        *out = sel;
        *outlen = sellen;
        return SSL_TLSEXT_ERR_OK;
    }
    return SSL_TLSEXT_ERR_NOACK;
}

/* ---------- TLS handshake & I/O ---------- */

static int art_tls_handshake(SSL *ssl, int fd, int is_server, int timeout_ms, char *errbuf, uint64_t errlen) {
    int has_deadline = (timeout_ms > 0);
    int64_t deadline = has_deadline ? art_now_ms() + timeout_ms : 0;
    if (timeout_ms >= 0) {
        (void)art_set_nonblock(fd, 1);
    }
    int ok = ART_ERR;
    for (;;) {
        art_clear_ssl_errors();
        int ret = is_server ? SSL_accept(ssl) : SSL_connect(ssl);
        if (ret == 1) {
            ok = ART_OK;
            break;
        }
        int err = SSL_get_error(ssl, ret);
        if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
            short ev = (err == SSL_ERROR_WANT_READ) ? POLLIN : POLLOUT;
            int pr = art_poll_fd_events(fd, ev, timeout_ms, deadline, has_deadline);
            if (pr == 0) {
                ok = ART_TIMEOUT;
                art_set_err(errbuf, errlen, is_server ? "tls-accept timed out" : "tls-connect timed out");
                break;
            }
            if (pr < 0) {
                art_set_errno_err(errbuf, errlen, "tls handshake poll", errno);
                break;
            }
            continue;
        }
        art_set_ssl_err(errbuf, errlen, is_server ? "tls-accept" : "tls-connect", ssl, ret);
        break;
    }
    if (timeout_ms >= 0) {
        (void)art_set_nonblock(fd, 0);
    }
    return ok;
}

uint64_t art_tls_client_open(int32_t fd, const char *sni_host, const char *ca_file,
                             const char *alpn_list, int32_t verify, int32_t timeout_ms,
                             char *errbuf, uint64_t errlen) {
    if (fd < 0) {
        art_set_err(errbuf, errlen, "invalid socket fd for tls-connect");
        return 0;
    }
    art_clear_ssl_errors();
    art_tls_conn *conn = (art_tls_conn *)calloc(1, sizeof(art_tls_conn));
    if (!conn) {
        art_set_err(errbuf, errlen, "out of memory allocating TLS state");
        return 0;
    }
    conn->fd = fd;
    conn->ctx = SSL_CTX_new(TLS_client_method());
    if (!conn->ctx) {
        art_set_ssl_err(errbuf, errlen, "SSL_CTX_new", NULL, 0);
        free(conn);
        return 0;
    }
    SSL_CTX_set_min_proto_version(conn->ctx, TLS1_2_VERSION);
    SSL_CTX_set_max_proto_version(conn->ctx, TLS1_3_VERSION);
    SSL_CTX_set_options(conn->ctx, SSL_OP_IGNORE_UNEXPECTED_EOF);

    if (verify != 0) {
        if (ca_file && ca_file[0] != '\0') {
            if (SSL_CTX_load_verify_locations(conn->ctx, ca_file, NULL) != 1) {
                art_set_ssl_err(errbuf, errlen, "load CA file", NULL, 0);
                SSL_CTX_free(conn->ctx);
                free(conn);
                return 0;
            }
        } else {
            if (SSL_CTX_set_default_verify_paths(conn->ctx) != 1) {
                art_set_ssl_err(errbuf, errlen, "load default CA paths", NULL, 0);
                SSL_CTX_free(conn->ctx);
                free(conn);
                return 0;
            }
        }
        SSL_CTX_set_verify(conn->ctx, SSL_VERIFY_PEER, NULL);
    } else {
        SSL_CTX_set_verify(conn->ctx, SSL_VERIFY_NONE, NULL);
    }

    if (alpn_list && alpn_list[0] != '\0') {
        if (art_encode_alpn(alpn_list, conn->alpn_wire, sizeof(conn->alpn_wire), &conn->alpn_wire_len, errbuf, errlen) != 0) {
            SSL_CTX_free(conn->ctx);
            free(conn);
            return 0;
        }
        if (conn->alpn_wire_len > 0 &&
            SSL_CTX_set_alpn_protos(conn->ctx, conn->alpn_wire, (unsigned int)conn->alpn_wire_len) != 0) {
            art_set_ssl_err(errbuf, errlen, "set ALPN protocols", NULL, 0);
            SSL_CTX_free(conn->ctx);
            free(conn);
            return 0;
        }
    }

    conn->ssl = SSL_new(conn->ctx);
    if (!conn->ssl) {
        art_set_ssl_err(errbuf, errlen, "SSL_new", NULL, 0);
        SSL_CTX_free(conn->ctx);
        free(conn);
        return 0;
    }

    if (sni_host && sni_host[0] != '\0') {
        int is_ip = art_is_ip_literal(sni_host);
        if (!is_ip) {
            if (SSL_set_tlsext_host_name(conn->ssl, sni_host) != 1) {
                art_set_ssl_err(errbuf, errlen, "set SNI hostname", conn->ssl, 0);
                SSL_free(conn->ssl);
                SSL_CTX_free(conn->ctx);
                free(conn);
                return 0;
            }
        }
        if (verify != 0) {
            X509_VERIFY_PARAM *param = SSL_get0_param(conn->ssl);
            X509_VERIFY_PARAM_set_hostflags(param, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
            int vok = is_ip ? X509_VERIFY_PARAM_set1_ip_asc(param, sni_host)
                            : X509_VERIFY_PARAM_set1_host(param, sni_host, 0);
            if (vok != 1) {
                art_set_ssl_err(errbuf, errlen, "set verify host", conn->ssl, 0);
                SSL_free(conn->ssl);
                SSL_CTX_free(conn->ctx);
                free(conn);
                return 0;
            }
        }
    } else if (verify != 0) {
        art_set_err(errbuf, errlen, "tls-connect with verification requires a host");
        SSL_free(conn->ssl);
        SSL_CTX_free(conn->ctx);
        free(conn);
        return 0;
    }

    BIO *bio = art_new_sock_bio(fd);
    if (!bio) {
        art_set_err(errbuf, errlen, "failed to create TLS socket BIO");
        SSL_free(conn->ssl);
        SSL_CTX_free(conn->ctx);
        free(conn);
        return 0;
    }
    SSL_set_bio(conn->ssl, bio, bio);

    int hrc = art_tls_handshake(conn->ssl, fd, 0, timeout_ms, errbuf, errlen);
    if (hrc != ART_OK) {
        SSL_free(conn->ssl);
        SSL_CTX_free(conn->ctx);
        free(conn);
        return 0;
    }
    if (verify != 0) {
        long vr = SSL_get_verify_result(conn->ssl);
        if (vr != X509_V_OK) {
            if (errbuf && errlen > 0) {
                snprintf(errbuf, (size_t)errlen, "tls-connect: certificate verify failed: %s",
                         X509_verify_cert_error_string(vr));
            }
            SSL_free(conn->ssl);
            SSL_CTX_free(conn->ctx);
            free(conn);
            return 0;
        }
    }
    return (uint64_t)(uintptr_t)conn;
}

uint64_t art_tls_server_accept(int32_t fd, const char *cert_file, const char *key_file,
                               const char *alpn_list, int32_t timeout_ms,
                               char *errbuf, uint64_t errlen) {
    if (fd < 0) {
        art_set_err(errbuf, errlen, "invalid socket fd for tls-accept");
        return 0;
    }
    if (!cert_file || cert_file[0] == '\0' || !key_file || key_file[0] == '\0') {
        art_set_err(errbuf, errlen, "tls-accept requires certificate and key files");
        return 0;
    }
    art_clear_ssl_errors();
    art_tls_conn *conn = (art_tls_conn *)calloc(1, sizeof(art_tls_conn));
    if (!conn) {
        art_set_err(errbuf, errlen, "out of memory allocating TLS state");
        return 0;
    }
    conn->fd = fd;
    conn->ctx = SSL_CTX_new(TLS_server_method());
    if (!conn->ctx) {
        art_set_ssl_err(errbuf, errlen, "SSL_CTX_new", NULL, 0);
        free(conn);
        return 0;
    }
    SSL_CTX_set_min_proto_version(conn->ctx, TLS1_2_VERSION);
    SSL_CTX_set_max_proto_version(conn->ctx, TLS1_3_VERSION);
    SSL_CTX_set_options(conn->ctx, SSL_OP_IGNORE_UNEXPECTED_EOF);

    if (SSL_CTX_use_certificate_chain_file(conn->ctx, cert_file) != 1) {
        art_set_ssl_err(errbuf, errlen, "load certificate file", NULL, 0);
        SSL_CTX_free(conn->ctx);
        free(conn);
        return 0;
    }
    if (SSL_CTX_use_PrivateKey_file(conn->ctx, key_file, SSL_FILETYPE_PEM) != 1) {
        art_set_ssl_err(errbuf, errlen, "load private key file", NULL, 0);
        SSL_CTX_free(conn->ctx);
        free(conn);
        return 0;
    }
    if (SSL_CTX_check_private_key(conn->ctx) != 1) {
        art_set_ssl_err(errbuf, errlen, "certificate/key mismatch", NULL, 0);
        SSL_CTX_free(conn->ctx);
        free(conn);
        return 0;
    }
    if (alpn_list && alpn_list[0] != '\0') {
        if (art_encode_alpn(alpn_list, conn->alpn_wire, sizeof(conn->alpn_wire), &conn->alpn_wire_len, errbuf, errlen) != 0) {
            SSL_CTX_free(conn->ctx);
            free(conn);
            return 0;
        }
        if (conn->alpn_wire_len > 0) {
            SSL_CTX_set_alpn_select_cb(conn->ctx, art_alpn_select_cb, conn);
        }
    }

    conn->ssl = SSL_new(conn->ctx);
    if (!conn->ssl) {
        art_set_ssl_err(errbuf, errlen, "SSL_new", NULL, 0);
        SSL_CTX_free(conn->ctx);
        free(conn);
        return 0;
    }
    BIO *bio = art_new_sock_bio(fd);
    if (!bio) {
        art_set_err(errbuf, errlen, "failed to create TLS socket BIO");
        SSL_free(conn->ssl);
        SSL_CTX_free(conn->ctx);
        free(conn);
        return 0;
    }
    SSL_set_bio(conn->ssl, bio, bio);

    int hrc = art_tls_handshake(conn->ssl, fd, 1, timeout_ms, errbuf, errlen);
    if (hrc != ART_OK) {
        SSL_free(conn->ssl);
        SSL_CTX_free(conn->ctx);
        free(conn);
        return 0;
    }
    return (uint64_t)(uintptr_t)conn;
}

int64_t art_tls_read(uint64_t ptr, uint8_t *buf, uint64_t cap, int32_t timeout_ms, char *errbuf, uint64_t errlen) {
    art_tls_conn *conn = (art_tls_conn *)(uintptr_t)ptr;
    if (!conn || !conn->ssl) {
        art_set_err(errbuf, errlen, "TLS stream is closed");
        return ART_ERR;
    }
    if (cap == 0) return 0;
    int chunk = cap > 0x40000000ULL ? 0x40000000 : (int)cap;
    int has_deadline = (timeout_ms > 0);
    int64_t deadline = has_deadline ? art_now_ms() + timeout_ms : 0;
    if (timeout_ms >= 0 && SSL_pending(conn->ssl) == 0) {
        int pr = art_poll_fd_events(conn->fd, POLLIN, timeout_ms, deadline, has_deadline);
        if (pr == 0) return ART_TIMEOUT;
        if (pr < 0) {
            art_set_errno_err(errbuf, errlen, "tls read poll", errno);
            return ART_ERR;
        }
    }
    if (timeout_ms >= 0) (void)art_set_nonblock(conn->fd, 1);
    int64_t out = ART_ERR;
    for (;;) {
        art_clear_ssl_errors();
        int n = SSL_read(conn->ssl, buf, chunk);
        if (n > 0) {
            out = (int64_t)n;
            break;
        }
        int err = SSL_get_error(conn->ssl, n);
        if (err == SSL_ERROR_ZERO_RETURN) {
            out = 0;
            break;
        }
        if (err == SSL_ERROR_SYSCALL && n == 0 && ERR_peek_error() == 0) {
            out = 0;
            break;
        }
        if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
            short ev = (err == SSL_ERROR_WANT_READ) ? POLLIN : POLLOUT;
            int pr = art_poll_fd_events(conn->fd, ev, timeout_ms, deadline, has_deadline);
            if (pr == 0) {
                out = ART_TIMEOUT;
                break;
            }
            if (pr < 0) {
                art_set_errno_err(errbuf, errlen, "tls read poll", errno);
                break;
            }
            continue;
        }
        art_set_ssl_err(errbuf, errlen, "tls read", conn->ssl, n);
        break;
    }
    if (timeout_ms >= 0) (void)art_set_nonblock(conn->fd, 0);
    return out;
}

int64_t art_tls_write(uint64_t ptr, const uint8_t *buf, uint64_t len, char *errbuf, uint64_t errlen) {
    art_tls_conn *conn = (art_tls_conn *)(uintptr_t)ptr;
    if (!conn || !conn->ssl) {
        art_set_err(errbuf, errlen, "TLS stream is closed");
        return ART_ERR;
    }
    uint64_t off = 0;
    while (off < len) {
        uint64_t rem = len - off;
        int chunk = rem > 0x40000000ULL ? 0x40000000 : (int)rem;
        art_clear_ssl_errors();
        int n = SSL_write(conn->ssl, buf + off, chunk);
        if (n > 0) {
            off += (uint64_t)n;
            continue;
        }
        int err = SSL_get_error(conn->ssl, n);
        if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
            short ev = (err == SSL_ERROR_WANT_READ) ? POLLIN : POLLOUT;
            if (art_poll_simple(conn->fd, ev, -1) > 0) continue;
        }
        art_set_ssl_err(errbuf, errlen, "tls write", conn->ssl, n);
        return ART_ERR;
    }
    return (int64_t)len;
}

int32_t art_tls_listen(uint64_t ptr) {
    art_tls_conn *conn = (art_tls_conn *)(uintptr_t)ptr;
    if (!conn || !conn->ssl) return -1;
    if (SSL_pending(conn->ssl) > 0) return 1;
    return art_sock_listen(conn->fd);
}

int32_t art_tls_alpn(uint64_t ptr, char *out, uint64_t cap) {
    if (out && cap > 0) out[0] = '\0';
    art_tls_conn *conn = (art_tls_conn *)(uintptr_t)ptr;
    if (!conn || !conn->ssl || !out || cap == 0) return 0;
    const unsigned char *proto = NULL;
    unsigned int plen = 0;
    SSL_get0_alpn_selected(conn->ssl, &proto, &plen);
    if (!proto || plen == 0) return 0;
    size_t copy = plen < (size_t)(cap - 1) ? plen : (size_t)(cap - 1);
    memcpy(out, proto, copy);
    out[copy] = '\0';
    return (int32_t)copy;
}

int32_t art_tls_version(uint64_t ptr, char *out, uint64_t cap) {
    if (out && cap > 0) out[0] = '\0';
    art_tls_conn *conn = (art_tls_conn *)(uintptr_t)ptr;
    if (!conn || !conn->ssl || !out || cap == 0) return 0;
    const char *v = SSL_get_version(conn->ssl);
    if (!v) return 0;
    return (int32_t)snprintf(out, (size_t)cap, "%s", v);
}

int32_t art_tls_fd(uint64_t ptr) {
    art_tls_conn *conn = (art_tls_conn *)(uintptr_t)ptr;
    if (!conn) return -1;
    return conn->fd;
}

int32_t art_tls_free(uint64_t ptr) {
    art_tls_conn *conn = (art_tls_conn *)(uintptr_t)ptr;
    if (!conn) return 0;
    if (conn->ssl) {
        (void)SSL_shutdown(conn->ssl);
        SSL_free(conn->ssl);
        conn->ssl = NULL;
    }
    if (conn->ctx) {
        SSL_CTX_free(conn->ctx);
        conn->ctx = NULL;
    }
    if (conn->fd >= 0) {
        (void)close(conn->fd);
        conn->fd = -1;
    }
    free(conn);
    return 0;
}

/* ---------- Mutex-protected TLS handle table ---------- */

typedef struct {
    uint64_t handle; /* 0 = empty, UINT64_MAX = tombstone */
    uint64_t ptr;
} art_tls_handle_slot;

static pthread_mutex_t art_tls_tab_mu = PTHREAD_MUTEX_INITIALIZER;
static art_tls_handle_slot *art_tls_tab = NULL;
static size_t art_tls_tab_cap = 0;
static size_t art_tls_tab_used = 0;
static size_t art_tls_tab_fill = 0;
static uint64_t art_tls_next_handle = 1;

static int art_tls_tab_grow_locked(size_t new_cap) {
    art_tls_handle_slot *nt = (art_tls_handle_slot *)calloc(new_cap, sizeof(*nt));
    if (!nt) return -1;
    size_t mask = new_cap - 1;
    for (size_t i = 0; i < art_tls_tab_cap; i++) {
        uint64_t h = art_tls_tab[i].handle;
        if (h != 0 && h != UINT64_MAX) {
            size_t idx = (size_t)((h * 11400714819323198485ULL) >> 32) & mask;
            while (nt[idx].handle != 0) idx = (idx + 1) & mask;
            nt[idx].handle = h;
            nt[idx].ptr = art_tls_tab[i].ptr;
        }
    }
    free(art_tls_tab);
    art_tls_tab = nt;
    art_tls_tab_cap = new_cap;
    art_tls_tab_fill = art_tls_tab_used;
    return 0;
}

uint64_t art_tls_handle_put(uint64_t ptr) {
    if (ptr == 0) return 0;
    pthread_mutex_lock(&art_tls_tab_mu);
    if (art_tls_tab_cap == 0) {
        if (art_tls_tab_grow_locked(64) != 0) {
            pthread_mutex_unlock(&art_tls_tab_mu);
            return 0;
        }
    } else if ((art_tls_tab_fill + 1) * 4 >= art_tls_tab_cap * 3) {
        size_t next_cap = (art_tls_tab_used * 2 >= art_tls_tab_cap) ? art_tls_tab_cap * 2 : art_tls_tab_cap;
        if (art_tls_tab_grow_locked(next_cap) != 0) {
            pthread_mutex_unlock(&art_tls_tab_mu);
            return 0;
        }
    }
    uint64_t h = art_tls_next_handle++;
    if (h == 0 || h == UINT64_MAX) {
        h = 1;
        art_tls_next_handle = 2;
    }
    size_t mask = art_tls_tab_cap - 1;
    size_t idx = (size_t)((h * 11400714819323198485ULL) >> 32) & mask;
    size_t first_tomb = SIZE_MAX;
    while (art_tls_tab[idx].handle != 0) {
        if (art_tls_tab[idx].handle == UINT64_MAX && first_tomb == SIZE_MAX) first_tomb = idx;
        idx = (idx + 1) & mask;
    }
    size_t dst = (first_tomb != SIZE_MAX) ? first_tomb : idx;
    if (art_tls_tab[dst].handle == 0) art_tls_tab_fill++;
    art_tls_tab[dst].handle = h;
    art_tls_tab[dst].ptr = ptr;
    art_tls_tab_used++;
    pthread_mutex_unlock(&art_tls_tab_mu);
    return h;
}

uint64_t art_tls_handle_get(uint64_t handle) {
    if (handle == 0 || handle == UINT64_MAX) return 0;
    pthread_mutex_lock(&art_tls_tab_mu);
    uint64_t out = 0;
    if (art_tls_tab_cap > 0) {
        size_t mask = art_tls_tab_cap - 1;
        size_t idx = (size_t)((handle * 11400714819323198485ULL) >> 32) & mask;
        while (art_tls_tab[idx].handle != 0) {
            if (art_tls_tab[idx].handle == handle) {
                out = art_tls_tab[idx].ptr;
                break;
            }
            idx = (idx + 1) & mask;
        }
    }
    pthread_mutex_unlock(&art_tls_tab_mu);
    return out;
}
uint64_t art_tls_handle_take(uint64_t handle) {
    if (handle == 0 || handle == UINT64_MAX) return 0;
    pthread_mutex_lock(&art_tls_tab_mu);
    uint64_t out = 0;
    if (art_tls_tab_cap > 0) {
        size_t mask = art_tls_tab_cap - 1;
        size_t idx = (size_t)((handle * 11400714819323198485ULL) >> 32) & mask;
        while (art_tls_tab[idx].handle != 0) {
            if (art_tls_tab[idx].handle == handle) {
                out = art_tls_tab[idx].ptr;
                art_tls_tab[idx].handle = UINT64_MAX;
                art_tls_tab[idx].ptr = 0;
                art_tls_tab_used--;
                break;
            }
            idx = (idx + 1) & mask;
        }
    }
    pthread_mutex_unlock(&art_tls_tab_mu);
    return out;
}

/* ---------- Linux io_uring batch reactor (GC-safe pinned off-heap buffers) ---------- */

#define ART_MAX_URINGS 16

typedef struct {
    _Alignas(64) _Atomic int used;
    _Atomic int closing;
    _Atomic uint64_t gen;
    _Atomic int32_t owner_tid;
    int ring_fd;
    void *sq_ptr;
    void *cq_ptr;
    size_t sring_sz;
    size_t cring_sz;
    int single_mmap;
    struct io_uring_sqe *sqes;
    size_t sqes_sz;
    uint32_t *sq_head;
    uint32_t *sq_tail;
    uint32_t *sq_mask;
    uint32_t *sq_array;
    uint32_t *cq_head;
    uint32_t *cq_tail;
    uint32_t *cq_mask;
    struct io_uring_cqe *cqes;
    uint32_t pending;
    uint64_t in_flight;
    int32_t fixed_files;
    uint64_t max_slots;
    uint64_t buf_size;
    uint8_t *bufs;
} art_uring;

static pthread_mutex_t art_uring_mu = PTHREAD_MUTEX_INITIALIZER;
static uint64_t art_uring_next_gen = 1;
static art_uring art_urings[ART_MAX_URINGS];
static _Thread_local int32_t art_self_tid = 0;

static inline int32_t art_uring_self_tid(void) {
    int32_t t = art_self_tid;
    if (__builtin_expect(t == 0, 0)) {
        t = (int32_t)syscall(SYS_gettid);
        art_self_tid = t;
    }
    return t;
}

static int art_sys_io_uring_setup(uint32_t entries, struct io_uring_params *p) {
    return (int)syscall(SYS_io_uring_setup, entries, p);
}

static int art_sys_io_uring_enter(int fd, uint32_t to_submit, uint32_t min_complete, uint32_t flags) {
    return (int)syscall(SYS_io_uring_enter, fd, to_submit, min_complete, flags, NULL, 0);
}

static int art_sys_io_uring_enter_ext(int fd, uint32_t to_submit, uint32_t min_complete, uint32_t flags, const void *arg, size_t argsz) {
    return (int)syscall(SYS_io_uring_enter, fd, to_submit, min_complete, flags, arg, argsz);
}

static int art_sys_io_uring_register(int fd, unsigned int opcode, void *arg, unsigned int nr_args) {
    return (int)syscall(SYS_io_uring_register, fd, opcode, arg, nr_args);
}

// Lock-free single-issuer ownership check. Only art_uring_open/close mutate slot metadata
// under art_uring_mu; every ring op runs strictly on the owning OS thread.
static inline art_uring *art_uring_get_owned(int64_t handle) {
    if (__builtin_expect(handle <= 0, 0)) return NULL;
    int id = (int)(handle & 0xff);
    uint64_t gen = (uint64_t)handle >> 8;
    if (__builtin_expect(id < 0 || id >= ART_MAX_URINGS || gen == 0, 0)) return NULL;
    art_uring *u = &art_urings[id];
    if (__builtin_expect(!atomic_load_explicit(&u->used, memory_order_acquire), 0)) return NULL;
    if (__builtin_expect(atomic_load_explicit(&u->gen, memory_order_acquire) != gen, 0)) return NULL;
    if (__builtin_expect(atomic_load_explicit(&u->closing, memory_order_acquire) != 0, 0)) return NULL;
    if (__builtin_expect(atomic_load_explicit(&u->owner_tid, memory_order_acquire) != art_uring_self_tid(), 0)) return NULL;
    return u;
}

static int art_uring_flush_pending(art_uring *u) {
    while (u->pending > 0) {
        int rc = art_sys_io_uring_enter(u->ring_fd, u->pending, 0, 0);
        if (rc > 0) {
            uint32_t done = (uint32_t)rc;
            u->pending = (done >= u->pending) ? 0 : (u->pending - done);
            continue;
        }
        if (rc < 0 && errno == EINTR) continue;
        return rc;
    }
    return 0;
}

static int art_uring_reserve_sqe(art_uring *u, struct io_uring_sqe **out_sqe, uint32_t *out_idx, uint32_t *out_tail) {
    uint32_t head = atomic_load_explicit((_Atomic uint32_t *)u->sq_head, memory_order_acquire);
    uint32_t tail = *u->sq_tail;
    if (tail - head >= (*u->sq_mask + 1)) {
        if (art_uring_flush_pending(u) < 0) return -1;
        head = atomic_load_explicit((_Atomic uint32_t *)u->sq_head, memory_order_acquire);
        if (tail - head >= (*u->sq_mask + 1)) return -1;
    }
    uint32_t idx = tail & *u->sq_mask;
    struct io_uring_sqe *sqe = &u->sqes[idx];
    memset(sqe, 0, sizeof(*sqe));
    *out_sqe = sqe;
    *out_idx = idx;
    *out_tail = tail;
    return 0;
}

static void art_uring_commit_sqe(art_uring *u, uint32_t idx, uint32_t tail) {
    u->sq_array[idx] = idx;
    atomic_store_explicit((_Atomic uint32_t *)u->sq_tail, tail + 1, memory_order_release);
    u->pending++;
    u->in_flight++;
}

int64_t art_uring_open(int32_t entries, int32_t max_slots, int32_t buf_size, char *errbuf, uint64_t errlen) {
    if (entries <= 0 || entries > 32768 || max_slots <= 0 || max_slots > 65536 || buf_size <= 0 || buf_size > 1048576) {
        art_set_err(errbuf, errlen, "uring-open: invalid ring or buffer dimensions");
        return ART_ERR;
    }
    pthread_mutex_lock(&art_uring_mu);
    int id = -1;
    for (int i = 0; i < ART_MAX_URINGS; i++) {
        if (!atomic_load_explicit(&art_urings[i].used, memory_order_relaxed)) { id = i; break; }
    }
    if (id < 0) {
        pthread_mutex_unlock(&art_uring_mu);
        art_set_err(errbuf, errlen, "uring-open: ring table full");
        return ART_ERR;
    }
    struct io_uring_params p;
    memset(&p, 0, sizeof(p));
    uint32_t cq_entries = (uint32_t)entries * 4;
    if (cq_entries > 32768) cq_entries = 32768;
    p.flags = IORING_SETUP_CQSIZE | IORING_SETUP_COOP_TASKRUN | IORING_SETUP_SINGLE_ISSUER | IORING_SETUP_DEFER_TASKRUN;
    p.cq_entries = cq_entries;
    int rfd = art_sys_io_uring_setup((uint32_t)entries, &p);
    if (rfd < 0) {
        memset(&p, 0, sizeof(p));
        p.flags = IORING_SETUP_CQSIZE;
        p.cq_entries = cq_entries;
        rfd = art_sys_io_uring_setup((uint32_t)entries, &p);
        if (rfd < 0) {
            int e = errno;
            pthread_mutex_unlock(&art_uring_mu);
            art_set_errno_err(errbuf, errlen, "uring-open", e);
            return ART_ERR;
        }
    }
    size_t sring_sz = p.sq_off.array + p.sq_entries * sizeof(uint32_t);
    size_t cring_sz = p.cq_off.cqes + p.cq_entries * sizeof(struct io_uring_cqe);
    int single_mmap = (p.features & IORING_FEAT_SINGLE_MMAP) != 0;
    if (single_mmap) {
        if (cring_sz > sring_sz) sring_sz = cring_sz;
        cring_sz = sring_sz;
    }
    void *sq_ptr = mmap(NULL, sring_sz, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, rfd, IORING_OFF_SQ_RING);
    if (sq_ptr == MAP_FAILED) {
        int e = errno;
        close(rfd);
        pthread_mutex_unlock(&art_uring_mu);
        art_set_errno_err(errbuf, errlen, "uring-open mmap sq", e);
        return ART_ERR;
    }
    void *cq_ptr = single_mmap ? sq_ptr : mmap(NULL, cring_sz, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, rfd, IORING_OFF_CQ_RING);
    if (cq_ptr == MAP_FAILED) {
        int e = errno;
        munmap(sq_ptr, sring_sz);
        close(rfd);
        pthread_mutex_unlock(&art_uring_mu);
        art_set_errno_err(errbuf, errlen, "uring-open mmap cq", e);
        return ART_ERR;
    }
    size_t sqes_sz = (size_t)p.sq_entries * sizeof(struct io_uring_sqe);
    struct io_uring_sqe *sqes = mmap(NULL, sqes_sz, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, rfd, IORING_OFF_SQES);
    if (sqes == MAP_FAILED) {
        int e = errno;
        if (!single_mmap) munmap(cq_ptr, cring_sz);
        munmap(sq_ptr, sring_sz);
        close(rfd);
        pthread_mutex_unlock(&art_uring_mu);
        art_set_errno_err(errbuf, errlen, "uring-open mmap sqes", e);
        return ART_ERR;
    }
    uint8_t *bufs = (uint8_t *)calloc((size_t)max_slots, (size_t)buf_size);
    if (!bufs) {
        munmap(sqes, sqes_sz);
        if (!single_mmap) munmap(cq_ptr, cring_sz);
        munmap(sq_ptr, sring_sz);
        close(rfd);
        pthread_mutex_unlock(&art_uring_mu);
        art_set_err(errbuf, errlen, "uring-open: out of memory allocating slot buffers");
        return ART_ERR;
    }
    art_uring *u = &art_urings[id];
    uint64_t gen = art_uring_next_gen++;
    if (gen == 0 || gen > ((1ULL << 50) - 1)) {
        art_uring_next_gen = 1;
        gen = art_uring_next_gen++;
    }
    u->ring_fd = rfd;
    u->sq_ptr = sq_ptr;
    u->cq_ptr = cq_ptr;
    u->sring_sz = sring_sz;
    u->cring_sz = cring_sz;
    u->single_mmap = single_mmap;
    u->sqes = sqes;
    u->sqes_sz = sqes_sz;
    u->sq_head = (uint32_t *)((char *)sq_ptr + p.sq_off.head);
    u->sq_tail = (uint32_t *)((char *)sq_ptr + p.sq_off.tail);
    u->sq_mask = (uint32_t *)((char *)sq_ptr + p.sq_off.ring_mask);
    u->sq_array = (uint32_t *)((char *)sq_ptr + p.sq_off.array);
    u->cq_head = (uint32_t *)((char *)cq_ptr + p.cq_off.head);
    u->cq_tail = (uint32_t *)((char *)cq_ptr + p.cq_off.tail);
    u->cq_mask = (uint32_t *)((char *)cq_ptr + p.cq_off.ring_mask);
    u->cqes = (struct io_uring_cqe *)((char *)cq_ptr + p.cq_off.cqes);
    u->pending = 0;
    u->in_flight = 0;
    u->fixed_files = 0;
    u->max_slots = (uint64_t)max_slots;
    u->buf_size = (uint64_t)buf_size;
    u->bufs = bufs;
    atomic_store_explicit(&u->owner_tid, art_uring_self_tid(), memory_order_release);
    atomic_store_explicit(&u->closing, 0, memory_order_release);
    atomic_store_explicit(&u->gen, gen, memory_order_release);
    atomic_store_explicit(&u->used, 1, memory_order_release);
    int64_t handle = (int64_t)((gen << 8) | (uint64_t)id);
    pthread_mutex_unlock(&art_uring_mu);
    return handle;
}

int32_t art_uring_close(int64_t handle, char *errbuf, uint64_t errlen) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u) {
        art_set_err(errbuf, errlen, "uring-close: invalid, stale, or foreign ring handle");
        return ART_ERR;
    }
    atomic_store_explicit(&u->closing, 1, memory_order_release);
    int rfd = u->ring_fd;
    void *sq_ptr = u->sq_ptr;
    void *cq_ptr = u->cq_ptr;
    size_t sring_sz = u->sring_sz;
    size_t cring_sz = u->cring_sz;
    int single_mmap = u->single_mmap;
    struct io_uring_sqe *sqes = u->sqes;
    size_t sqes_sz = u->sqes_sz;
    uint8_t *bufs = u->bufs;
    uint32_t pending = u->pending;
    uint64_t in_flight = u->in_flight;

    // Flush any queued SQEs and synchronously cancel outstanding kernel ops BEFORE unmapping/freeing buffers.
    if (pending > 0) {
        uint32_t rem = pending;
        while (rem > 0) {
            int rc = art_sys_io_uring_enter(rfd, rem, 0, 0);
            if (rc > 0) {
                uint32_t d = (uint32_t)rc;
                rem = (d >= rem) ? 0 : (rem - d);
            } else if (rc < 0 && errno == EINTR) {
                continue;
            } else {
                break;
            }
        }
    }
    if (in_flight > 0) {
        struct io_uring_sync_cancel_reg sc;
        memset(&sc, 0, sizeof(sc));
        sc.flags = IORING_ASYNC_CANCEL_ANY | IORING_ASYNC_CANCEL_ALL;
        sc.timeout.tv_sec = 2;
        sc.timeout.tv_nsec = 0;
        (void)art_sys_io_uring_register(rfd, IORING_REGISTER_SYNC_CANCEL, &sc, 1);
    }
    // Tear down ring fd and mappings before freeing backing slot memory so no kernel op can touch freed buffers.
    munmap(sqes, sqes_sz);
    if (!single_mmap) munmap(cq_ptr, cring_sz);
    munmap(sq_ptr, sring_sz);
    close(rfd);
    free(bufs);

    pthread_mutex_lock(&art_uring_mu);
    u->ring_fd = -1;
    u->sq_ptr = NULL;
    u->cq_ptr = NULL;
    u->sqes = NULL;
    u->bufs = NULL;
    u->pending = 0;
    u->in_flight = 0;
    u->fixed_files = 0;
    atomic_store_explicit(&u->gen, 0, memory_order_release);
    atomic_store_explicit(&u->owner_tid, 0, memory_order_release);
    atomic_store_explicit(&u->closing, 0, memory_order_release);
    atomic_store_explicit(&u->used, 0, memory_order_release);
    pthread_mutex_unlock(&art_uring_mu);
    return ART_OK;
}

int32_t art_uring_ring_fd(int64_t handle, char *errbuf, uint64_t errlen) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u || u->ring_fd < 0) {
        art_set_err(errbuf, errlen, "uring-ring-fd: invalid, stale, or foreign ring handle");
        return ART_ERR;
    }
    return u->ring_fd;
}

int32_t art_uring_buf_put(int64_t handle, int32_t slot, uint64_t offset, const uint8_t *src, uint64_t len, char *errbuf, uint64_t errlen) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u || slot < 0 || (uint64_t)slot >= u->max_slots || offset > u->buf_size || len > u->buf_size - offset) {
        art_set_err(errbuf, errlen, "uring-buf-put: invalid ring, slot, or range");
        return ART_ERR;
    }
    if (len > 0) memcpy(u->bufs + (uint64_t)slot * u->buf_size + offset, src, (size_t)len);
    return ART_OK;
}

int32_t art_uring_buf_get(int64_t handle, int32_t slot, uint64_t offset, uint8_t *dst, uint64_t len, char *errbuf, uint64_t errlen) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u || slot < 0 || (uint64_t)slot >= u->max_slots || offset > u->buf_size || len > u->buf_size - offset) {
        art_set_err(errbuf, errlen, "uring-buf-get: invalid ring, slot, or range");
        return ART_ERR;
    }
    if (len > 0) memcpy(dst, u->bufs + (uint64_t)slot * u->buf_size + offset, (size_t)len);
    return ART_OK;
}

int32_t art_uring_buf_memmove(int64_t handle, int32_t slot, uint64_t dst_off, uint64_t src_off, uint64_t len, char *errbuf, uint64_t errlen) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u || slot < 0 || (uint64_t)slot >= u->max_slots || dst_off > u->buf_size || len > u->buf_size - dst_off || src_off > u->buf_size || len > u->buf_size - src_off) {
        art_set_err(errbuf, errlen, "uring-buf-memmove: invalid ring, slot, or range");
        return ART_ERR;
    }
    if (len > 0) {
        uint8_t *b = u->bufs + (uint64_t)slot * u->buf_size;
        memmove(b + dst_off, b + src_off, (size_t)len);
    }
    return ART_OK;
}

int64_t art_uring_buf_find4(int64_t handle, int32_t slot, uint64_t start, uint64_t end, uint32_t pat, char *errbuf, uint64_t errlen) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u || slot < 0 || (uint64_t)slot >= u->max_slots || end > u->buf_size || start > end) {
        art_set_err(errbuf, errlen, "uring-buf-find4: invalid ring, slot, or range");
        return -2;
    }
    if (end - start < 4) return -1;
    uint8_t b0 = (uint8_t)((pat >> 24) & 0xff);
    uint8_t b1 = (uint8_t)((pat >> 16) & 0xff);
    uint8_t b2 = (uint8_t)((pat >> 8) & 0xff);
    uint8_t b3 = (uint8_t)(pat & 0xff);
    const uint8_t *b = u->bufs + (uint64_t)slot * u->buf_size;
    uint64_t limit = end - 3;
    const uint8_t *p = b + start;
    const uint8_t *stop = b + limit;
    while (p < stop) {
        const uint8_t *hit = (const uint8_t *)memchr(p, b0, (size_t)(stop - p));
        if (!hit) return -1;
        if (hit[1] == b1 && hit[2] == b2 && hit[3] == b3) return (int64_t)((hit - b) + 4);
        p = hit + 1;
    }
    return -1;
}

// Count up to `max_count` non-overlapping occurrences of 4-byte pattern `pat` in [start, end).
// Returns packed ((int64_t)count << 32) | new_cursor, or -2 on invalid arguments.
int64_t art_uring_buf_count4(int64_t handle, int32_t slot, uint64_t start, uint64_t end, uint32_t pat, int32_t max_count, char *errbuf, uint64_t errlen) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u || slot < 0 || (uint64_t)slot >= u->max_slots || end > u->buf_size || start > end || max_count < 0 || max_count > 1048576) {
        art_set_err(errbuf, errlen, "uring-buf-count4: invalid ring, slot, range, or max-count");
        return -2;
    }
    if (max_count == 0 || end - start < 4) return (int64_t)start;
    uint8_t b0 = (uint8_t)((pat >> 24) & 0xff);
    uint8_t b1 = (uint8_t)((pat >> 16) & 0xff);
    uint8_t b2 = (uint8_t)((pat >> 8) & 0xff);
    uint8_t b3 = (uint8_t)(pat & 0xff);
    const uint8_t *b = u->bufs + (uint64_t)slot * u->buf_size;
    const uint8_t *p = b + start;
    const uint8_t *stop = b + (end - 3);
    int64_t cur = (int64_t)start;
    int64_t cnt = 0;
    while (cnt < max_count && p < stop) {
        const uint8_t *hit = (const uint8_t *)memchr(p, b0, (size_t)(stop - p));
        if (!hit) break;
        if (hit[1] == b1 && hit[2] == b2 && hit[3] == b3) {
            cnt++;
            p = hit + 4;
            cur = (int64_t)(p - b);
        } else {
            p = hit + 1;
        }
    }
    return (cnt << 32) | (cur & 0xffffffffLL);
}

int32_t art_uring_prep_accept(int64_t handle, int32_t lfd, uint64_t tag, char *errbuf, uint64_t errlen) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u || lfd < 0) {
        art_set_err(errbuf, errlen, "uring-prep-accept: invalid ring or fd");
        return ART_ERR;
    }
    struct io_uring_sqe *sqe = NULL;
    uint32_t idx = 0, tail = 0;
    if (art_uring_reserve_sqe(u, &sqe, &idx, &tail) != 0) {
        art_set_err(errbuf, errlen, "uring-prep-accept: submission queue full");
        return ART_ERR;
    }
    sqe->opcode = IORING_OP_ACCEPT;
    sqe->fd = lfd;
    sqe->accept_flags = SOCK_NONBLOCK | SOCK_CLOEXEC;
    sqe->user_data = tag;
    art_uring_commit_sqe(u, idx, tail);
    return ART_OK;
}

int32_t art_uring_prep_recv(int64_t handle, int32_t slot, int32_t fd, uint64_t offset, uint64_t len, uint64_t tag, char *errbuf, uint64_t errlen) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u || slot < 0 || (uint64_t)slot >= u->max_slots || fd < 0 || offset > u->buf_size || len > u->buf_size - offset) {
        art_set_err(errbuf, errlen, "uring-prep-recv: invalid ring, slot, fd, or range");
        return ART_ERR;
    }
    struct io_uring_sqe *sqe = NULL;
    uint32_t idx = 0, tail = 0;
    if (art_uring_reserve_sqe(u, &sqe, &idx, &tail) != 0) {
        art_set_err(errbuf, errlen, "uring-prep-recv: submission queue full");
        return ART_ERR;
    }
    sqe->opcode = IORING_OP_RECV;
    sqe->fd = fd;
    if (u->fixed_files > 0) sqe->flags = IOSQE_FIXED_FILE;
    sqe->addr = (uint64_t)(uintptr_t)(u->bufs + (uint64_t)slot * u->buf_size + offset);
    sqe->len = (uint32_t)len;
    sqe->user_data = tag;
    art_uring_commit_sqe(u, idx, tail);
    return ART_OK;
}

int32_t art_uring_prep_send(int64_t handle, int32_t slot, int32_t fd, uint64_t offset, uint64_t len, uint64_t tag, char *errbuf, uint64_t errlen) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u || slot < 0 || (uint64_t)slot >= u->max_slots || fd < 0 || offset > u->buf_size || len > u->buf_size - offset) {
        art_set_err(errbuf, errlen, "uring-prep-send: invalid ring, slot, fd, or range");
        return ART_ERR;
    }
    struct io_uring_sqe *sqe = NULL;
    uint32_t idx = 0, tail = 0;
    if (art_uring_reserve_sqe(u, &sqe, &idx, &tail) != 0) {
        art_set_err(errbuf, errlen, "uring-prep-send: submission queue full");
        return ART_ERR;
    }
    sqe->opcode = IORING_OP_SEND;
    sqe->fd = fd;
    if (u->fixed_files > 0) sqe->flags = IOSQE_FIXED_FILE;
    sqe->addr = (uint64_t)(uintptr_t)(u->bufs + (uint64_t)slot * u->buf_size + offset);
    sqe->len = (uint32_t)len;
    sqe->msg_flags = MSG_NOSIGNAL;
    sqe->user_data = tag;
    art_uring_commit_sqe(u, idx, tail);
    return ART_OK;
}

int32_t art_uring_prep_close(int64_t handle, int32_t fd, uint64_t tag, char *errbuf, uint64_t errlen) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u || fd < 0) {
        art_set_err(errbuf, errlen, "uring-prep-close: invalid ring or fd");
        return ART_ERR;
    }
    if (u->fixed_files > 0 && fd >= u->fixed_files) {
        art_set_err(errbuf, errlen, "uring-prep-close: fixed file index out of range");
        return ART_ERR;
    }
    struct io_uring_sqe *sqe = NULL;
    uint32_t idx = 0, tail = 0;
    if (art_uring_reserve_sqe(u, &sqe, &idx, &tail) != 0) {
        art_set_err(errbuf, errlen, "uring-prep-close: submission queue full");
        return ART_ERR;
    }
    sqe->opcode = IORING_OP_CLOSE;
    if (u->fixed_files > 0) {
        sqe->fd = 0;
        sqe->file_index = (uint32_t)fd + 1;
    } else {
        sqe->fd = fd;
    }
    sqe->user_data = tag;
    art_uring_commit_sqe(u, idx, tail);
    return ART_OK;
}

int64_t art_uring_submit_wait(int64_t handle, uint64_t *out_pairs, int32_t max_cqes, int32_t min_complete, char *errbuf, uint64_t errlen) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u) {
        art_set_err(errbuf, errlen, "uring-submit-wait: invalid, stale, or foreign ring handle");
        return ART_ERR;
    }
    if (max_cqes <= 0) return 0;
    if (max_cqes > 1024) max_cqes = 1024;
    if (min_complete < 0) min_complete = 0;
    int rfd = u->ring_fd;
    uint32_t to_sub = u->pending;

    uint32_t flags = (min_complete > 0) ? IORING_ENTER_GETEVENTS : 0;
    uint32_t submitted = 0;
    if (to_sub > 0 || min_complete > 0) {
        for (;;) {
            int rc = art_sys_io_uring_enter(rfd, to_sub - submitted, (uint32_t)min_complete, flags);
            if (rc >= 0) {
                submitted += (uint32_t)rc;
                if (submitted >= to_sub) break;
                if (min_complete > 0) break;
                continue;
            }
            if (errno == EINTR) {
                if (min_complete > 0) break;
                continue;
            }
            if (errno == EAGAIN) break;
            int e = errno;
            if (submitted > 0) {
                u->pending = (submitted >= u->pending) ? 0 : (u->pending - submitted);
            }
            art_set_errno_err(errbuf, errlen, "uring-submit-wait", e);
            return ART_ERR;
        }
    }
    if (submitted > 0) {
        u->pending = (submitted >= u->pending) ? 0 : (u->pending - submitted);
    }
    uint32_t head = *u->cq_head;
    uint32_t tail = atomic_load_explicit((_Atomic uint32_t *)u->cq_tail, memory_order_acquire);
    uint32_t mask = *u->cq_mask;
    int32_t n = 0;
    while (head != tail && n < max_cqes) {
        struct io_uring_cqe *cqe = &u->cqes[head & mask];
        out_pairs[2 * n] = (uint64_t)(int64_t)cqe->res;
        out_pairs[2 * n + 1] = cqe->user_data;
        head++;
        n++;
    }
    atomic_store_explicit((_Atomic uint32_t *)u->cq_head, head, memory_order_release);
    if ((uint64_t)n <= u->in_flight) u->in_flight -= (uint64_t)n;
    else u->in_flight = 0;
    return (int64_t)n;
}

int32_t art_uring_enable_fixed_files(int64_t handle, int32_t max_files, char *errbuf, uint64_t errlen) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u) {
        art_set_err(errbuf, errlen, "uring-enable-fixed-files: invalid, stale, or foreign ring handle");
        return ART_ERR;
    }
    if (max_files <= 0 || max_files > 65536) {
        art_set_err(errbuf, errlen, "uring-enable-fixed-files: max-files must be in 1..65536");
        return ART_ERR;
    }
    if (u->fixed_files != 0) {
        art_set_err(errbuf, errlen, "uring-enable-fixed-files: fixed files already enabled");
        return ART_ERR;
    }
    if (u->pending != 0 || u->in_flight != 0) {
        art_set_err(errbuf, errlen, "uring-enable-fixed-files: ring must be idle before registering files");
        return ART_ERR;
    }
    struct io_uring_rsrc_register reg;
    memset(&reg, 0, sizeof(reg));
    reg.nr = (uint32_t)max_files;
    reg.flags = IORING_RSRC_REGISTER_SPARSE;
    if (art_sys_io_uring_register(u->ring_fd, IORING_REGISTER_FILES2, &reg, sizeof(reg)) != 0) {
        art_set_errno_err(errbuf, errlen, "uring-enable-fixed-files", errno);
        return ART_ERR;
    }
    u->fixed_files = max_files;
    return ART_OK;
}

// Single-transition batch prep + submit + wait.
// `ops` holds `op_count` 6-tuples of int64: [op, slot, fd, offset, len, tag].
// op: 1=accept (offset=1 enables multishot; direct fixed-file when enabled), 2=recv, 3=send, 4=close.
int64_t art_uring_exec_batch(
    int64_t handle, const int64_t *ops, int32_t op_count,
    uint64_t *out_pairs, uint32_t *out_flags, int32_t max_cqes, int32_t min_complete,
    int32_t timeout_ms, char *errbuf, uint64_t errlen
) {
    art_uring *u = art_uring_get_owned(handle);
    if (!u) {
        art_set_err(errbuf, errlen, "uring-exec-batch: invalid, stale, or foreign ring handle");
        return ART_ERR;
    }
    if (op_count < 0 || op_count > 512) {
        art_set_err(errbuf, errlen, "uring-exec-batch: op-count must be in 0..512");
        return ART_ERR;
    }
    if (max_cqes < 0) max_cqes = 0;
    if (max_cqes > 1024) max_cqes = 1024;
    if (min_complete < 0) min_complete = 0;

    // Validate every op before mutating SQEs so a bad tuple leaves the ring unchanged.
    uint64_t max_slots = u->max_slots;
    uint64_t buf_size = u->buf_size;
    int32_t fixed = u->fixed_files;
    for (int32_t i = 0; i < op_count; i++) {
        const int64_t *t = ops + (size_t)i * 6;
        int64_t op = t[0], slot = t[1], fd = t[2], off = t[3], len = t[4];
        if (op == 1) {
            if (fd < 0) { art_set_err(errbuf, errlen, "uring-exec-batch: accept fd invalid"); return ART_ERR; }
        } else if (op == 2 || op == 3) {
            if (slot < 0 || (uint64_t)slot >= max_slots || fd < 0 || (fixed > 0 && fd >= fixed) ||
                off < 0 || len < 0 || (uint64_t)off > buf_size || (uint64_t)len > buf_size - (uint64_t)off) {
                art_set_err(errbuf, errlen, "uring-exec-batch: recv/send slot, fd, or range invalid");
                return ART_ERR;
            }
        } else if (op == 4) {
            if (fd < 0 || (fixed > 0 && fd >= fixed)) {
                art_set_err(errbuf, errlen, "uring-exec-batch: close fd invalid");
                return ART_ERR;
            }
        } else {
            art_set_err(errbuf, errlen, "uring-exec-batch: unknown op code");
            return ART_ERR;
        }
    }

    if (op_count > 0) {
        uint32_t sq_cap = *u->sq_mask + 1;
        uint32_t head = atomic_load_explicit((_Atomic uint32_t *)u->sq_head, memory_order_acquire);
        uint32_t tail = *u->sq_tail;
        if (tail - head + (uint32_t)op_count > sq_cap) {
            if (art_uring_flush_pending(u) < 0) {
                art_set_errno_err(errbuf, errlen, "uring-exec-batch flush", errno);
                return ART_ERR;
            }
            head = atomic_load_explicit((_Atomic uint32_t *)u->sq_head, memory_order_acquire);
            tail = *u->sq_tail;
            if (tail - head + (uint32_t)op_count > sq_cap) {
                art_set_err(errbuf, errlen, "uring-exec-batch: submission queue full");
                return ART_ERR;
            }
        }
        uint32_t mask = *u->sq_mask;
        uint8_t *bufs = u->bufs;
        for (int32_t i = 0; i < op_count; i++) {
            const int64_t *t = ops + (size_t)i * 6;
            uint32_t idx = tail & mask;
            struct io_uring_sqe *sqe = &u->sqes[idx];
            memset(sqe, 0, sizeof(*sqe));
            int64_t op = t[0];
            if (op == 1) {
                sqe->opcode = IORING_OP_ACCEPT;
                sqe->fd = (int32_t)t[2];
                sqe->accept_flags = (fixed > 0) ? SOCK_NONBLOCK : (SOCK_NONBLOCK | SOCK_CLOEXEC);
                if (t[3] != 0) sqe->ioprio = IORING_ACCEPT_MULTISHOT;
                if (fixed > 0) sqe->file_index = IORING_FILE_INDEX_ALLOC;
            } else if (op == 2) {
                sqe->opcode = IORING_OP_RECV;
                sqe->fd = (int32_t)t[2];
                if (fixed > 0) sqe->flags = IOSQE_FIXED_FILE;
                sqe->addr = (uint64_t)(uintptr_t)(bufs + (uint64_t)t[1] * buf_size + (uint64_t)t[3]);
                sqe->len = (uint32_t)t[4];
            } else if (op == 3) {
                sqe->opcode = IORING_OP_SEND;
                sqe->fd = (int32_t)t[2];
                if (fixed > 0) sqe->flags = IOSQE_FIXED_FILE;
                sqe->addr = (uint64_t)(uintptr_t)(bufs + (uint64_t)t[1] * buf_size + (uint64_t)t[3]);
                sqe->len = (uint32_t)t[4];
                sqe->msg_flags = MSG_NOSIGNAL;
            } else {
                sqe->opcode = IORING_OP_CLOSE;
                if (fixed > 0) {
                    sqe->fd = 0;
                    sqe->file_index = (uint32_t)t[2] + 1;
                } else {
                    sqe->fd = (int32_t)t[2];
                }
            }
            sqe->user_data = (uint64_t)t[5];
            u->sq_array[idx] = idx;
            tail++;
        }
        atomic_store_explicit((_Atomic uint32_t *)u->sq_tail, tail, memory_order_release);
        u->pending += (uint32_t)op_count;
        u->in_flight += (uint64_t)op_count;
    }

    int rfd = u->ring_fd;
    uint32_t to_sub = u->pending;
    uint32_t flags = (min_complete > 0) ? IORING_ENTER_GETEVENTS : 0;
    uint32_t submitted = 0;
    if (to_sub > 0 || min_complete > 0) {
        int use_ext = (min_complete > 0 && timeout_ms >= 0);
        struct __kernel_timespec ts;
        struct io_uring_getevents_arg ext_arg;
        if (use_ext) {
            ts.tv_sec = timeout_ms / 1000;
            ts.tv_nsec = (long long)(timeout_ms % 1000) * 1000000LL;
            memset(&ext_arg, 0, sizeof(ext_arg));
            ext_arg.ts = (uint64_t)(uintptr_t)&ts;
        }
        for (;;) {
            int rc = use_ext
                ? art_sys_io_uring_enter_ext(rfd, to_sub - submitted, (uint32_t)min_complete,
                                             flags | IORING_ENTER_EXT_ARG, &ext_arg, sizeof(ext_arg))
                : art_sys_io_uring_enter(rfd, to_sub - submitted, (uint32_t)min_complete, flags);
            if (rc >= 0) {
                submitted += (uint32_t)rc;
                if (submitted >= to_sub) break;
                if (min_complete > 0) break;
                continue;
            }
            if (errno == EINTR) {
                if (min_complete > 0) break;
                continue;
            }
            if (errno == EAGAIN || (use_ext && errno == ETIME)) break;
            int e = errno;
            {
                uint32_t sq_h = atomic_load_explicit((_Atomic uint32_t *)u->sq_head, memory_order_acquire);
                uint32_t sq_t = atomic_load_explicit((_Atomic uint32_t *)u->sq_tail, memory_order_relaxed);
                u->pending = (uint32_t)(sq_t - sq_h);
            }
            art_set_errno_err(errbuf, errlen, "uring-exec-batch enter", e);
            return ART_ERR;
        }
    }
    {
        uint32_t sq_h = atomic_load_explicit((_Atomic uint32_t *)u->sq_head, memory_order_acquire);
        uint32_t sq_t = atomic_load_explicit((_Atomic uint32_t *)u->sq_tail, memory_order_relaxed);
        u->pending = (uint32_t)(sq_t - sq_h);
    }
    if (max_cqes == 0) return 0;
    uint32_t head = *u->cq_head;
    uint32_t tail = atomic_load_explicit((_Atomic uint32_t *)u->cq_tail, memory_order_acquire);
    uint32_t mask = *u->cq_mask;
    int32_t n = 0;
    uint64_t finished = 0;
    while (head != tail && n < max_cqes) {
        struct io_uring_cqe *cqe = &u->cqes[head & mask];
        out_pairs[2 * n] = (uint64_t)(int64_t)cqe->res;
        out_pairs[2 * n + 1] = cqe->user_data;
        if (out_flags) out_flags[n] = cqe->flags;
        if (!(cqe->flags & IORING_CQE_F_MORE)) finished++;
        head++;
        n++;
    }
    atomic_store_explicit((_Atomic uint32_t *)u->cq_head, head, memory_order_release);
    if (finished <= u->in_flight) u->in_flight -= finished;
    else u->in_flight = 0;
    return (int64_t)n;
}
