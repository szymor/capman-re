/* Network-conditions tests: whole games through the server with clients behind simulated
 * internet paths (net/lagsim.h), on a virtual clock, so every run gives the same results.
 *
 * Each scenario plays a deathmatch for a while with up to three lagged bots and one reference
 * bot on a perfect link, then makes every link perfect for a moment and checks that every
 * client's copy of the level agrees with the reference (nothing desynchronised) and that each
 * got every game event exactly once, level changes included. Along the way
 * it measures, per lagged bot:
 * - input round trip: from sending an input to seeing it used in a snapshot (p50, p95);
 * - the server's handling of the inputs: skipped (trimmed from its jitter buffer), skipped
 *   changes (a skipped input that differed from the next one: a lost turn or shot), missing (never
 *   received), steps starved (no input: the last one held), longest queue;
 * - prediction: inputs where the predicted position matched the server's, and the mean miss;
 * - view holds: rendered frames that ran past the newest snapshot (a visible stall), and the
 *   view delay: how far behind the server the others are drawn (what avoiding holds costs);
 * - traffic up and down in kbit/s, with headers (snapshots are encoded against one the client
 *   acknowledged, so their size depends on what changed);
 * - how late game events arrive against the reference (p50, p99, max), for bots there from the
 *   start: they ride in the snapshots, so a lost packet delays them by a step, not a reliable
 *   retransmission.
 *
 * Usage: test_lag <levels dir> [scenario name]   (prints a table; fails on desync) */
#define _POSIX_C_SOURCE 200809L
#include "net/client.h"
#include "net/lagsim.h"
#include "net/loopback.h"
#include "server/server.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures;

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        if (!(cond)) {                                                                     \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);       \
            g_failures++;                                                                  \
        }                                                                                  \
    } while (0)

#define STEP     (1000000000ull / SIM_HZ)
#define TICK     (1000000ull) /* the loop's resolution: 1 ms */
#define FRAME    (1000000000ull / 60) /* the bots render at 60 Hz */
#define MAX_BOTS 4
#define SAMPLES  (SIM_HZ * 120)

static uint64_t g_now; /* true time; the server and the links run on it */
static uint64_t clock_now(void *ud)
{
    (void)ud;
    return g_now;
}

static uint32_t g_rng = 1;
static int rnd(int n)
{
    g_rng = g_rng * 1103515245u + 12345u;
    return (int)((g_rng >> 16) % (unsigned)n);
}


/* When each live event arrived, by its place in the game's order, per bot (0 = the reference). */
#define EV_TIMES 65536
static uint64_t g_ev_time[8][EV_TIMES];
static uint32_t g_ev_count[8];
static int g_ev_bot = -1;
static uint64_t g_ev_now;
static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}
static void ev_report(int bot)
{
    static uint64_t late[EV_TIMES];
    uint32_t n = g_ev_count[bot];
    if (n > EV_TIMES) n = EV_TIMES;
    if (!n || g_ev_count[bot] != g_ev_count[0]) { printf("        events: %u vs %u\n", g_ev_count[bot], g_ev_count[0]); return; }
    for (uint32_t i = 0; i < n; i++) late[i] = g_ev_time[bot][i] - g_ev_time[0][i];
    qsort(late, n, sizeof late[0], cmp_u64);
    printf("        events (%u) late: p50 %.0f ms, p99 %.0f ms, max %.0f ms\n", n, late[n / 2] / 1e6,
           late[n * 99 / 100] / 1e6, late[n - 1] / 1e6);
}

/* ---- a client's copy of the level ---------------------------------------------------- */

#define MIRROR_LEVELS 64

typedef struct Mirror {
    bool have;
    ViewLevel level;
    uint8_t tiles[LEVEL_H][LEVEL_MAX_W];
    /* live events per level (by level id): each must arrive exactly once, whether in a
     * snapshot or in the level's reliable tail */
    const NetClient *nc;
    uint16_t level_id[MIRROR_LEVELS];
    uint32_t level_start[MIRROR_LEVELS]; /* LevelSync.events_seq: equal for clients there from the start */
    uint32_t live[MIRROR_LEVELS];
} Mirror;

