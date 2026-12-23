/* Transport interface: carries packets between the server and its clients. Implementations:
 * the in-process loopback (net/loopback.h) and ENet over UDP (net/enet_host.h).
 *
 * A NetHost is one end. A server-side host has any number of peers; a client-side host has
 * one, the server, as peer 0. Packets are delivered whole; reliable ones in order. */
#ifndef CAPMAN_NET_TRANSPORT_H
#define CAPMAN_NET_TRANSPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum NetEventType { NET_NONE, NET_CONNECT, NET_RECEIVE, NET_DISCONNECT } NetEventType;

typedef struct NetEvent {
    NetEventType type;
    int peer;
    const uint8_t *data; /* NET_RECEIVE: valid until the next poll */
    size_t len;
    uint32_t addr;       /* NET_CONNECT: the peer's IPv4 address, host byte order; 0: none (loopback) */
} NetEvent;

typedef struct NetHost NetHost;

typedef struct NetHostOps {
    /* Next event, or false when there is none. */
    bool (*poll)(NetHost *h, NetEvent *ev);
    bool (*send)(NetHost *h, int peer, bool reliable, const void *data, size_t len);
    void (*disconnect)(NetHost *h, int peer);
    void (*destroy)(NetHost *h);
    void (*flush)(NetHost *h); /* send what is queued now; NULL if sends go out at once */
} NetHostOps;

struct NetHost {
    const NetHostOps *ops;
    bool local; /* in the same process (loopback): no bandwidth to save */
};

static inline bool net_poll(NetHost *h, NetEvent *ev) { return h->ops->poll(h, ev); }
static inline bool net_send(NetHost *h, int peer, bool reliable, const void *data, size_t len)
{
    return h->ops->send(h, peer, reliable, data, len);
}
static inline void net_disconnect(NetHost *h, int peer) { h->ops->disconnect(h, peer); }
static inline void net_flush(NetHost *h)
{
    if (h->ops->flush) h->ops->flush(h);
}
static inline void net_destroy(NetHost *h)
{
    if (h) h->ops->destroy(h);
}

#endif
