/* Protocol and server tests: message round trips, malformed packets, whole games played
 * through the server over the loopback transport (including a client joining mid-level),
 * client prediction against the server, and games over ENet with LAN discovery.
 * Usage: test_net <levels dir> */
#define _POSIX_C_SOURCE 200809L
#include "net/client.h"
#include "net/enet_host.h"
#include "net/loopback.h"
#include "server/banlist.h"
#include "server/server.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int g_failures;

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        if (!(cond)) {                                                                     \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);       \
            g_failures++;                                                                  \
        }                                                                                  \
    } while (0)

static uint8_t buf[NET_PACKET_MAX];
static View v1, v2;
static uint32_t rng = 1;
static int rnd(int n)
{
    rng = rng * 1103515245u + 12345u;
    return (int)((rng >> 16) % (unsigned)n);
}

static void test_round_trips(void)
{
    /* snapshot */
    memset(&v1, 0, sizeof v1);
    v1.frame = 123456;
    v1.ack_seq = 99;
    v1.phase = PHASE_PLAYING;
    v1.flags = VIEW_PAUSED;
    v1.shake_x = -5;
    v1.shake_y = 4;
    v1.players[0] = (ViewPlayer){ .present = true, .weapon = WEAPON_SHOTGUN, .special = BONUS_NUKE, .health = 150,
                                  .lives = 3, .score = 123456 };
    v1.players[2] = (ViewPlayer){ .present = true, .weapon = WEAPON_PISTOL, .health = -1, .lives = -2, .score = -3 };
    for (int i = 0; i < SIM_MAX_PLAYERS; i += 2) {
        PlayerMotion *m = &v1.players[i].motion;
        sprite_init(&m->spr, SK_PLAYER, SHEET_PLAYER);
        m->spr.x = 300.25f + (float)i;
        m->spr.y = -12.5f;
        m->spr.speed = 180;
        m->spr.dir = 16;
        m->spr.anim = 9;
        m->spr.frame = 3;
        m->spr.anim_time = 3.75f;
        m->spr.finished = true;
        m->spr.src_dy = 192;
        m->wish_dir = 1;
        m->base_speed = 100;
        m->hurt = i == 2;
        m->blinking = i == 0;
    }
    v1.bonus[1] = BONUS_SPEED;
    v1.sprite_count = VIEW_MAX_SPRITES;
    for (int i = 0; i < v1.sprite_count; i++)
        v1.sprites[i] = (ViewSprite){ (uint16_t)i, (uint8_t)rnd(SHEET_COUNT), (uint8_t)rnd(2), (uint16_t)rnd(800),
                                      (uint16_t)rnd(800), 24, 24, (int16_t)(rnd(2000) - 1000), (int16_t)rnd(700) };
    v1.level_id = 513;
    static GameEvent sev[3] = { { EV_SOUND, SND_EAT, 0, 0 }, { EV_CAPSULE_EATEN, 0, 5, 6 }, { EV_MINE_PLACED, 1, -3, 600 } };
    static GameEvent sev2[NET_SNAPSHOT_EVENTS];
    SnapshotEvents se = { 70000, 3, sev }, se2 = { 0, 0, sev2 };
    size_t len = msg_snapshot(buf, sizeof buf, &v1, NULL, &se);
    CHECK(len > 0 && buf[0] == S_SNAPSHOT);
    uint32_t base_frame = 1;
    uint16_t level_id = 0;
    CHECK(snapshot_peek(buf, len, &level_id, &base_frame) && base_frame == 0 && level_id == 513);
    Reader r = reader(buf + 1, len - 1);
    CHECK(read_snapshot(&r, &v2, NULL, &se2));
    CHECK(v2.level_id == 513 && se2.n == 3 && se2.first_seq == 70000 && memcmp(sev, sev2, sizeof sev) == 0);
    CHECK(v2.frame == v1.frame && v2.ack_seq == v1.ack_seq && v2.phase == v1.phase && v2.flags == v1.flags);
    CHECK(v2.shake_x == -5 && v2.shake_y == 4 && v2.bonus[1] == BONUS_SPEED);
    CHECK(memcmp(v1.players, v2.players, sizeof v1.players) == 0);
    CHECK(v2.sprite_count == v1.sprite_count && memcmp(v1.sprites, v2.sprites, sizeof v1.sprites) == 0);
    /* every truncation is rejected */
    for (size_t cut = 1; cut < len; cut += 97) {
        r = reader(buf + 1, cut - 1);
        CHECK(!read_snapshot(&r, &v2, NULL, &se2));
    }

    /* encoded against a base: only the changes, and decoded back exactly */
    static View v3, v4;
    v3 = v1;
    v3.frame = v1.frame + 5;
    v3.ack_seq = 104;
    v3.players[0].health = 140;                 /* stats */
    v3.players[2].motion.spr.x += 1.5f;         /* motion: one group */
    v3.players[2].motion.spr.anim_time = 4.0f;
    v3.players[1] = v1.players[0];              /* a player who joined */
    v3.bonus[2] = BONUS_NUKE;
    v3.sprite_count = VIEW_MAX_SPRITES - 40;    /* 40 gone from the end */
    for (int i = 0; i < v3.sprite_count; i++) {
        ViewSprite *sp = &v3.sprites[i];
        switch (i % 5) {
        case 0: sp->x = (int16_t)(sp->x + 2); break;          /* a small move */
        case 1: sp->y = (int16_t)(sp->y - 300); break;        /* a jump */
        case 2: sp->sx = (uint16_t)(sp->sx + 24); break;      /* the next animation frame */
        case 3: break;                                        /* unchanged */
        case 4: sp->flags ^= VS_HALF; sp->x = (int16_t)(sp->x - 1); break;
        }
    }
    v3.sprites[7].id = (uint16_t)(VIEW_MAX_SPRITES - 1); /* an id the base does not have */
    v3.sprites[7].x = 1234;
    size_t full = msg_snapshot(buf, sizeof buf, &v3, NULL, NULL);
    len = msg_snapshot(buf, sizeof buf, &v3, &v1, NULL);
    CHECK(len > 0 && len * 3 < full);
    printf("snapshot of %d sprites: %zu bytes full, %zu against a base\n", v3.sprite_count, full, len);
    CHECK(snapshot_peek(buf, len, &level_id, &base_frame) && base_frame == v1.frame);
    r = reader(buf + 1, len - 1);
    CHECK(read_snapshot(&r, &v4, &v1, &se2) && se2.n == 0);
    CHECK(v4.frame == v3.frame && v4.ack_seq == v3.ack_seq && memcmp(v4.bonus, v3.bonus, sizeof v3.bonus) == 0);
    CHECK(memcmp(v3.players, v4.players, sizeof v3.players) == 0);
    CHECK(v4.sprite_count == v3.sprite_count &&
          memcmp(v3.sprites, v4.sprites, (size_t)v3.sprite_count * sizeof v3.sprites[0]) == 0);
    /* it needs exactly its base */
    r = reader(buf + 1, len - 1);
    CHECK(!read_snapshot(&r, &v4, NULL, &se2));
    v2.frame = v1.frame + 1;
    r = reader(buf + 1, len - 1);
    CHECK(!read_snapshot(&r, &v4, &v2, &se2));
    for (size_t cut = 1; cut < len; cut += 13) {
        r = reader(buf + 1, cut - 1);
        CHECK(!read_snapshot(&r, &v4, &v1, &se2));
    }
    /* nothing changed: a few bytes per sprite at most */
    v4 = v1;
    v4.frame = v1.frame + 1;
    len = msg_snapshot(buf, sizeof buf, &v4, &v1, NULL);
    CHECK(len < 40 + (size_t)v4.sprite_count);

    /* a non-finite position is rejected */
    v1.players[0].motion.spr.x = 1.0f / 0.0f;
    len = msg_snapshot(buf, sizeof buf, &v1, NULL, NULL);
    r = reader(buf + 1, len - 1);
    CHECK(!read_snapshot(&r, &v2, NULL, &se2));

    /* level */
    ViewLevel a = { 0 }, b;
    a.no = 7;
    a.mode = MODE_EATMATCH;
    strcpy(a.name, "TEST LEVEL");
    a.w = 32;
    a.h = 24;
    a.wall_color = WALL_BLUE;
    for (int y = 0; y < a.h; y++)
        for (int x = 0; x < a.w; x++) a.tiles[y][x] = (uint8_t)rnd(0x15);
    a.bonus_spawn[0] = (CellPos){ 3, 4 };
    a.bonus_spawn[3] = (CellPos){ 31, 23 };
    LevelSync sync = { 9, 123456789, 77 }, sync2;
    len = msg_level(buf, sizeof buf, &a, &sync);
    r = reader(buf + 1, len - 1);
    CHECK(read_level(&r, &b, &sync2) && memcmp(&a, &b, sizeof a) == 0);
    CHECK(sync2.level_id == 9 && sync2.events_seq == 123456789 && sync2.replay == 77);
    buf[1 + 1 + 1 + 1 + strlen(a.name)] = 33; /* width out of range */
    r = reader(buf + 1, len - 1);
    CHECK(!read_level(&r, &b, &sync2));

    /* events */
    GameEvent ev[3] = { { EV_SOUND, SND_EAT, 0, 0 }, { EV_CAPSULE_EATEN, 0, 5, 6 }, { EV_BLOOD_DECAL, 0, -3, 600 } };
    GameEvent out[3];
    bool replay;
    int n;
    uint32_t first;
    len = msg_events(buf, sizeof buf, true, 0, 3, ev);
    r = reader(buf + 1, len - 1);
    CHECK(read_events(&r, &replay, &first, &n, out, 3) && replay && n == 3 && memcmp(ev, out, sizeof ev) == 0);
    len = msg_events(buf, sizeof buf, false, 4000000000u, 3, ev);
    r = reader(buf + 1, len - 1);
    CHECK(read_events(&r, &replay, &first, &n, out, 3) && !replay && first == 4000000000u && n == 3);
    r = reader(buf + 1, len - 1);
    CHECK(!read_events(&r, &replay, &first, &n, out, 2)); /* more than the caller has room for */

    /* hello, welcome, input, roster */
    const char *names[2] = { "ALICE", "A NAME LONGER THAN SIXTEEN" };
    char got[NET_MAX_LOCAL][NET_NAME_MAX], pw[NET_PASSWORD_MAX];
    int version;
    len = msg_hello(buf, sizeof buf, 2, names, "s3cret pass");
    r = reader(buf + 1, len - 1);
    CHECK(read_hello(&r, &version, &n, got, pw) && version == PROTOCOL_VERSION && n == 2);
    CHECK(strcmp(pw, "s3cret pass") == 0);
    CHECK(strcmp(got[0], "ALICE") == 0 && strlen(got[1]) == NET_NAME_MAX - 1);
    uint8_t in[3][NET_MAX_LOCAL] = { { IN_UP | IN_FIRE, IN_DROP }, { 0, IN_LEFT }, { IN_RIGHT, 0 } };
    uint8_t in2[NET_INPUT_MAX][NET_MAX_LOCAL];
    uint32_t seq, snap, evs;
    int count;
    len = msg_input(buf, sizeof buf, 77, 4321, 99999, 2, 3, in);
    r = reader(buf + 1, len - 1);
    CHECK(read_input(&r, &seq, &snap, &evs, &n, &count, in2) && seq == 77 && snap == 4321 && evs == 99999 && n == 2 &&
          count == 3 && memcmp(in, in2, sizeof in) == 0);
    buf[14] = NET_INPUT_MAX + 1; /* count out of range */
    r = reader(buf + 1, len - 1);
    CHECK(!read_input(&r, &seq, &snap, &evs, &n, &count, in2));
    uint8_t slots[2] = { 1, 3 }, slots2[2];
    len = msg_welcome(buf, sizeof buf, 2, slots);
    r = reader(buf + 1, len - 1);
    CHECK(read_welcome(&r, &version, &n, slots2) && n == 2 && slots2[1] == 3);
    Roster ro = { { true, false, true, false }, { "A", "", "C", "" }, 2, true, MODE_EATMATCH }, ro2;
    len = msg_roster(buf, sizeof buf, &ro);
    r = reader(buf + 1, len - 1);
    CHECK(read_roster(&r, &ro2) && ro2.host == ro.host && ro2.started == ro.started && ro2.mode == ro.mode);
    for (int i = 0; i < SIM_MAX_PLAYERS; i++) /* field by field: padding and bytes after a name are unset */
        CHECK(ro2.present[i] == ro.present[i] && strcmp(ro2.names[i], ro.names[i]) == 0);

    /* an encoder that runs out of room says so */
    CHECK(msg_snapshot(buf, 100, &v1, NULL, NULL) == 0);
}