static void on_level(void *ud, const ViewLevel *vl)
{
    Mirror *m = ud;
    m->have = true;
    m->level = *vl;
    memcpy(m->tiles, vl->tiles, sizeof m->tiles);
    int k = m->nc->level_id % MIRROR_LEVELS;
    m->level_id[k] = m->nc->level_id;
    m->level_start[k] = m->nc->events_applied;
    m->live[k] = 0;
}

static void on_events(void *ud, const GameEvent *ev, int n, bool replay)
{
    if (!replay && g_ev_bot >= 0)
        for (int q = 0; q < n; q++) {
            if (g_ev_count[g_ev_bot] < EV_TIMES) g_ev_time[g_ev_bot][g_ev_count[g_ev_bot]] = g_ev_now;
            g_ev_count[g_ev_bot]++;
        }
    Mirror *m = ud;
    if (!replay) m->live[m->nc->level_id % MIRROR_LEVELS] += (uint32_t)n;
    for (int i = 0; i < n; i++) {
        const GameEvent *e = &ev[i];
        if (e->type == EV_CAPSULE_EATEN || e->type == EV_MINE_EXPLODED) m->tiles[e->y][e->x] = TILE_EMPTY;
        if (e->type == EV_MINE_PLACED) m->tiles[e->y][e->x] = TILE_MINE;
    }
}

static const NetClientHandlers HANDLERS = { on_level, on_events };

/* ---- bots ---------------------------------------------------------------------------- */

typedef struct Bot {
    bool used, active;
    NetClient nc;
    NetHost *up, *down; /* the lag wrappers: client end (upload), server end (download) */
    Mirror m;
    double drift;       /* the client's clock runs this much fast (0.001 = 0.1%) */
    uint64_t t0;        /* when it joined (true time) */
    uint64_t next_frame;
    uint8_t held, fire;
    /* input round trips */
    uint64_t sent_at[NC_INPUTS];
    uint32_t last_ack;
    float rtt_ms[SAMPLES];
    int rtts;
    /* prediction */
    float pred_x[NC_INPUTS], pred_y[NC_INPUTS];
    uint32_t pred_seq[NC_INPUTS];
    int predicted, matched;
    double miss_px;
} Bot;

static Bot *g_bots;
static uint64_t bot_clock(const Bot *b) { return b->t0 + (uint64_t)((double)(g_now - b->t0) * (1 + b->drift)); }

static void bot_join(Bot *b, Server *s, const LagProfile *up, const LagProfile *down, uint32_t seed, double drift)
{
    static const char *const NAMES[1] = { "BOT" };
    NetHost *se, *ce;
    CHECK(loopback_create(&se, &ce));
    memset(b, 0, sizeof *b);
    b->used = b->active = true;
    b->drift = drift;
    b->t0 = g_now;
    b->down = lagsim_wrap(se, down, clock_now, NULL, seed * 2 + 1);
    b->up = lagsim_wrap(ce, up, clock_now, NULL, seed * 2 + 2);
    CHECK(server_add_host(s, b->down));
    netclient_init(&b->nc, b->up, 1, NAMES);
    b->m.nc = &b->nc;
}

static void bot_leave(Bot *b)
{
    netclient_close(&b->nc);
    b->active = false;
}

static void check_prediction(Bot *b, const View *v)
{
    if (v->phase != PHASE_PLAYING) return;
    uint32_t q = v->ack_seq;
    int i = (int)(q % NC_INPUTS);
    if (b->pred_seq[i] != q) return;
    b->pred_seq[i] = 0;
    const PlayerMotion *m = &v->players[b->nc.slots[0]].motion;
    b->predicted++;
    double dx = m->spr.x - b->pred_x[i], dy = m->spr.y - b->pred_y[i];
    if (dx == 0 && dy == 0) b->matched++;
    else b->miss_px += sqrt(dx * dx + dy * dy);
}

