#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE /* SO_REUSEADDR, SO_BROADCAST on some C libraries */
#include "net/discovery.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static const uint8_t MAGIC_QUERY[4] = { 'C', 'A', 'P', '?' };
static const uint8_t MAGIC_INFO[4] = { 'C', 'A', 'P', '!' };

struct Discovery {
    int fd;
};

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
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        snprintf(err, errlen, "socket: %s", strerror(errno));
        return NULL;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one); /* several servers on one machine */
    if (broadcast) setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_ANY) };
    if (bind(fd, (struct sockaddr *)&a, sizeof a) != 0) {
        snprintf(err, errlen, "cannot bind UDP port %u: %s", port, strerror(errno));
        close(fd);
        return NULL;
    }
    Discovery *d = malloc(sizeof *d);
    if (!d) {
        close(fd);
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
    socklen_t fl = sizeof from;
    ssize_t n;
    while ((n = recvfrom(d->fd, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl)) >= 0) {
        if (discovery_read_query(buf, (size_t)n)) {
            size_t len = discovery_msg_info(out, sizeof out, info);
            if (len) sendto(d->fd, out, len, 0, (struct sockaddr *)&from, fl);
        }
        fl = sizeof from;
    }
}

void discovery_query(Discovery *d)
{
    uint8_t buf[16];
    size_t len = discovery_msg_query(buf, sizeof buf);
    const in_addr_t targets[2] = { htonl(INADDR_BROADCAST), htonl(INADDR_LOOPBACK) };
    for (int i = 0; i < 2; i++) {
        struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(NET_DISCOVERY_PORT), .sin_addr.s_addr = targets[i] };
        sendto(d->fd, buf, len, 0, (struct sockaddr *)&a, sizeof a);
    }
}

bool discovery_found(Discovery *d, FoundServer *out)
{
    uint8_t buf[256];
    struct sockaddr_in from;
    socklen_t fl = sizeof from;
    ssize_t n;
    while ((n = recvfrom(d->fd, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl)) >= 0) {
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
    close(d->fd);
    free(d);
}