/* ---- games over loopback ------------------------------------------------------------- */

typedef struct Mirror {
    bool have;
    ViewLevel level;
    uint8_t tiles[LEVEL_H][LEVEL_MAX_W];
    int levels, events, sounds;
} Mirror;

static void on_level(void *ud, const ViewLevel *vl)
{
    Mirror *m = ud;
    m->have = true;
    m->level = *vl;
    memcpy(m->tiles, vl->tiles, sizeof m->tiles);
    m->levels++;
}

static void on_events(void *ud, const GameEvent *ev, int n, bool replay)
{
    Mirror *m = ud;
    for (int i = 0; i < n; i++) {
        const GameEvent *e = &ev[i];
        m->events++;
        if (e->type == EV_SOUND) {
            CHECK(!replay);
            m->sounds++;
        }
        if (e->type == EV_CAPSULE_EATEN || e->type == EV_MINE_EXPLODED) m->tiles[e->y][e->x] = TILE_EMPTY;
        if (e->type == EV_MINE_PLACED) m->tiles[e->y][e->x] = TILE_MINE;
    }
}

static const NetClientHandlers HANDLERS = { on_level, on_events };

typedef struct Bot {
    NetClient nc;
    Mirror m;
    uint8_t held[NET_MAX_LOCAL];
    /* prediction check: player 0's predicted position after each input */
    float pred_x[NC_INPUTS], pred_y[NC_INPUTS];
    uint32_t pred_seq[NC_INPUTS];
    int predicted, matched;
} Bot;

