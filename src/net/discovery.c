#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE /* SO_REUSEADDR, SO_BROADCAST on some C libraries */
#include "net/discovery.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
typedef int sock_len;
typedef int recv_len;
#define BAD_SOCKET INVALID_SOCKET
#define close_socket closesocket
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
typedef socklen_t sock_len;
typedef ssize_t recv_len;
#define BAD_SOCKET (-1)
#define close_socket close
#endif

static const uint8_t MAGIC_QUERY[4] = { 'C', 'A', 'P', '?' };
static const uint8_t MAGIC_INFO[4] = { 'C', 'A', 'P', '!' };

struct Discovery {
    sock_t fd;
};

static const char *last_error(void)
{
#ifdef _WIN32
    static char buf[32];
    snprintf(buf, sizeof buf, "Winsock error %d", WSAGetLastError());
    return buf;
#else
    return strerror(errno);
#endif
}

/* Winsock needs WSAStartup before any socket call and one WSACleanup for each. */
static bool sockets_up(void)
{
#ifdef _WIN32
    WSADATA wsa;
    return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
#else
    return true;
#endif
}

static void sockets_down(void)
{
#ifdef _WIN32
    WSACleanup();
#endif
}

size_t discovery_msg_query(uint8_t *buf, size_t cap)
{
    Writer w = writer(buf, cap);
    w_bytes(&w, MAGIC_QUERY, 4);
    w_u16(&w, PROTOCOL_VERSION);
    return w.overflow ? 0 : w.len;
}

bool discovery_read_query(const uint8_t *buf, size_t len)
{
    return len == 6 && memcmp(buf, MAGIC_QUERY, 4) == 0 && (buf[4] | buf[5] << 8) == PROTOCOL_VERSION;
}

size_t discovery_msg_info(uint8_t *buf, size_t cap, const ServerInfo *info)
{
    Writer w = writer(buf, cap);
    w_bytes(&w, MAGIC_INFO, 4);
    w_u16(&w, PROTOCOL_VERSION);
    w_u16(&w, info->port);
    w_u8(&w, info->mode);
    w_u8(&w, info->players);
    w_u8(&w, info->max_players);
    w_str(&w, info->name, NET_SERVER_NAME_MAX);
    w_str(&w, info->level, LEVEL_NAME_MAX);
    return w.overflow ? 0 : w.len;
}

bool discovery_read_info(const uint8_t *buf, size_t len, ServerInfo *info)
{
    if (len < 6 || memcmp(buf, MAGIC_INFO, 4) != 0) return false;
    Reader r = reader(buf + 4, len - 4);
    if (r_u16(&r) != PROTOCOL_VERSION) return false; /* a server we could not join */
    memset(info, 0, sizeof *info);
    info->port = r_u16(&r);
    info->mode = r_u8(&r);
    info->players = r_u8(&r);
    info->max_players = r_u8(&r);
    r_str(&r, info->name, NET_SERVER_NAME_MAX);
    r_str(&r, info->level, LEVEL_NAME_MAX);
    return !r.error && r.pos == r.len && info->port != 0 && info->mode <= MODE_EATMATCH;
}

static Discovery *open_socket(uint16_t port, bool broadcast, char *err, size_t errlen)
{
    if (!sockets_up()) {
        snprintf(err, errlen, "cannot start Winsock");
        return NULL;
    }
    sock_t fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd == BAD_SOCKET) {
        snprintf(err, errlen, "socket: %s", last_error());
        sockets_down();
        return NULL;
    }
    int one = 1;
    /* several servers on one machine */
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
    if (broadcast) setsockopt(fd, SOL_SOCKET, SO_BROADCAST, (const char *)&one, sizeof one);
#ifdef _WIN32
    u_long nonblocking = 1;
    ioctlsocket(fd, FIONBIO, &nonblocking);
#else
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
#endif
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_ANY) };
    if (bind(fd, (struct sockaddr *)&a, sizeof a) != 0) {
        snprintf(err, errlen, "cannot bind UDP port %u: %s", port, last_error());
        close_socket(fd);
        sockets_down();
        return NULL;
    }
    Discovery *d = malloc(sizeof *d);
    if (!d) {
        close_socket(fd);
        sockets_down();
        return NULL;
    }
    d->fd = fd;
    return d;
}

Discovery *discovery_responder(char *err, size_t errlen) { return open_socket(NET_DISCOVERY_PORT, false, err, errlen); }

Discovery *discovery_finder(char *err, size_t errlen) { return open_socket(0, true, err, errlen); }

void discovery_respond(Discovery *d, const ServerInfo *info)
{
    uint8_t buf[256], out[256];
    struct sockaddr_in from;
    sock_len fl = sizeof from;
    recv_len n;
    while ((n = recvfrom(d->fd, (char *)buf, sizeof buf, 0, (struct sockaddr *)&from, &fl)) >= 0) {
        if (discovery_read_query(buf, (size_t)n)) {
            size_t len = discovery_msg_info(out, sizeof out, info);
            if (len) sendto(d->fd, (const char *)out, (int)len, 0, (struct sockaddr *)&from, fl);
        }
        fl = sizeof from;
    }
}

void discovery_query(Discovery *d)
{
    uint8_t buf[16];
    size_t len = discovery_msg_query(buf, sizeof buf);
    const uint32_t targets[2] = { htonl(INADDR_BROADCAST), htonl(INADDR_LOOPBACK) };
    for (int i = 0; i < 2; i++) {
        struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(NET_DISCOVERY_PORT), .sin_addr.s_addr = targets[i] };
        sendto(d->fd, (const char *)buf, (int)len, 0, (struct sockaddr *)&a, sizeof a);
    }
}

bool discovery_found(Discovery *d, FoundServer *out)
{
    uint8_t buf[256];
    struct sockaddr_in from;
    sock_len fl = sizeof from;
    recv_len n;
    while ((n = recvfrom(d->fd, (char *)buf, sizeof buf, 0, (struct sockaddr *)&from, &fl)) >= 0) {
        fl = sizeof from;
        if (!discovery_read_info(buf, (size_t)n, &out->info)) continue;
        inet_ntop(AF_INET, &from.sin_addr, out->address, sizeof out->address);
        return true;
    }
    return false;
}

void discovery_close(Discovery *d)
{
    if (!d) return;
    close_socket(d->fd);
    free(d);
    sockets_down();
}
