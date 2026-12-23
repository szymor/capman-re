#include "net/enet_host.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef CAPMAN_HAVE_ENET
#include <enet/enet.h>

#define CHANNELS     2
#define CONNECT_MS   5000

typedef struct EnetHost {
    NetHost base;
    ENetHost *host;
    bool client;
    ENetPeer *server;    /* client side */
    ENetPacket *current; /* handed out by the last poll */
    enet_uint32 connect_start; /* client side, until connected */
    bool connected;
} EnetHost;

static int g_users; /* enet_initialize is global */

static bool enet_up(char *err, size_t errlen)
{
    if (g_users == 0 && enet_initialize() != 0) {
        snprintf(err, errlen, "cannot initialise ENet");
        return false;
    }
    g_users++;
    return true;
}

static void enet_down(void)
{
    if (--g_users == 0) enet_deinitialize();
}

static int peer_index(const EnetHost *e, const ENetPeer *p) { return e->client ? 0 : (int)(p - e->host->peers); }

static ENetPeer *peer_at(EnetHost *e, int peer)
{
    if (e->client) return peer == 0 ? e->server : NULL;
    if (peer < 0 || (size_t)peer >= e->host->peerCount) return NULL;
    return &e->host->peers[peer];
}

static bool eh_poll(NetHost *h, NetEvent *ev)
{
    EnetHost *e = (EnetHost *)h;
    if (e->current) {
        enet_packet_destroy(e->current);
        e->current = NULL;
    }
    memset(ev, 0, sizeof *ev);
    if (!e->host) return false;
    ENetEvent ee;
    while (enet_host_service(e->host, &ee, 0) > 0) {
        ev->peer = peer_index(e, ee.peer);
        switch (ee.type) {
        case ENET_EVENT_TYPE_CONNECT:
            e->connected = true;
            ev->type = NET_CONNECT;
            ev->addr = ENET_NET_TO_HOST_32(ee.peer->address.host);
            return true;
        case ENET_EVENT_TYPE_DISCONNECT:
            ev->type = NET_DISCONNECT;
            if (e->client) e->server = NULL;
            return true;
        case ENET_EVENT_TYPE_RECEIVE:
            e->current = ee.packet;
            ev->type = NET_RECEIVE;
            ev->data = ee.packet->data;
            ev->len = ee.packet->dataLength;
            return true;
        default: break;
        }
    }
    /* ENet looks at the timeout only when it resends, seconds late: give up on time */
    if (e->client && e->server && !e->connected && enet_time_get() - e->connect_start >= CONNECT_MS) {
        enet_peer_reset(e->server);
        e->server = NULL;
        ev->type = NET_DISCONNECT;
        ev->peer = 0;
        return true;
    }
    return false;
}

static bool eh_send(NetHost *h, int peer, bool reliable, const void *data, size_t len)
{
    EnetHost *e = (EnetHost *)h;
    ENetPeer *p = peer_at(e, peer);
    if (!p || p->state != ENET_PEER_STATE_CONNECTED) return false;
    ENetPacket *pk = enet_packet_create(data, len, reliable ? ENET_PACKET_FLAG_RELIABLE : ENET_PACKET_FLAG_UNRELIABLE_FRAGMENT);
    if (!pk) return false;
    if (enet_peer_send(p, reliable ? 0 : 1, pk) != 0) {
        enet_packet_destroy(pk);
        return false;
    }
    return true;
}

static void eh_flush(NetHost *h)
{
    EnetHost *e = (EnetHost *)h;
    if (e->host) enet_host_flush(e->host);
}

/* Queued reliable packets (a reject) still go out before the disconnect. */
static void eh_disconnect(NetHost *h, int peer)
{
    EnetHost *e = (EnetHost *)h;
    ENetPeer *p = peer_at(e, peer);
    if (!p) return;
    enet_peer_disconnect_later(p, 0);
    enet_host_flush(e->host);
}