/* Compare the server's state, once it has used an input, with what the client predicted. */
static void check_prediction(Bot *b)
{
    const View *v = netclient_latest(&b->nc);
    if (!v || v->phase != PHASE_PLAYING) return;
    uint32_t q = v->ack_seq;
    int i = (int)(q % NC_INPUTS);
    if (b->pred_seq[i] != q) return;
    b->pred_seq[i] = 0;
    const PlayerMotion *m = &v->players[b->nc.slots[0]].motion;
    b->predicted++;
    b->matched += m->spr.x == b->pred_x[i] && m->spr.y == b->pred_y[i];
}

static void bot_join(Bot *b, Server *s, int n)
{
    NetHost *se, *ce;
    CHECK(loopback_create(&se, &ce));
    CHECK(server_add_host(s, se));
    static const char *const NAMES[2] = { "BOT1", "BOT2" };
    memset(b, 0, sizeof *b);
    netclient_init(&b->nc, ce, n, NAMES);
}

static void bot_frame(Bot *b, uint64_t now)
{
    static const uint8_t DIRS4[4] = { IN_UP, IN_DOWN, IN_LEFT, IN_RIGHT };
    netclient_poll(&b->nc, &HANDLERS, &b->m, now);
    if (b->nc.state != NC_JOINED) return;
    uint8_t in[NET_MAX_LOCAL];
    for (int i = 0; i < b->nc.n; i++) {
        if (rnd(40) == 0) b->held[i] = DIRS4[rnd(4)];
        in[i] = b->held[i] | (rnd(3) == 0 ? IN_FIRE : 0) | (rnd(60) == 0 ? IN_DROP : 0);
    }
    check_prediction(b);
    uint32_t before = b->nc.seq;
    netclient_input(&b->nc, in, now);
    PlayerMotion m;
    if (b->nc.seq != before && netclient_predict(&b->nc, 0, &m)) {
        int i = (int)(b->nc.seq % NC_INPUTS);
        b->pred_x[i] = m.spr.x;
        b->pred_y[i] = m.spr.y;
        b->pred_seq[i] = b->nc.seq;
    }
    const View *v = netclient_latest(&b->nc);
    if (v && v->phase != PHASE_PLAYING && rnd(30) == 0) netclient_confirm(&b->nc);
}

static int capsules(const Mirror *m)
{
    int n = 0;
    for (int y = 0; y < m->level.h; y++)
        for (int x = 0; x < m->level.w; x++) n += m->tiles[y][x] == TILE_CAPSULE;
    return n;
}

