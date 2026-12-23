#include "net/lagsim.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define HEADER_BYTES  40   /* UDP/IP 28 plus ENet's command and protocol headers */
#define FRAGMENT_SIZE 1200 /* about what fits in one ENet datagram */
#define MAX_PEERS     8

typedef struct Pending {
    struct Pending *next;
    uint64_t due_ns;
    uint64_t order;     /* send order, per peer and kind: unreliable sequencing */
    int peer;
    bool reliable;
    size_t len;
    uint8_t data[];
} Pending;

typedef struct Spell {
    uint64_t from, to;
} Spell;

typedef struct PeerState {
    uint64_t link_free_ns;      /* when the link has sent everything queued */
    uint64_t last_arrival_ns;   /* the path is FIFO: nothing arrives before this */
    uint64_t last_reliable_ns;  /* the due time of the last reliable packet: in order */
    uint64_t unreliable_sent, unreliable_delivered;
    Spell *spells;              /* loss bursts, generated ahead of time as needed */
    int spell_count, spell_cap;
} PeerState;

typedef struct Lag {
    NetHost base;
    NetHost *inner;
    LagProfile p;
    LagClock clock;
    void *clock_ud;
    uint64_t start_ns;
    uint64_t rng;
    Pending *queue; /* sorted by due time */
    PeerState peers[MAX_PEERS];
    LagStats stats;
} Lag;

static const NetHostOps LAG_OPS;

static double uniform(Lag *l)
{
    /* xorshift64* */
    l->rng ^= l->rng >> 12;
    l->rng ^= l->rng << 25;
    l->rng ^= l->rng >> 27;
    return (double)((l->rng * 2685821657736338717ull) >> 11) / 9007199254740992.0;
}

static uint64_t ms_ns(double ms) { return (uint64_t)(ms * 1e6); }

static double exponential(Lag *l, double mean) { return -log(1 - uniform(l)) * mean; }

/* Is t inside a loss burst? Spells are generated in time order, as far as needed. */
static bool in_burst(Lag *l, PeerState *ps, uint64_t t)
{
    if (l->p.burst_every_s <= 0 || l->p.burst_ms <= 0) return false;
    while (ps->spell_count == 0 || ps->spells[ps->spell_count - 1].from <= t) {
        if (ps->spell_count == ps->spell_cap) {
            int cap = ps->spell_cap ? ps->spell_cap * 2 : 64;
            Spell *s = realloc(ps->spells, (size_t)cap * sizeof *s);
            if (!s) return false;
            ps->spells = s;
            ps->spell_cap = cap;
        }
        uint64_t prev = ps->spell_count ? ps->spells[ps->spell_count - 1].to : l->start_ns;
        uint64_t from = prev + ms_ns(exponential(l, l->p.burst_every_s * 1000));
        ps->spells[ps->spell_count++] = (Spell){ from, from + ms_ns(exponential(l, l->p.burst_ms)) };
    }
    int lo = 0, hi = ps->spell_count - 1; /* the last spell starting at or before t */
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (ps->spells[mid].from <= t) lo = mid;
        else hi = mid - 1;
    }
    return ps->spells[lo].from <= t && t < ps->spells[lo].to;
}

static bool lost(Lag *l, PeerState *ps, size_t len, uint64_t t)
{
    double p = in_burst(l, ps, t) ? l->p.burst_loss : l->p.loss;
    if (p <= 0) return false;
    int frags = (int)((len + FRAGMENT_SIZE - 1) / FRAGMENT_SIZE);
    return uniform(l) >= pow(1 - p, frags > 0 ? frags : 1);
}

/* When a packet handed to the link at t leaves it: after those queued before it, and not
 * during a stall. Returns false when the queue is too long (dropped). */
static bool depart(Lag *l, PeerState *ps, uint64_t t, size_t len, uint64_t *out)
{
    uint64_t d = t > ps->link_free_ns ? t : ps->link_free_ns;
    double queue_ms = l->p.queue_ms > 0 ? l->p.queue_ms : 300;
    if (d - t > ms_ns(queue_ms)) return false;
    if (l->p.stall_every_s > 0 && l->p.stall_ms > 0) {
        uint64_t period = ms_ns(l->p.stall_every_s * 1000), since = d - l->start_ns;
        uint64_t phase = since % period, stall = ms_ns(l->p.stall_ms);
        if (since >= period && phase < stall) d += stall - phase;
    }
    if (l->p.kbps > 0) ps->link_free_ns = d + (uint64_t)((len + HEADER_BYTES) * 8.0 / l->p.kbps * 1e6);
    *out = d;
    return true;
}

static bool blacked_out(const Lag *l, uint64_t t)
{
    if (l->p.blackout_ms <= 0) return false;
    uint64_t a = l->start_ns + ms_ns(l->p.blackout_at_s * 1000);
    return t >= a && t < a + ms_ns(l->p.blackout_ms);
}

/* When one attempt that leaves the link at d arrives. A packet does not overtake the ones
 * that left before it; a retransmission, which leaves later (now + its timeout), does not hold
 * back the packets sent in the meantime either, so it leaves the path's order alone. */
static uint64_t arrive(Lag *l, PeerState *ps, uint64_t d, bool later)
{
    double j = l->p.jitter_ms > 0 ? exponential(l, l->p.jitter_ms) : 0;
    uint64_t a = d + ms_ns(l->p.delay_ms + j);
    if (l->p.reorder > 0 && uniform(l) < l->p.reorder) return a; /* may overtake */
    if (a < ps->last_arrival_ns) a = ps->last_arrival_ns;
    if (!later) ps->last_arrival_ns = a;
    return a;
}