static void eh_destroy(NetHost *h)
{
    EnetHost *e = (EnetHost *)h;
    if (e->current) enet_packet_destroy(e->current);
    if (e->host) {
        /* tell connected peers, so they do not wait for a timeout */
        for (size_t i = 0; i < e->host->peerCount; i++)
            if (e->host->peers[i].state == ENET_PEER_STATE_CONNECTED) enet_peer_disconnect_now(&e->host->peers[i], 0);
        enet_host_destroy(e->host);
    }
    free(e);
    enet_down();
}

static const NetHostOps ENET_OPS = { eh_poll, eh_send, eh_disconnect, eh_destroy, eh_flush };

NetHost *enet_server_host(uint16_t port, int max_peers, char *err, size_t errlen)
{
    if (!enet_up(err, errlen)) return NULL;
    EnetHost *e = calloc(1, sizeof *e);
    ENetAddress addr = { .host = ENET_HOST_ANY, .port = port };
    if (e) e->host = enet_host_create(&addr, (size_t)max_peers, CHANNELS, 0, 0);
    if (!e || !e->host) {
        snprintf(err, errlen, "cannot listen on UDP port %u (in use?)", port);
        free(e);
        enet_down();
        return NULL;
    }
    e->base.ops = &ENET_OPS;
    return &e->base;
}

NetHost *enet_client_host(const char *address, uint16_t port, char *err, size_t errlen)
{
    if (!enet_up(err, errlen)) return NULL;
    EnetHost *e = calloc(1, sizeof *e);
    ENetAddress addr = { .port = port };
    if (!e || enet_address_set_host(&addr, address) != 0) {
        snprintf(err, errlen, "unknown host %s", address);
        free(e);
        enet_down();
        return NULL;
    }
    e->client = true;
    e->host = enet_host_create(NULL, 1, CHANNELS, 0, 0);
    if (e->host) e->server = enet_host_connect(e->host, &addr, CHANNELS, 0);
    if (!e->host || !e->server) {
        snprintf(err, errlen, "cannot create a UDP socket");
        if (e->host) enet_host_destroy(e->host);
        free(e);
        enet_down();
        return NULL;
    }
    enet_peer_timeout(e->server, 0, CONNECT_MS, CONNECT_MS);
    e->connect_start = enet_time_get();
    e->base.ops = &ENET_OPS;
    return &e->base;
}

#else /* built without ENet: no network games */

#define NO_ENET "this build has no network play (built without ENet)"

NetHost *enet_server_host(uint16_t port, int max_peers, char *err, size_t errlen)
{
    (void)port, (void)max_peers;
    snprintf(err, errlen, NO_ENET);
    return NULL;
}

NetHost *enet_client_host(const char *address, uint16_t port, char *err, size_t errlen)
{
    (void)address, (void)port;
    snprintf(err, errlen, NO_ENET);
    return NULL;
}

#endif

bool net_parse_address(const char *text, char *host, size_t hostlen, uint16_t *port, uint16_t default_port)
{
    while (*text == ' ') text++;
    const char *colon = NULL, *end;
    if (*text == '[') { /* [v6]:port */
        end = strchr(text, ']');
        if (!end) return false;
        text++;
        if (end[1] == ':') colon = end + 1;
        else if (end[1]) return false;
    } else {
        colon = strrchr(text, ':');
        if (colon && strchr(text, ':') != colon) colon = NULL; /* bare IPv6 */
        end = colon ? colon : text + strlen(text);
    }
    while (end > text && end[-1] == ' ') end--;
    size_t n = (size_t)(end - text);
    if (n == 0 || n >= hostlen) return false;
    memcpy(host, text, n);
    host[n] = 0;
    *port = default_port;
    if (colon) {
        char *stop;
        long v = strtol(colon + 1, &stop, 10);
        while (*stop == ' ') stop++;
        if (*stop || v < 1 || v > 65535) return false;
        *port = (uint16_t)v;
    }
    return true;
}