static void test_game(const char *levels, GameMode mode)
{
    ServerConfig cfg = { 0 };
    cfg.opt = (GameOptions){ mode, true, true, 4 };
    snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", levels);
    cfg.first_level = 1;
    cfg.last_level = 32;
    cfg.seed = 42 + mode;
    Server *s = server_create(&cfg);
    static Bot a, b, c, d;
    const uint64_t step = 1000000000ull / SIM_HZ;
    uint64_t now = 1000000000ull;

    bot_join(&a, s, 2);
    for (int f = 0; f < 20000; f++, now += step) {
        if (f == 6000) bot_join(&b, s, 1);
        if (f == 6001) bot_join(&c, s, 1);
        if (f == 6002) bot_join(&d, s, 1); /* the fifth player: no room */
        if (f == 15000) netclient_close(&b.nc);
        server_update(s, now);
        bot_frame(&a, now);
        if (f >= 6000) bot_frame(&b, now);
        if (f >= 6001) bot_frame(&c, now);
        if (f >= 6002) bot_frame(&d, now);
        /* a client that joined late sees the same level as one that was there all along */
        if (f > 6010 && f % 500 == 0 && c.nc.state == NC_JOINED && c.m.have) {
            CHECK(memcmp(&a.m.level, &c.m.level, sizeof a.m.level) == 0);
            CHECK(memcmp(a.m.tiles, c.m.tiles, sizeof a.m.tiles) == 0);
        }
    }
    const View *va = netclient_latest(&a.nc), *vc = netclient_latest(&c.nc);
    CHECK(a.nc.state == NC_JOINED && c.nc.state == NC_JOINED && d.nc.state == NC_REJECTED);
    CHECK(strcmp(d.nc.reject_reason, "server full") == 0);
    CHECK(a.nc.slots[0] == 0 && a.nc.slots[1] == 1 && c.nc.slots[0] == 3);
    CHECK(a.nc.roster.present[0] && a.nc.roster.present[1] && !a.nc.roster.present[2] && a.nc.roster.present[3]);
    CHECK(strcmp(a.nc.roster.names[3], "BOT1") == 0);
    CHECK(va && vc && va->frame == vc->frame && va->ack_seq == a.nc.seq - 1);
    CHECK(va && va->frame >= 19990);
    printf("mode %d: %d levels, %d events, %d sounds, %d capsules left, frame %u\n", mode, a.m.levels, a.m.events,
           a.m.sounds, capsules(&a.m), va ? va->frame : 0);
    CHECK(a.m.levels >= 1 && a.m.sounds > 100);
    /* prediction agrees with the server except where the server's own events (hits, pickups,
     * deaths) moved the player */
    printf("  prediction: %d of %d inputs exact\n", a.matched, a.predicted);
    CHECK(a.predicted > 1000 && a.matched >= a.predicted * 9 / 10);

    /* interpolation never invents sprites and stays between the snapshots */
    const View *iv = netclient_view(&a.nc, now - step / 2);
    CHECK(iv && iv->sprite_count <= VIEW_MAX_SPRITES);

    netclient_close(&a.nc);
    netclient_close(&c.nc);
    netclient_close(&d.nc);
    server_update(s, now);
    server_destroy(s);
}

/* A lobby: nothing starts until the host says so; only the host moves the game on. */
static void test_lobby(const char *levels)
{
    ServerConfig cfg = { 0 };
    cfg.opt = (GameOptions){ MODE_EATMATCH, false, true, 4 };
    snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", levels);
    cfg.first_level = 1;
    cfg.last_level = 32;
    cfg.lobby = true;
    Server *s = server_create(&cfg);
    static Bot a, b;
    const uint64_t step = 1000000000ull / SIM_HZ;
    uint64_t now = 1000000000ull;
    bot_join(&a, s, 1);
    bot_join(&b, s, 2);
    for (int f = 0; f < 30; f++, now += step) {
        server_update(s, now);
        netclient_poll(&a.nc, &HANDLERS, &a.m, now);
        netclient_poll(&b.nc, &HANDLERS, &b.m, now);
        if (f == 10) netclient_start(&b.nc); /* not the host: ignored */
    }
    CHECK(netclient_is_host(&a.nc) && !netclient_is_host(&b.nc) && a.nc.roster.host == 0);
    CHECK(!a.nc.roster.started && !a.m.have && !b.m.have && b.nc.roster.mode == MODE_EATMATCH);
    netclient_start(&a.nc);
    for (int f = 0; f < 30; f++, now += step) {
        server_update(s, now);
        netclient_poll(&a.nc, &HANDLERS, &a.m, now);
        netclient_poll(&b.nc, &HANDLERS, &b.m, now);
    }
    CHECK(a.nc.roster.started && a.m.have && b.m.have && netclient_latest(&b.nc) != NULL);
    /* the host leaves: the other client takes over */
    netclient_close(&a.nc);
    for (int f = 0; f < 5; f++, now += step) {
        server_update(s, now);
        netclient_poll(&b.nc, &HANDLERS, &b.m, now);
    }
    CHECK(netclient_is_host(&b.nc) && b.nc.roster.host == 1 && b.nc.roster.started);
    netclient_close(&b.nc);
    server_update(s, now);
    server_destroy(s);
}

/* A host who never presses Enter: the game waits for ever, unless auto_continue_s is set
 * (capman-server --auto-continue). Returns the phase after steps steps. */
static GamePhase idle_host(Server *s, Bot *b, uint64_t *now, int steps)
{
    const uint64_t step = 1000000000ull / SIM_HZ;
    for (int f = 0; f < steps; f++, *now += step) {
        server_update(s, *now);
        netclient_poll(&b->nc, &HANDLERS, &b->m, *now);
        uint8_t none[NET_MAX_LOCAL] = { 0 };
        netclient_input(&b->nc, none, *now);
    }
    const View *v = netclient_latest(&b->nc);
    return v ? (GamePhase)v->phase : PHASE_READY;
}

