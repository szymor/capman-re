/* Client end of the protocol: joins a server, sends input, and turns the server's messages
 * into calls to the handlers (level start, events) and a view to draw. Other objects are
 * interpolated between snapshots, so that movement stays smooth at any display rate; the
 * client's own players are predicted: their inputs the server has not used yet are replayed
 * from their last known state through the sim's movement code. Pure C, no SDL. */
#ifndef CAPMAN_NET_CLIENT_H
#define CAPMAN_NET_CLIENT_H

#include "net/protocol.h"
#include "net/transport.h"

#define NC_HISTORY 32 /* snapshots kept for interpolation, and as bases for the next ones */
#define NC_INPUTS  64 /* inputs kept for prediction (about 1 s) */
#define NC_LATE    64  /* lateness samples for the view delay: about 1 s, one per 1/60 s */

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
    char password[NET_PASSWORD_MAX]; /* sent in the hello; netclient_set_password */
    uint8_t slots[NET_MAX_LOCAL];       /* player index of each local player */
    Roster roster;
    bool have_level;
    ViewLevel level;
    uint16_t level_id;                  /* LevelSync of the level we have */
    uint32_t events_applied;            /* the last event handed to the handlers */
    uint32_t replay_left;               /* replay events still to come after S_LEVEL */
    uint32_t seq;                       /* last input seq sent: one per simulation step */
    uint64_t next_input_ns;
    uint8_t inputs[NC_INPUTS][NET_MAX_LOCAL]; /* by seq % NC_INPUTS */
    bool predict;
    Game walls;                         /* the level's walls, for prediction */

    View history[NC_HISTORY];           /* ring of the latest snapshots */
    uint64_t arrival[NC_HISTORY];
    int count, latest;
    double offset_ns;                   /* server frame time minus local time, smoothed */
    float late_ns[NC_LATE];             /* how far the newest snapshot lagged, the most per 1/60 s */
    uint32_t late_count;
    float late_max;                     /* the most since the last sample */
    uint64_t late_sample_ns;            /* when the last sample was taken */
    double delay_target, delay_ns;      /* how far behind the server the view is (to be) drawn */
    uint64_t last_view_ns;
    View out;                           /* the interpolated view */
    View incoming;                      /* a snapshot being decoded */
    uint32_t snapshots_undecodable;     /* snapshots whose base we no longer had */
    uint32_t snapshots_waiting;         /* snapshots of a level we did not have yet */
    uint32_t view_frames, view_holds;   /* netclient_view calls; those past the newest snapshot */
    double view_delay_ms;               /* the sum of delay_ns over those calls, in ms */
} NetClient;

/* Takes ownership of host. The hello goes out when the transport reports the connection. */
void netclient_init(NetClient *c, NetHost *host, int n, const char *const names[]);
/* The server's password (capman-server --password), if it has one. Call before it connects. */
void netclient_set_password(NetClient *c, const char *password);
void netclient_close(NetClient *c);
/* Handle everything received; now_ns is a monotonic clock. */
void netclient_poll(NetClient *c, const NetClientHandlers *h, void *ud, uint64_t now_ns);
/* The local players' input now, one per simulation step that has come due; sent every
 * NET_INPUT_EVERY steps over a network, every step over a local link. */
void netclient_input(NetClient *c, const uint8_t input[], uint64_t now_ns);
void netclient_confirm(NetClient *c);
void netclient_start(NetClient *c);
/* Is this client the game host? */
bool netclient_is_host(const NetClient *c);
void netclient_pause(NetClient *c, bool on);
/* The latest snapshot, or NULL before the first one. */
const View *netclient_latest(const NetClient *c);
/* The GamePhase of the level we have, or -1 while no snapshot of it has come: S_LEVEL and the
 * snapshots travel on different channels, so right after a new level the latest snapshot is
 * still of the one before, with that one's phase. */
int netclient_phase(const NetClient *c);
/* The view to draw at now_ns: a little behind the server, so that a snapshot is nearly always
 * there to interpolate towards (see netclient_view in client.c), positions interpolated, the
 * local players predicted. NULL before the first snapshot. */
const View *netclient_view(NetClient *c, uint64_t now_ns);
/* Local player k's state after all inputs sent so far, or false when it is not predicted
 * (not playing, paused, dying). */
bool netclient_predict(const NetClient *c, int k, PlayerMotion *m);

#endif