static void bot_tick(Bot *b)
{
    static const uint8_t DIRS4[4] = { IN_UP, IN_DOWN, IN_LEFT, IN_RIGHT };
    if (!b->active) return;
    uint64_t now = bot_clock(b);
    g_ev_bot = (int)(b - g_bots);
    g_ev_now = g_now;
    netclient_poll(&b->nc, &HANDLERS, &b->m, now);
    g_ev_bot = -1;
    if (b->nc.state != NC_JOINED) return;
    const View *v = netclient_latest(&b->nc);
    if (v && v->ack_seq != b->last_ack) {
        uint32_t q = v->ack_seq;
        if ((int32_t)(q - b->last_ack) > 0 && b->sent_at[q % NC_INPUTS] && b->rtts < SAMPLES)
            b->rtt_ms[b->rtts++] = (float)((double)(g_now - b->sent_at[q % NC_INPUTS]) / 1e6);
        b->last_ack = q;
        check_prediction(b, v);
    }
    uint8_t in = b->held | b->fire;
    uint32_t before = b->nc.seq;
    netclient_input(&b->nc, &in, now);
    if (b->nc.seq != before) { /* a new step's input went out */
        b->sent_at[b->nc.seq % NC_INPUTS] = g_now;
        PlayerMotion m;
        if (netclient_predict(&b->nc, 0, &m)) {
            int i = (int)(b->nc.seq % NC_INPUTS);
            b->pred_x[i] = m.spr.x;
            b->pred_y[i] = m.spr.y;
            b->pred_seq[i] = b->nc.seq;
        }
        /* a player: turns now and then, fires in spells, rarely drops a mine */
        if (rnd(40) == 0) b->held = DIRS4[rnd(4)];
        if (rnd(30) == 0) b->fire = b->fire ? 0 : IN_FIRE;
        b->fire = (uint8_t)((b->fire & IN_FIRE) | (rnd(300) == 0 ? IN_DROP : 0));
    }
    if (v && v->phase != PHASE_PLAYING && rnd(100) == 0) netclient_confirm(&b->nc);
    if (now >= b->next_frame) { /* render */
        netclient_view(&b->nc, now);
        b->next_frame = now + FRAME;
    }
}

/* ---- scenarios ----------------------------------------------------------------------- */

typedef struct Scenario {
    const char *name;
    LagProfile up, down;
    int lagged;           /* lagged bots (plus the reference) */
    LagProfile up1, down1; /* for bot 0 when set (fairness): others get up/down */
    bool special1;
    double drift[3];
    bool rejoin;          /* bot 0 leaves at 20 s, a new bot joins at 25 s */
    bool no_missing;      /* random loss only: C_INPUT's repeats must cover every loss */
    bool clean;           /* a good path: no input skipped, almost none starved */
    bool fair;            /* bot 1's bad path must not touch the others: they stay clean */
    bool jittery;         /* the jitter buffer must cope: few turns or shots lost, few steps short */
    double level_every_s; /* start the next level this often */
} Scenario;

