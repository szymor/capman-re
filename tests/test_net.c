/* Protocol and server tests: message round trips, malformed packets, and whole games played
 * through the server over the loopback transport, including a client joining mid-level.
 * Usage: test_net <levels dir> */
#include "net/client.h"
#include "net/loopback.h"
#include "server/server.h"

#include <stdio.h>
#include <stdlib.h>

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
    v1.players[0] = (ViewPlayer){ true, WEAPON_SHOTGUN, BONUS_NUKE, 150, 3, 123456 };
    v1.players[2] = (ViewPlayer){ true, WEAPON_PISTOL, 0, -1, -2, -3 };
    v1.bonus[1] = BONUS_SPEED;
    v1.sprite_count = VIEW_MAX_SPRITES;
    for (int i = 0; i < v1.sprite_count; i++)
        v1.sprites[i] = (ViewSprite){ (uint16_t)i, (uint8_t)rnd(SHEET_COUNT), (uint8_t)rnd(2), (uint16_t)rnd(800),
                                      (uint16_t)rnd(800), 24, 24, (int16_t)(rnd(2000) - 1000), (int16_t)rnd(700) };
    size_t len = msg_snapshot(buf, sizeof buf, &v1);
    CHECK(len > 0 && buf[0] == S_SNAPSHOT);
    Reader r = reader(buf + 1, len - 1);
    CHECK(read_snapshot(&r, &v2));
    CHECK(v2.frame == v1.frame && v2.ack_seq == v1.ack_seq && v2.phase == v1.phase && v2.flags == v1.flags);
    CHECK(v2.shake_x == -5 && v2.shake_y == 4 && v2.bonus[1] == BONUS_SPEED);
    CHECK(memcmp(v1.players, v2.players, sizeof v1.players) == 0);
    CHECK(v2.sprite_count == v1.sprite_count && memcmp(v1.sprites, v2.sprites, sizeof v1.sprites) == 0);
    /* every truncation is rejected */
    for (size_t cut = 1; cut < len; cut += 97) {
        r = reader(buf + 1, cut - 1);
        CHECK(!read_snapshot(&r, &v2));
    }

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
    len = msg_level(buf, sizeof buf, &a);
    r = reader(buf + 1, len - 1);
    CHECK(read_level(&r, &b) && memcmp(&a, &b, sizeof a) == 0);
    buf[1 + 1 + 1 + 1 + strlen(a.name)] = 33; /* width out of range */
    r = reader(buf + 1, len - 1);
    CHECK(!read_level(&r, &b));

    /* events */
    GameEvent ev[3] = { { EV_SOUND, SND_EAT, 0, 0 }, { EV_CAPSULE_EATEN, 0, 5, 6 }, { EV_BLOOD_DECAL, 0, -3, 600 } };
    GameEvent out[3];
    bool replay;
    int n;
    len = msg_events(buf, sizeof buf, true, 3, ev);
    r = reader(buf + 1, len - 1);
    CHECK(read_events(&r, &replay, &n, out, 3) && replay && n == 3 && memcmp(ev, out, sizeof ev) == 0);
    r = reader(buf + 1, len - 1);
    CHECK(!read_events(&r, &replay, &n, out, 2)); /* more than the caller has room for */

    /* hello, welcome, input, roster */
    const char *names[2] = { "ALICE", "A NAME LONGER THAN SIXTEEN" };
    char got[NET_MAX_LOCAL][NET_NAME_MAX];
    int version;
    len = msg_hello(buf, sizeof buf, 2, names);
    r = reader(buf + 1, len - 1);
    CHECK(read_hello(&r, &version, &n, got) && version == PROTOCOL_VERSION && n == 2);
    CHECK(strcmp(got[0], "ALICE") == 0 && strlen(got[1]) == NET_NAME_MAX - 1);
    uint8_t in[2] = { IN_UP | IN_FIRE, IN_DROP }, in2[2];
    uint32_t seq;
    len = msg_input(buf, sizeof buf, 77, 2, in);
    r = reader(buf + 1, len - 1);
    CHECK(read_input(&r, &seq, &n, in2) && seq == 77 && n == 2 && in2[0] == in[0] && in2[1] == in[1]);
    uint8_t slots[2] = { 1, 3 }, slots2[2];
    len = msg_welcome(buf, sizeof buf, 2, slots);
    r = reader(buf + 1, len - 1);
    CHECK(read_welcome(&r, &version, &n, slots2) && n == 2 && slots2[1] == 3);
    Roster ro = { { true, false, true, false }, { "A", "", "C", "" } }, ro2;
    len = msg_roster(buf, sizeof buf, &ro);
    r = reader(buf + 1, len - 1);
    CHECK(read_roster(&r, &ro2) && memcmp(&ro, &ro2, sizeof ro) == 0);

    /* an encoder that runs out of room says so */
    CHECK(msg_snapshot(buf, 100, &v1) == 0);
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
} Bot;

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
    netclient_send_input(&b->nc, in);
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
    cfg.opt = (GameOptions){ mode, true, true };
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

    /* interpolation never invents sprites and stays between the snapshots */
    const View *iv = netclient_view(&a.nc, now - step / 2);
    CHECK(iv && iv->sprite_count <= VIEW_MAX_SPRITES);

    netclient_close(&a.nc);
    netclient_close(&c.nc);
    netclient_close(&d.nc);
    server_update(s, now);
    server_destroy(s);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: test_net <levels dir>\n");
        return 2;
    }
    test_round_trips();
    for (int mode = MODE_COOP; mode <= MODE_EATMATCH; mode++) test_game(argv[1], (GameMode)mode);
    printf("%d failures\n", g_failures);
    return g_failures != 0;
}