static void test_auto_continue(const char *levels)
{
    for (int auto_s = 0; auto_s <= 1; auto_s++) {
        ServerConfig cfg = { 0 };
        cfg.opt = (GameOptions){ MODE_COOP, false, true, 4 };
        snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", levels);
        cfg.first_level = 1;
        cfg.last_level = 32;
        cfg.auto_continue_s = auto_s;
        Server *s = server_create(&cfg);
        static Bot b;
        uint64_t now = 1000000000ull;
        bot_join(&b, s, 1);
        CHECK(idle_host(s, &b, &now, 50) == PHASE_READY); /* GET READY, under a second */
        GamePhase p = idle_host(s, &b, &now, 30);
        CHECK(auto_s ? p == PHASE_PLAYING : p == PHASE_READY);
        if (!auto_s) CHECK(idle_host(s, &b, &now, 600) == PHASE_READY); /* the original: waits for ever */
        netclient_close(&b.nc);
        server_update(s, now);
        server_destroy(s);
    }
    /* a deathmatch level ends after its minutes; the summary waits a second, then a new level */
    ServerConfig cfg = { 0 };
    cfg.opt = (GameOptions){ MODE_DEATHMATCH, false, true, 2 };
    snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", levels);
    cfg.first_level = 1;
    cfg.last_level = 32;
    cfg.auto_continue_s = 1;
    Server *s = server_create(&cfg);
    static Bot b;
    uint64_t now = 1000000000ull;
    bot_join(&b, s, 1);
    int complete_at = -1, next_at = -1;
    uint16_t level = 0;
    for (int f = 0; f < 3 * 60 * SIM_HZ && next_at < 0; f++) {
        GamePhase p = idle_host(s, &b, &now, 1);
        if (f == 10) level = b.nc.level_id;
        if (p == PHASE_LEVEL_COMPLETE && complete_at < 0) complete_at = f;
        if (complete_at >= 0 && b.nc.level_id != level) next_at = f;
    }
    CHECK(complete_at > 115 * SIM_HZ && complete_at < 125 * SIM_HZ); /* about 2 minutes */
    CHECK(next_at - complete_at >= SIM_HZ - 2 && next_at - complete_at <= SIM_HZ + 10);
    printf("auto-continue: level complete at %.1f s, the next level %.2f s later\n", complete_at / (double)SIM_HZ,
           (next_at - complete_at) / (double)SIM_HZ);
    netclient_close(&b.nc);
    server_update(s, now);
    server_destroy(s);
}

/* A new level that arrives before its first snapshot, as over a network (they travel on
 * different channels): the finished level's phase must not pass for the new one's, or the client
 * shows "level complete" too early and not when it is due (issue 1). */
static void test_level_before_snapshot(const char *levels)
{
    ServerConfig cfg = { 0 };
    cfg.opt = (GameOptions){ MODE_DEATHMATCH, false, true, 2 };
    snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", levels);
    cfg.first_level = 1;
    cfg.last_level = 32;
    Server *s = server_create(&cfg);
    static Bot b;
    uint64_t now = 1000000000ull;
    bot_join(&b, s, 1);
    CHECK(netclient_phase(&b.nc) == -1); /* nothing yet */
    CHECK(idle_host(s, &b, &now, 10) == PHASE_PLAYING && netclient_phase(&b.nc) == PHASE_PLAYING);
    CHECK(idle_host(s, &b, &now, 125 * SIM_HZ) == PHASE_LEVEL_COMPLETE); /* the 2 minutes are over */
    CHECK(netclient_phase(&b.nc) == PHASE_LEVEL_COMPLETE);
    uint16_t level = b.nc.level_id;
    server_next_level(s); /* sends the level; the snapshot follows with the next update */
    netclient_poll(&b.nc, &HANDLERS, &b.m, now);
    const View *v = netclient_latest(&b.nc);
    CHECK(b.nc.level_id != level && v && v->level_id == level && v->phase == PHASE_LEVEL_COMPLETE);
    CHECK(netclient_phase(&b.nc) == -1);
    idle_host(s, &b, &now, 1);
    CHECK(netclient_phase(&b.nc) == PHASE_PLAYING);
    netclient_close(&b.nc);
    server_update(s, now);
    server_destroy(s);
}

/* The last co-op level: the host's confirm starts a new game, and only with win_screen (local
 * games) is the game won first. Played on a level with one capsule, just above the player. */