static int cmp_float(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

static float percentile(Bot *b, double p)
{
    if (!b->rtts) return 0;
    qsort(b->rtt_ms, (size_t)b->rtts, sizeof b->rtt_ms[0], cmp_float);
    return b->rtt_ms[(int)(p * (b->rtts - 1))];
}

static void run(const char *levels, const Scenario *sc, double seconds)
{
    ServerConfig cfg = { 0 };
    cfg.opt = (GameOptions){ MODE_DEATHMATCH, false, true, 4 };
    snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", levels);
    cfg.first_level = 1;
    cfg.last_level = 32;
    cfg.seed = 11;
    Server *s = server_create(&cfg);
    static Bot bots[MAX_BOTS + 1];
    memset(bots, 0, sizeof bots);
    g_bots = bots;
    memset(g_ev_count, 0, sizeof g_ev_count);
    const LagProfile perfect = { 0 };
    g_now = 1000000000ull;
    g_rng = 1;

    /* the reference first: it is the host and confirms */
    Bot *ref = &bots[0];
    bot_join(ref, s, &perfect, &perfect, 100, 0);
    for (int i = 1; i <= sc->lagged; i++) {
        bool first = i == 1 && sc->special1;
        bot_join(&bots[i], s, first ? &sc->up1 : &sc->up, first ? &sc->down1 : &sc->down, (uint32_t)i, sc->drift[i - 1]);
    }
    uint64_t end = g_now + (uint64_t)(seconds * 1e9), start = g_now;
    uint64_t leave_at = start + 20000000000ull, join_at = start + 25000000000ull;
    for (; g_now < end; g_now += TICK) {
        if (sc->rejoin && g_now == leave_at) bot_leave(&bots[1]);
        if (sc->rejoin && g_now == join_at) bot_join(&bots[MAX_BOTS], s, &sc->up, &sc->down, 50, 0);
        if (sc->level_every_s > 0 && g_now > start &&
            (g_now - start) % (uint64_t)(sc->level_every_s * 1e9) == 0)
            server_next_level(s); /* the old level's last events must still reach everyone once */
        server_update(s, g_now);
        for (int i = 0; i <= MAX_BOTS; i++) bot_tick(&bots[i]);
    }

    /* stats before the drain */
    ServerClientStats st[MAX_BOTS + 1] = { 0 };
    for (int i = 0; i <= MAX_BOTS; i++)
        if (bots[i].active && bots[i].nc.state == NC_JOINED) server_client_stats(s, bots[i].nc.slots[0], &st[i]);

    /* drain: perfect links for a second, then everyone agrees with the reference */
    for (int i = 1; i <= MAX_BOTS; i++)
        if (bots[i].active) {
            lagsim_set_profile(bots[i].up, &perfect);
            lagsim_set_profile(bots[i].down, &perfect);
        }
    for (uint64_t e = g_now + 3000000000ull; g_now < e; g_now += TICK) {
        server_update(s, g_now);
        for (int i = 0; i <= MAX_BOTS; i++) bot_tick(&bots[i]);
    }
    const View *rv = netclient_latest(&ref->nc);
    printf("\n%s\n", sc->name);
    printf("  bot   rtt p50/p95 ms   up/down kbit/s   skipped (changes)  missing  starved  maxq  predicted  miss px  holds  delay ms\n");
    double secs = seconds;
    for (int i = 0; i <= MAX_BOTS; i++) {
        Bot *b = &bots[i];
        if (!b->used || !b->active) continue;
        CHECK(b->nc.state == NC_JOINED);
        CHECK(b->nc.snapshots_undecodable == 0); /* the server's base is always one the client still has */
        const View *v = netclient_latest(&b->nc);
        CHECK(v && rv && v->frame == rv->frame);
        CHECK(b->m.have && memcmp(&b->m.level, &ref->m.level, sizeof b->m.level) == 0);
        CHECK(memcmp(b->m.tiles, ref->m.tiles, sizeof b->m.tiles) == 0);
        CHECK(b->nc.events_applied == ref->nc.events_applied);
        for (int k = 0; k < MIRROR_LEVELS; k++) /* every level both saw from its start */
            if (b->m.level_start[k] && b->m.level_id[k] == ref->m.level_id[k] &&
                b->m.level_start[k] == ref->m.level_start[k])
                CHECK(b->m.live[k] == ref->m.live[k]);
        if (i > 0 && sc->no_missing) CHECK(st[i].missing == 0);
        if (i > 1 && sc->fair) CHECK(st[i].skipped == 0 && st[i].starved * 100 < st[i].used);
        double holds = b->nc.view_frames ? (double)b->nc.view_holds / b->nc.view_frames : 0;
        double delay = b->nc.view_frames ? b->nc.view_delay_ms / b->nc.view_frames : 0;
        if (i > 0 && sc->jittery && (!sc->fair || i == 1)) {
            CHECK(st[i].skipped_changes <= 2 && st[i].starved * 20 < st[i].used + st[i].starved);
            CHECK(holds < 0.12); /* others drawn smoothly nearly always */
        }
        /* a snapshot every 33 ms (NET_SNAPSHOT_EVERY): others drawn about one interval behind */
        if (i > 0 && (sc->clean || (sc->fair && i > 1))) CHECK(holds < 0.01 && delay < 50);
        if (i > 0 && sc->clean) CHECK(st[i].skipped == 0 && st[i].starved * 100 < st[i].used);
        double alive = i == MAX_BOTS ? secs - 25 : secs;
        const LagStats *us = lagsim_stats(b->up), *ds = lagsim_stats(b->down);
        double steps = st[i].used + st[i].starved;
        printf("  %-4s  %6.0f / %-6.0f  %6.1f / %-7.1f  %5.1f%% (%4u)      %5u   %5.1f%%  %4u  %6.1f%%   %6.2f  %5.1f%%  %6.1f\n",
               i == 0 ? "ref" : i == MAX_BOTS ? "new" : (char[]){ (char)('0' + i), 0 }, percentile(b, 0.5),
               percentile(b, 0.95), us->bytes * 8 / 1000.0 / (alive + 3), ds->bytes * 8 / 1000.0 / (alive + 3),
               steps ? 100.0 * st[i].skipped / steps : 0, st[i].skipped_changes, st[i].missing,
               steps ? 100.0 * st[i].starved / steps : 0, st[i].max_queue,
               b->predicted ? 100.0 * b->matched / b->predicted : 0,
               b->predicted > b->matched ? b->miss_px / (b->predicted - b->matched) : 0,
               b->nc.view_frames ? 100.0 * b->nc.view_holds / b->nc.view_frames : 0,
               b->nc.view_frames ? b->nc.view_delay_ms / b->nc.view_frames : 0);
        if (i > 0) printf("        link up: %u lost, %u queue drops, %u resent, %u stale  down: %u lost, %u queue drops, %u resent, %u stale, max %.0f ms\n",
                          us->lost, us->queue_drops, us->retransmits, us->reorder_drops, ds->lost, ds->queue_drops,
                          ds->retransmits, ds->reorder_drops, ds->max_delay_ms);
        if (i > 0 && i < MAX_BOTS) ev_report(i);
    }
    for (int i = 0; i <= MAX_BOTS; i++)
        if (bots[i].active) netclient_close(&bots[i].nc);
    server_update(s, g_now);
    server_destroy(s);
}


int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: test_lag <levels dir> [scenario]\n");
        return 2;
    }
    const LagProfile broadband = { .delay_ms = 10, .jitter_ms = 1 };
    const LagProfile wifi = { .delay_ms = 30, .jitter_ms = 10, .loss = 0.01, .reorder = 0.001 };
    const LagProfile mobile = { .delay_ms = 75, .jitter_ms = 25, .loss = 0.01, .reorder = 0.002,
                                .burst_every_s = 5, .burst_ms = 150, .burst_loss = 0.6 };
    const LagProfile far = { .delay_ms = 150, .jitter_ms = 5 };
    const LagProfile stalls = { .delay_ms = 20, .jitter_ms = 5, .stall_every_s = 10, .stall_ms = 500 };
    const LagProfile blip = { .delay_ms = 20, .jitter_ms = 3, .blackout_at_s = 20, .blackout_ms = 2000 };
    LagProfile capped = { .delay_ms = 20, .jitter_ms = 3, .kbps = 256.0 / 3 }; /* a 256 kbit/s home upload shared by 3 */
    const Scenario SCENARIOS[] = {
        { .name = "perfect", .lagged = 3, .clean = true },
        { .name = "broadband: 10 ms +-1", .up = broadband, .down = broadband, .lagged = 3, .clean = true },
        { .name = "wifi/dsl: 30 ms +-10, 1% loss", .up = wifi, .down = wifi, .lagged = 3, .no_missing = true,
          .jittery = true },
        { .name = "mobile: 75 ms +-25, 1% loss, 150 ms bursts of 60% loss every 5 s", .up = mobile, .down = mobile, .lagged = 3,
          .jittery = true },
        { .name = "intercontinental: 150 ms one way", .up = far, .down = far, .lagged = 3 },
        { .name = "mobile, a new level every 4 s", .up = mobile, .down = mobile, .lagged = 2, .rejoin = true,
          .level_every_s = 4 },
        { .name = "wifi stalls: 500 ms every 10 s", .up = stalls, .down = stalls, .lagged = 3 },
        { .name = "blip: 2 s of total loss at 20 s", .up = blip, .down = blip, .lagged = 3 },
        { .name = "fairness: bot 1 on mobile, the others on broadband", .up = broadband, .down = broadband, .lagged = 3,
          .up1 = mobile, .down1 = mobile, .special1 = true, .fair = true, .jittery = true },
        { .name = "host upload 256 kbit/s shared by 3 clients", .up = broadband, .down = capped, .lagged = 3 },
        { .name = "clocks: +0.1%, -0.1%, +1%", .up = broadband, .down = broadband, .lagged = 3,
          .drift = { 0.001, -0.001, 0.01 } },
        { .name = "rejoin on mobile: bot 1 leaves at 20 s, another joins at 25 s", .up = mobile, .down = mobile,
          .lagged = 2, .rejoin = true, .jittery = true },
    };
    for (size_t i = 0; i < sizeof SCENARIOS / sizeof SCENARIOS[0]; i++) {
        if (argc > 2 && !strstr(SCENARIOS[i].name, argv[2])) continue;
        run(argv[1], &SCENARIOS[i], 60);
    }
    printf("\n%s (%d failures)\n", g_failures ? "FAILED" : "ok", g_failures);
    return g_failures ? 1 : 0;
}
