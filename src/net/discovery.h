/* LAN discovery (not in the original, which used DirectPlay's session enumeration): a client
 * broadcasts a query on UDP port NET_DISCOVERY_PORT; every server on the network answers with
 * its game port, name, mode, player count and level. POSIX sockets, non-blocking. */
#ifndef CAPMAN_NET_DISCOVERY_H
#define CAPMAN_NET_DISCOVERY_H

#include "net/protocol.h"

#define NET_DISCOVERY_PORT 26501
#define NET_SERVER_NAME_MAX 32

typedef struct ServerInfo {
    char name[NET_SERVER_NAME_MAX];
    uint16_t port;    /* game port */
    uint8_t mode;     /* GameMode */
    uint8_t players, max_players;
    char level[LEVEL_NAME_MAX];
} ServerInfo;

typedef struct FoundServer {
    char address[64]; /* numeric IP of the answer's sender */
    ServerInfo info;
} FoundServer;

typedef struct Discovery Discovery;

/* Server side: answer queries. */
Discovery *discovery_responder(char *err, size_t errlen);
/* Answer the queries received since the last call. */
void discovery_respond(Discovery *d, const ServerInfo *info);

/* Client side. */
Discovery *discovery_finder(char *err, size_t errlen);
/* Broadcast a query (also to this machine). */
void discovery_query(Discovery *d);
/* The next answer, or false when there is none. */
bool discovery_found(Discovery *d, FoundServer *out);

void discovery_close(Discovery *d);

/* The datagrams, exposed for tests. */
size_t discovery_msg_query(uint8_t *buf, size_t cap);
bool discovery_read_query(const uint8_t *buf, size_t len);
size_t discovery_msg_info(uint8_t *buf, size_t cap, const ServerInfo *info);
bool discovery_read_info(const uint8_t *buf, size_t len, ServerInfo *info);

#endif