static void test_last_level(void)
{
    enum { NO = 199 }; /* ./level199.txt: made here, not one of the game's */
    const char *path = "./level199.txt";
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    if (!f) return;
    fprintf(f, "name = One\nsize = 21 24\nbugs_yellow = 0\nbugs_red = 0\nbugs_blue = 0\n"
               "player_starts = 10,14  10,14  10,14  10,14\nbug_nest = 2,2\nbonus_spawns = 2,2  2,2  2,2  2,2\nmap:\n");
    for (int y = 0; y < 24; y++) fprintf(f, "|%10s%c%10s|\n", "", y == 12 ? '.' : ' ', "");
    fclose(f);
    for (int win = 0; win <= 1; win++) {
        ServerConfig cfg = { 0 };
        cfg.opt = (GameOptions){ MODE_COOP, false, true, 4 };
        snprintf(cfg.levels_dir, sizeof cfg.levels_dir, ".");
        cfg.first_level = cfg.last_level = NO;
        cfg.win_screen = win;
        Server *s = server_create(&cfg);
        static Bot b;
        uint64_t now = 1000000000ull;
        bot_join(&b, s, 1);
        CHECK(idle_host(s, &b, &now, 10) == PHASE_READY);
        netclient_confirm(&b.nc);
        for (int i = 0; i < 5 * SIM_HZ && netclient_phase(&b.nc) != PHASE_LEVEL_COMPLETE; i++) {
            const uint8_t up[NET_MAX_LOCAL] = { IN_UP };
            server_update(s, now);
            netclient_poll(&b.nc, &HANDLERS, &b.m, now);
            netclient_input(&b.nc, up, now);
            now += 1000000000ull / SIM_HZ;
        }
        CHECK(netclient_phase(&b.nc) == PHASE_LEVEL_COMPLETE);
        uint16_t level = b.nc.level_id;
        netclient_confirm(&b.nc);
        idle_host(s, &b, &now, 5);
        const View *v = netclient_latest(&b.nc);
        if (win) {
            CHECK(v && v->flags & VIEW_WON && b.nc.level_id == level);
            netclient_confirm(&b.nc);
            idle_host(s, &b, &now, 5);
            v = netclient_latest(&b.nc);
        }
        CHECK(b.nc.level_id != level && netclient_phase(&b.nc) == PHASE_READY);
        CHECK(v && !(v->flags & VIEW_WON) && v->players[0].present && v->players[0].score == 0);
        netclient_close(&b.nc);
        server_update(s, now);
        server_destroy(s);
    }
    remove(path);
}

/* kick_idle_s (capman-server --kick-idle): an idle client is removed after that long in play
 * and told why; an active one stays (and takes over as host). Panels do not count. */
static void test_kick_idle(const char *levels)
{
    const uint64_t step = 1000000000ull / SIM_HZ;
    for (int kick = 0; kick <= 10; kick += 10) {
        ServerConfig cfg = { 0 };
        cfg.opt = (GameOptions){ MODE_DEATHMATCH, false, true, 30 };
        snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", levels);
        cfg.first_level = 1;
        cfg.last_level = 32;
        cfg.kick_idle_s = kick;
        Server *s = server_create(&cfg);
        static Bot idle, busy;
        uint64_t now = 1000000000ull;
        bot_join(&idle, s, 1); /* first: the host */
        bot_join(&busy, s, 1);
        int kicked_at = -1;
        for (int f = 0; f < 15 * SIM_HZ; f++, now += step) {
            server_update(s, now);
            netclient_poll(&idle.nc, &HANDLERS, &idle.m, now);
            uint8_t none[NET_MAX_LOCAL] = { 0 };
            netclient_input(&idle.nc, none, now);
            bot_frame(&busy, now);
            if (kicked_at < 0 && idle.nc.state == NC_REJECTED) kicked_at = f;
        }
        if (kick) {
            CHECK(kicked_at >= 10 * SIM_HZ && kicked_at < 11 * SIM_HZ);
            CHECK(strcmp(idle.nc.reject_reason, "Idle for too long") == 0);
            CHECK(busy.nc.state == NC_JOINED && netclient_is_host(&busy.nc));
            const View *v = netclient_latest(&busy.nc);
            CHECK(v && v->phase == PHASE_PLAYING && !v->players[0].present && v->players[1].present);
            printf("kick-idle: removed after %.2f s\n", kicked_at / (double)SIM_HZ);
        } else {
            CHECK(kicked_at < 0 && idle.nc.state == NC_JOINED && netclient_is_host(&idle.nc));
        }
        netclient_close(&idle.nc);
        netclient_close(&busy.nc);
        server_update(s, now);
        server_destroy(s);
    }
    /* coop: an idle host at GET READY is not play: not removed */
    ServerConfig cfg = { 0 };
    cfg.opt = (GameOptions){ MODE_COOP, false, true, 4 };
    snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", levels);
    cfg.first_level = 1;
    cfg.last_level = 32;
    cfg.kick_idle_s = 10;
    Server *s = server_create(&cfg);
    static Bot b;
    uint64_t now = 1000000000ull;
    bot_join(&b, s, 1);
    CHECK(idle_host(s, &b, &now, 20 * SIM_HZ) == PHASE_READY && b.nc.state == NC_JOINED);
    netclient_close(&b.nc);
    server_update(s, now);
    server_destroy(s);
}

static void nap_ms(long ms)
{
    struct timespec ts = { 0, ms * 1000000L };
    nanosleep(&ts, NULL);
}

/* cfg.password (capman-server --password): the right one joins; a wrong or missing one is
 * refused, told why. */
static void test_password(const char *levels)
{
    static const char *const TRIES[4] = { NULL, "wrong", "open sesame", "open sesame!" };
    static const char *const WANT[4] = { "This game needs a password", "Wrong password", NULL, "Wrong password" };
    ServerConfig cfg = { 0 };
    cfg.opt = (GameOptions){ MODE_DEATHMATCH, false, true, 4 };
    snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", levels);
    cfg.first_level = 1;
    cfg.last_level = 32;
    snprintf(cfg.password, sizeof cfg.password, "%s", "open sesame");
    Server *s = server_create(&cfg);
    const uint64_t step = 1000000000ull / SIM_HZ;
    uint64_t now = 1000000000ull;
    for (int t = 0; t < 4; t++) {
        static Bot b;
        bot_join(&b, s, 1);
        if (TRIES[t]) netclient_set_password(&b.nc, TRIES[t]);
        for (int f = 0; f < 10; f++, now += step) {
            server_update(s, now);
            netclient_poll(&b.nc, &HANDLERS, &b.m, now);
        }
        if (WANT[t]) CHECK(b.nc.state == NC_REJECTED && strcmp(b.nc.reject_reason, WANT[t]) == 0);
        else CHECK(b.nc.state == NC_JOINED);
        netclient_close(&b.nc);
        server_update(s, now);
    }
    server_destroy(s);
}

