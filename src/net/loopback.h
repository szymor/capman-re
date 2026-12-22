/* In-process transport between two threads: a pair of NetHosts joined by two packet queues.
 * The server end has a single peer (0), the client. Either end may be used from its own
 * thread; destroying both ends frees the pair. */
#ifndef CAPMAN_NET_LOOPBACK_H
#define CAPMAN_NET_LOOPBACK_H

#include "net/transport.h"

/* Creates a connected pair. The server end reports NET_CONNECT on its first poll; when one end
 * is destroyed or disconnects, the other reports NET_DISCONNECT. */
bool loopback_create(NetHost **server_end, NetHost **client_end);

#endif
