/* A network-conditions simulator: a NetHost that wraps another and shapes what it sends, as a
 * bad internet path would. Each end of a connection is wrapped with the profile of its own
 * sending direction (a client's upload, the server's download to that client).
 *
 * The packets keep ENet's guarantees, as enet_host.c uses them (reliable on channel 0,
 * unreliable on channel 1):
 * - Reliable packets are never lost: a lost one is sent again after a retransmission timeout
 *   (RTT plus four times its variation, doubled on each retry), and they arrive in order, so
 *   one late packet holds back those behind it.
 * - Unreliable packets may be lost, a packet split into fragments when any fragment is, and
 *   arrive in order: one older than one already delivered is dropped (ENet sequencing).
 *
 * Not modelled: ENet's own throttling of unreliable packets when the RTT grows, and its
 * disconnect timeout. Those need ENet itself over a shaped network (Linux tc netem).
 *
 * Single-threaded: the wrapped end must be used from one thread, and time comes from the
 * clock given, so tests can run on a virtual clock and give the same results every time. */
#ifndef CAPMAN_NET_LAGSIM_H
#define CAPMAN_NET_LAGSIM_H

#include "net/transport.h"

typedef struct LagProfile {
    double delay_ms;      /* one-way base delay */
    double jitter_ms;     /* extra random delay: exponential with this mean (a long tail).
                             The path is first in, first out: a delayed packet holds back the
                             ones behind it (they bunch up) instead of being overtaken... */
    double reorder;       /* ...except for this share of packets, which may overtake */
    double loss;          /* chance a packet fragment is lost */
    /* bursts of loss: bad spells starting on average every burst_every_s seconds and lasting
     * burst_ms on average (both exponential), during which burst_loss replaces loss */
    double burst_every_s, burst_ms, burst_loss;
    double kbps;          /* bandwidth, 0 for unlimited; counts UDP/IP and ENet headers */
    double queue_ms;      /* drop-tail: a packet that would wait longer than this is lost
                             (default 300 ms) */
    double stall_every_s; /* every this many seconds... */
    double stall_ms;      /* ...nothing leaves for this long (Wi-Fi retries): held, not lost */
    double blackout_at_s; /* from this time on (since the wrapper was made)... */
    double blackout_ms;   /* ...for this long, everything sent is lost */
} LagProfile;

typedef struct LagStats {
    uint32_t packets, lost, queue_drops, retransmits, reorder_drops;
    uint64_t bytes;       /* with headers */
    double max_delay_ms;  /* the longest any delivered packet took */
} LagStats;

typedef uint64_t (*LagClock)(void *ud);

/* Takes ownership of inner. seed makes the randomness repeatable. */
NetHost *lagsim_wrap(NetHost *inner, const LagProfile *profile, LagClock clock, void *clock_ud, uint32_t seed);
/* Change the profile from now on (packets already sent keep their fate). */
void lagsim_set_profile(NetHost *h, const LagProfile *profile);
const LagStats *lagsim_stats(const NetHost *h);

#endif