static void test_banlist_parse(void)
{
    uint32_t net, mask;
    CHECK(banlist_parse_line("203.0.113.7", &net, &mask) == 1 && net == 0xcb007107u && mask == 0xffffffffu);
    CHECK(banlist_parse_line("  10.1.2.3/8   # a comment\n", &net, &mask) == 1 && net == 0x0a000000u &&
          mask == 0xff000000u);
    CHECK(banlist_parse_line("0.0.0.0/0", &net, &mask) == 1 && net == 0 && mask == 0);
    CHECK(banlist_parse_line("1.2.3.4/32\r\n", &net, &mask) == 1 && net == 0x01020304u);
    CHECK(banlist_parse_line("", &net, &mask) == 0 && banlist_parse_line("  # x\n", &net, &mask) == 0);
    static const char *const BAD[] = { "1.2.3", "1.2.3.256", "1.2.3.4/33", "1.2.3.4 x", "host.example",
                                       "1.2.3.4/", "01234.1.1.1", "::1", "-1.2.3.4" };
    for (size_t i = 0; i < sizeof BAD / sizeof *BAD; i++) CHECK(banlist_parse_line(BAD[i], &net, &mask) == -1);
    BanList b = { 0 };
    b.net[0] = 0x0a000000u, b.mask[0] = 0xff000000u, b.count = 1;
    CHECK(banlist_has(&b, 0x0a0b0c0du) && !banlist_has(&b, 0x0b000000u) && !banlist_has(&b, 0));
}

/* --ban over ENet on 127.0.0.1: a listed address is refused at the door, and one added to the
 * file while in the game is removed; both are told why. */
static void test_ban(const char *levels, const char *ban_path)
{
    const uint16_t port = 26591;
    char err[256];
    FILE *f = fopen(ban_path, "w");
    CHECK(f != NULL);
    if (!f) return;
    fprintf(f, "# test\n192.0.2.0/24\n");
    fclose(f);
    ServerConfig cfg = { 0 };
    cfg.opt = (GameOptions){ MODE_DEATHMATCH, false, true, 4 };
    snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", levels);
    cfg.first_level = 1;
    cfg.last_level = 32;
    snprintf(cfg.ban_file, sizeof cfg.ban_file, "%s", ban_path);
    NetHost *host = enet_server_host(port, 8, err, sizeof err);
    if (!host) {
        printf("ban: skipped (%s)\n", err);
        return;
    }
    Server *s = server_create(&cfg);
    CHECK(s && server_add_host(s, host));
    static Bot a;
    static const char *const NAMES[2] = { "NET1", "NET2" };
    const uint64_t step = 1000000000ull / SIM_HZ;
    uint64_t now = server_clock_ns();
    memset(&a, 0, sizeof a);
    NetHost *ch = enet_client_host("127.0.0.1", port, err, sizeof err);
    CHECK(ch != NULL);
    netclient_init(&a.nc, ch, 1, NAMES);
    int f2;
    for (f2 = 0; f2 < 120 && a.nc.state != NC_JOINED; f2++, now += step) { /* not listed: joins */
        server_update(s, now);
        netclient_poll(&a.nc, &HANDLERS, &a.m, now);
        nap_ms(1);
    }
    CHECK(a.nc.state == NC_JOINED);
    f = fopen(ban_path, "a"); /* ban it while in the game: removed at the next check */
    CHECK(f != NULL);
    if (f) {
        fprintf(f, "127.0.0.1\n");
        fclose(f);
    }
    for (f2 = 0; f2 < 4 * SIM_HZ && a.nc.state == NC_JOINED; f2++, now += step) {
        server_update(s, now);
        netclient_poll(&a.nc, &HANDLERS, &a.m, now);
        nap_ms(1);
    }
    CHECK(a.nc.state == NC_REJECTED && strcmp(a.nc.reject_reason, "Banned from this server") == 0);
    netclient_close(&a.nc);
    /* and again: refused at the door */
    memset(&a, 0, sizeof a);
    ch = enet_client_host("127.0.0.1", port, err, sizeof err);
    CHECK(ch != NULL);
    netclient_init(&a.nc, ch, 1, NAMES);
    for (f2 = 0; f2 < 120 && a.nc.state != NC_REJECTED && a.nc.state != NC_CLOSED; f2++, now += step) {
        server_update(s, now);
        netclient_poll(&a.nc, &HANDLERS, &a.m, now);
        nap_ms(1);
    }
    CHECK(a.nc.state == NC_REJECTED && strcmp(a.nc.reject_reason, "Banned from this server") == 0);
    printf("ban: removed in the game and refused at the door\n");
    netclient_close(&a.nc);
    server_update(s, now);
    server_destroy(s);
    remove(ban_path);
}

