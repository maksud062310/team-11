/* common.h - small helpers shared by server, worker and client.
 * Owner: Protocol and client.
 *
 * The wire protocol (one line per message, ending in '\n'):
 *   client -> server : submit <timeout> <prio> <command>   | status <id> | cancel <id> | fetch <id>
 *   server -> client : <exit code> <stream 1|2> <length>\n  then <length> bytes to print
 *                      (the length prefix is how the many-line answer to fetch ends)
 *   worker -> server : HELLO <K>                    (first message)
 *                      REPORT <id> <length> <state>\n then <length> bytes of output
 *   server -> worker : RUN <id> <timeout> <command> | CANCEL <id>
 */
#ifndef COMMON_H
#define COMMON_H

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <errno.h>
#include <time.h>
#include <pthread.h>
#include <netdb.h>
#include <sys/socket.h>

/* write all n bytes: one write is not always all of it */
static inline int writeall(int fd, const void *buf, size_t n)
{
    const char *p = buf;
    while (n > 0) {
        ssize_t w = write(fd, p, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        p += w; n -= w;
    }
    return 0;
}

/* printf into a socket, as one write */
static inline int sendf(int fd, const char *fmt, ...)
{
    char buf[8192];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0 || n >= (int)sizeof buf) return -1;
    return writeall(fd, buf, n);
}

/* host + port -> connected TCP socket, or -1 */
static inline int tcp_connect(const char *host, const char *port)
{
    struct addrinfo hints = { .ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM }, *res, *a;
    int fd = -1;
    if (getaddrinfo(host, port, &hints, &res) != 0) return -1;
    for (a = res; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC, 0);
        if (fd >= 0 && connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        if (fd >= 0) close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

/* listening TCP socket on every interface, or -1 */
static inline int tcp_listen(const char *port)
{
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM, .ai_flags = AI_PASSIVE }, *res;
    int fd, one = 1;
    if (getaddrinfo(NULL, port, &hints, &res) != 0) return -1;
    fd = socket(res->ai_family, res->ai_socktype | SOCK_CLOEXEC, 0);
    if (fd >= 0) setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one); /* restart at once */
    if (fd < 0 || bind(fd, res->ai_addr, res->ai_addrlen) < 0 || listen(fd, 64) < 0) {
        if (fd >= 0) close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

/* milliseconds from a steady clock (for timeouts) */
static inline long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

#endif
