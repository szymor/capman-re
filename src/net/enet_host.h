/* The ENet transport: UDP with ENet's reliable and unreliable channels. Reliable messages go
 * on channel 0, unreliable ones (input, snapshots) on channel 1, where ENet drops a packet
 * that arrives after a newer one. */
#ifndef CAPMAN_NET_ENET_HOST_H
#define CAPMAN_NET_ENET_HOST_H

#include "net/transport.h"

#define NET_DEFAULT_PORT 26500

/* A server host listening on port (all interfaces) for up to max_peers clients. */
NetHost *enet_server_host(uint16_t port, int max_peers, char *err, size_t errlen);
/* A client host connecting to address (name or IP) and port. NET_CONNECT is reported once the
 * server answers; NET_DISCONNECT if it does not within a few seconds. */
NetHost *enet_client_host(const char *address, uint16_t port, char *err, size_t errlen);
/* "host", "host:port" or "[v6]:port" -> address and port (default_port if none). */
bool net_parse_address(const char *text, char *host, size_t hostlen, uint16_t *port, uint16_t default_port);

#endif