/* Two clients over ENet on this machine, one of them found by LAN discovery. */
static void test_enet(const char *levels)
{
    const uint16_t port = 26590;
    char err[256];
    ServerConfig cfg = { 0 };
    cfg.opt = (GameOptions){ MODE_DEATHMATCH, false, true, 4 };
    snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", levels);
    cfg.first_level = 1;
    cfg.last_level = 32;
    cfg.seed = 7;
    cfg.port = port;
    snprintf(cfg.name, sizeof cfg.name, "TEST SERVER");
    cfg.discoverable = true;
    NetHost *host = enet_server_host(port, 8, err, sizeof err);
    if (!host) {
        printf("enet: skipped (%s)\n", err);
        return;
    }
    Server *s = server_create(&cfg);
    CHECK(s && server_add_host(s, host));

    Discovery *finder = discovery_finder(err, sizeof err);
    CHECK(finder != NULL);
    static Bot a, b;
    static const char *const NAMES[2] = { "NET1", "NET2" };
    const uint64_t step = 1000000000ull / SIM_HZ;
    uint64_t now = server_clock_ns();
    bool found = false;
    for (int f = 0; f < 3000; f++, now += step) {
        if (f == 0) {
            memset(&a, 0, sizeof a);
            NetHost *ch = enet_client_host("127.0.0.1", port, err, sizeof err);
            CHECK(ch != NULL);
            netclient_init(&a.nc, ch, 2, NAMES);
        }
        if (f == 10 && finder) discovery_query(finder);
        FoundServer fs;
        while (finder && discovery_found(finder, &fs))
            if (fs.info.port == port && strcmp(fs.info.name, "TEST SERVER") == 0 && fs.info.mode == MODE_DEATHMATCH) {
                if (!found) { /* join the server we found */
                    memset(&b, 0, sizeof b);
                    NetHost *ch = enet_client_host(fs.address, fs.info.port, err, sizeof err);
                    CHECK(ch != NULL);
                    netclient_init(&b.nc, ch, 1, NAMES);
                }
                found = true;
            }
        server_update(s, now);
        bot_frame(&a, now);
        if (found) bot_frame(&b, now);
        struct timespec ts = { 0, 200000 };
        nanosleep(&ts, NULL);
    }
    CHECK(found);
    CHECK(a.nc.state == NC_JOINED && b.nc.state == NC_JOINED);
    CHECK(b.nc.slots[0] == 2 && strcmp(a.nc.roster.names[2], "NET1") == 0);
    const View *va = netclient_latest(&a.nc), *vb = netclient_latest(&b.nc);
    CHECK(va && vb && va->frame > 2900 && (int)(va->frame - vb->frame) < 10 && (int)(vb->frame - va->frame) < 10);
    CHECK(b.m.have && memcmp(a.m.tiles, b.m.tiles, sizeof a.m.tiles) == 0);
    ServerInfo info;
    server_info(s, &info);
    CHECK(info.players == 3 && info.port == port);
    printf("enet: frame %u, %d events, prediction %d of %d exact\n", va ? va->frame : 0, a.m.events, a.matched,
           a.predicted);
    CHECK(a.predicted > 500 && a.matched >= a.predicted * 9 / 10);

    /* a client leaving is noticed at once (no timeout) */
    netclient_close(&b.nc);
    for (int f = 0; f < 100; f++, now += step) {
        server_update(s, now);
        bot_frame(&a, now);
        struct timespec ts = { 0, 200000 };
        nanosleep(&ts, NULL);
    }
    CHECK(!a.nc.roster.present[2]);
    /* the server going away closes the client */
    server_destroy(s);
    for (int f = 0; f < 50 && a.nc.state == NC_JOINED; f++) {
        bot_frame(&a, now);
        struct timespec ts = { 0, 2000000 };
        nanosleep(&ts, NULL);
    }
    CHECK(a.nc.state == NC_CLOSED);
    netclient_close(&a.nc);
    discovery_close(finder);

    /* addresses */
    char h[64];
    uint16_t p;
    CHECK(net_parse_address("example.org", h, sizeof h, &p, 1) && !strcmp(h, "example.org") && p == 1);
    CHECK(net_parse_address("10.0.0.2:27000", h, sizeof h, &p, 1) && !strcmp(h, "10.0.0.2") && p == 27000);
    CHECK(net_parse_address("[::1]:5", h, sizeof h, &p, 1) && !strcmp(h, "::1") && p == 5);
    CHECK(net_parse_address("::1", h, sizeof h, &p, 1) && !strcmp(h, "::1") && p == 1);
    CHECK(!net_parse_address("host:0", h, sizeof h, &p, 1) && !net_parse_address("host:x", h, sizeof h, &p, 1));
    CHECK(!net_parse_address("", h, sizeof h, &p, 1));
    /* discovery datagrams */
    uint8_t dbuf[256];
    ServerInfo i1 = { "A SERVER", 26500, MODE_EATMATCH, 3, 4, "LEVEL NAME" }, i2;
    size_t len = discovery_msg_info(dbuf, sizeof dbuf, &i1);
    CHECK(discovery_read_info(dbuf, len, &i2) && !strcmp(i1.name, i2.name) && i1.port == i2.port &&
          i1.mode == i2.mode && i1.players == i2.players && i1.max_players == i2.max_players &&
          !strcmp(i1.level, i2.level));
    CHECK(!discovery_read_info(dbuf, len - 1, &i2));
    len = discovery_msg_query(dbuf, sizeof dbuf);
    CHECK(discovery_read_query(dbuf, len) && !discovery_read_query(dbuf, len - 1));
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: test_net <levels dir>\n");
        return 2;
    }
    test_round_trips();
    for (int mode = MODE_COOP; mode <= MODE_EATMATCH; mode++) test_game(argv[1], (GameMode)mode);
    test_lobby(argv[1]);
    test_auto_continue(argv[1]);
    test_level_before_snapshot(argv[1]);
    test_last_level();
    test_kick_idle(argv[1]);
    test_banlist_parse();
    test_password(argv[1]);
    test_enet(argv[1]);
    {
        char ban_path[64];
        snprintf(ban_path, sizeof ban_path, "test_net_bans_%ld.txt", (long)time(NULL));
        test_ban(argv[1], ban_path);
    }
    printf("%d failures\n", g_failures);
    return g_failures != 0;
}