static void insert(Lag *l, Pending *pk)
{
    Pending **at = &l->queue;
    while (*at && (*at)->due_ns <= pk->due_ns) at = &(*at)->next;
    pk->next = *at;
    *at = pk;
}

static void release(Lag *l)
{
    uint64_t now = l->clock(l->clock_ud);
    bool sent = false;
    while (l->queue && l->queue->due_ns <= now) {
        Pending *pk = l->queue;
        l->queue = pk->next;
        PeerState *ps = &l->peers[pk->peer];
        if (!pk->reliable) {
            if (pk->order < ps->unreliable_delivered) { /* older than one delivered: dropped */
                l->stats.reorder_drops++;
                free(pk);
                continue;
            }
            ps->unreliable_delivered = pk->order + 1;
        }
        l->inner->ops->send(l->inner, pk->peer, pk->reliable, pk->data, pk->len);
        sent = true;
        free(pk);
    }
    if (sent) net_flush(l->inner);
}

static bool lag_send(NetHost *h, int peer, bool reliable, const void *data, size_t len)
{
    Lag *l = (Lag *)h;
    if (peer < 0 || peer >= MAX_PEERS) return l->inner->ops->send(l->inner, peer, reliable, data, len);
    PeerState *ps = &l->peers[peer];
    uint64_t now = l->clock(l->clock_ud);
    l->stats.packets++;
    l->stats.bytes += len + HEADER_BYTES;
    uint64_t order = reliable ? 0 : ps->unreliable_sent++;
    uint64_t due = 0;
    if (reliable) {
        /* attempts until one gets through; the sender waits a retransmission timeout before
         * each new attempt, doubling it each time */
        double rtt = 2 * l->p.delay_ms + 2 * l->p.jitter_ms, var = 2 * l->p.jitter_ms;
        uint64_t rto = ms_ns(rtt + 4 * var > 10 ? rtt + 4 * var : 10), t = now;
        for (int attempt = 0;; attempt++) {
            uint64_t d;
            bool ok = depart(l, ps, t, len, &d);
            if (ok && !blacked_out(l, d) && !lost(l, ps, len, d)) {
                due = arrive(l, ps, d, attempt > 0);
                break;
            }
            if (!ok) l->stats.queue_drops++;
            l->stats.retransmits++;
            t += rto;
            if (rto < ms_ns(30000)) rto *= 2;
            if (attempt > 40) return false; /* ENet would have disconnected long ago */
        }
        if (due < ps->last_reliable_ns) due = ps->last_reliable_ns; /* in order */
        ps->last_reliable_ns = due;
    } else {
        uint64_t d;
        if (!depart(l, ps, now, len, &d)) {
            l->stats.queue_drops++;
            return true;
        }
        if (blacked_out(l, d) || lost(l, ps, len, d)) {
            l->stats.lost++;
            return true;
        }
        due = arrive(l, ps, d, false);
    }
    double took = (double)(due - now) / 1e6;
    if (took > l->stats.max_delay_ms) l->stats.max_delay_ms = took;
    Pending *pk = malloc(sizeof *pk + len);
    if (!pk) return false;
    *pk = (Pending){ NULL, due, order, peer, reliable, len };
    memcpy(pk->data, data, len);
    insert(l, pk);
    release(l);
    return true;
}

static bool lag_poll(NetHost *h, NetEvent *ev)
{
    Lag *l = (Lag *)h;
    release(l);
    return l->inner->ops->poll(l->inner, ev);
}

static void lag_flush(NetHost *h) { release((Lag *)h); }

static void lag_disconnect(NetHost *h, int peer)
{
    Lag *l = (Lag *)h;
    l->inner->ops->disconnect(l->inner, peer);
}

static void lag_destroy(NetHost *h)
{
    Lag *l = (Lag *)h;
    for (Pending *p = l->queue, *n; p; p = n) {
        n = p->next;
        free(p);
    }
    for (int i = 0; i < MAX_PEERS; i++) free(l->peers[i].spells);
    net_destroy(l->inner);
    free(l);
}

static const NetHostOps LAG_OPS = { lag_poll, lag_send, lag_disconnect, lag_destroy, lag_flush };

NetHost *lagsim_wrap(NetHost *inner, const LagProfile *profile, LagClock clock, void *clock_ud, uint32_t seed)
{
    Lag *l = calloc(1, sizeof *l);
    if (!l) {
        net_destroy(inner);
        return NULL;
    }
    l->base.ops = &LAG_OPS;
    l->inner = inner;
    l->p = *profile;
    l->clock = clock;
    l->clock_ud = clock_ud;
    l->start_ns = clock(clock_ud);
    l->rng = 0x9e3779b97f4a7c15ull ^ ((uint64_t)seed * 0xbf58476d1ce4e5b9ull);
    if (!l->rng) l->rng = 1;
    return &l->base;
}

void lagsim_set_profile(NetHost *h, const LagProfile *profile)
{
    Lag *l = (Lag *)h;
    uint64_t now = l->clock(l->clock_ud);
    l->p = *profile;
    l->start_ns = now; /* stalls, blackouts and bursts count from now */
    for (int i = 0; i < MAX_PEERS; i++) {
        free(l->peers[i].spells);
        l->peers[i].spells = NULL;
        l->peers[i].spell_count = l->peers[i].spell_cap = 0;
    }
}

const LagStats *lagsim_stats(const NetHost *h) { return &((const Lag *)h)->stats; }
