/* Client end of the protocol: joins a server, sends input, and turns the server's messages
 * into calls to the handlers (level start, events) and a view to draw, interpolated between
 * snapshots so that movement stays smooth at any display rate. Pure C, no SDL. */
#ifndef CAPMAN_NET_CLIENT_H
#define CAPMAN_NET_CLIENT_H

#include "net/protocol.h"
#include "net/transport.h"

#define NC_HISTORY 4 /* snapshots kept for interpolation */

typedef enum NetClientState {
    NC_CONNECTING, /* waiting for S_WELCOME */
    NC_JOINED,
    NC_REJECTED,   /* reason in reject_reason */
    NC_CLOSED,     /* connection lost */
} NetClientState;

typedef struct NetClientHandlers {
    void (*level)(void *ud, const ViewLevel *vl);
    void (*events)(void *ud, const GameEvent *ev, int n, bool replay);
} NetClientHandlers;

typedef struct NetClient {
    NetHost *host;
    NetClientState state;
    char reject_reason[128];
    int n;                              /* local players */
    char names[NET_MAX_LOCAL][NET_NAME_MAX];
    uint8_t slots[NET_MAX_LOCAL];       /* player index of each local player */
    Roster roster;
    bool have_level;
    ViewLevel level;
    uint32_t seq;                       /* last input seq sent */

    View history[NC_HISTORY];           /* ring of the latest snapshots */
    uint64_t arrival[NC_HISTORY];
    int count, latest;
    double offset_ns;                   /* server frame time minus local time, smoothed */
    View out;                           /* the interpolated view */
} NetClient;

/* Takes ownership of host. The hello goes out when the transport reports the connection. */
void netclient_init(NetClient *c, NetHost *host, int n, const char *const names[]);
void netclient_close(NetClient *c);
/* Handle everything received; now_ns is a monotonic clock. */
void netclient_poll(NetClient *c, const NetClientHandlers *h, void *ud, uint64_t now_ns);
void netclient_send_input(NetClient *c, const uint8_t input[]);
void netclient_confirm(NetClient *c);
void netclient_pause(NetClient *c, bool on);
/* The latest snapshot, or NULL before the first one. */
const View *netclient_latest(const NetClient *c);
/* The view to draw at now_ns: one step behind the server, positions interpolated. NULL
 * before the first snapshot. */
const View *netclient_view(NetClient *c, uint64_t now_ns);

#endif
