/* Simulation smoke test: plays every level with four random-input players in each mode,
 * checks invariants, and checks that the same seed and inputs give the same game. */
#include "sim/game.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fputc('\n', stderr);                            \
            failures++;                                     \
        }                                                   \
    } while (0)

static uint32_t xorshift(uint32_t *s)
{
    *s ^= *s << 13;
    *s ^= *s >> 17;
    *s ^= *s << 5;
    return *s;
}

/* A crude bot: keeps a direction for a while, fires and drops things now and then. */
static uint8_t bot_input(uint32_t *s, uint8_t *held)
{
    static const uint8_t DIRS4[4] = { IN_UP, IN_DOWN, IN_LEFT, IN_RIGHT };
    if (xorshift(s) % 40 == 0) *held = DIRS4[xorshift(s) % 4];
    uint8_t in = *held;
    if (xorshift(s) % 3 == 0) in |= IN_FIRE;
    if (xorshift(s) % 50 == 0) in |= IN_DROP;
    return in;
}

typedef struct RunResult {
    uint32_t rng, tick;
    int capsules, phase;
    float px[SIM_MAX_PLAYERS], py[SIM_MAX_PLAYERS];
    int32_t score[SIM_MAX_PLAYERS];
    int events;
} RunResult;

static void check_invariants(const Game *g, const char *where)
{
    for (int i = 0; i < SIM_MAX_PLAYERS; i++) {
        const Player *p = &g->players[i];
        if (!p->present) continue;
        CHECK(p->health >= 0 && p->health <= 350, "%s: player %d health %d", where, i, p->health);
        CHECK(p->spr.dir >= 0 && p->spr.dir < 32, "%s: player %d dir %d", where, i, p->spr.dir);
        CHECK(p->spr.x > 200 && p->spr.x < 1200 && p->spr.y > -30 && p->spr.y < 620,
              "%s: player %d at %.1f,%.1f", where, i, p->spr.x, p->spr.y);
    }
    for (int i = 0; i < g->bug_count; i++) {
        const Bug *b = &g->bugs[i];
        CHECK(b->health >= 0 && b->health <= 350, "%s: bug %d health %d", where, i, b->health);
        CHECK(b->spr.dir >= 0 && b->spr.dir < 32, "%s: bug %d dir %d", where, i, b->spr.dir);
        CHECK(b->spr.x > 200 && b->spr.x < 1200 && b->spr.y > -30 && b->spr.y < 620,
              "%s: bug %d at %.1f,%.1f", where, i, b->spr.x, b->spr.y);
        /* a walking bug must never stand inside a wall */
        if (!b->dying)
            CHECK(!game_wall_at(g, (int)b->spr.x + 12, (int)b->spr.y + 12), "%s: bug %d in a wall at %.1f,%.1f",
                  where, i, b->spr.x, b->spr.y);
    }
    CHECK(g->capsules >= 0, "%s: capsules %d", where, g->capsules);
}

static RunResult run(const LevelData *lv, GameMode mode, uint32_t seed, int steps, const char *name)
{
    Game *g = malloc(sizeof *g);
    GameOptions opt = { mode, true, true, 4 };
    game_init(g, &opt, seed);
    for (int i = 0; i < SIM_MAX_PLAYERS; i++) game_add_player(g, i);
    game_start_level(g, lv);
    game_begin(g);
    uint32_t bot = seed ^ 0x9e3779b9u;
    if (!bot) bot = 1;
    uint8_t held[SIM_MAX_PLAYERS] = { 0 };
    int events = 0;
    char where[96];
    for (int t = 0; t < steps && g->phase == PHASE_PLAYING; t++) {
        uint8_t in[SIM_MAX_PLAYERS];
        for (int i = 0; i < SIM_MAX_PLAYERS; i++) in[i] = bot_input(&bot, &held[i]);
        game_step(g, in);
        events += g->event_count;
        game_clear_events(g);
        if (t % 60 == 0) {
            snprintf(where, sizeof where, "%s mode %d step %d", name, mode, t);
            check_invariants(g, where);
        }
    }
    RunResult r = { g->rng, g->tick, g->capsules, g->phase, { 0 }, { 0 }, { 0 }, events };
    for (int i = 0; i < SIM_MAX_PLAYERS; i++) {
        r.px[i] = g->players[i].spr.x;
        r.py[i] = g->players[i].spr.y;
        r.score[i] = g->players[i].score;
    }
    free(g);
    return r;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "assets/levels";
    int levels = 0;
    long total_events = 0;
    static const char *const CUSTOM[] = { "custom_testi", "custom_wide_awake", "custom_twin_chambers",
                                          "custom_narrow_escape" };
    for (int n = 1; n <= 32 + (int)(sizeof CUSTOM / sizeof CUSTOM[0]); n++) {
        char path[512], err[256], name[32];
        if (n <= 32) snprintf(name, sizeof name, "level%02d", n);
        else snprintf(name, sizeof name, "%s", CUSTOM[n - 33]);
        snprintf(path, sizeof path, "%s/%s.txt", dir, name);
        LevelData lv;
        if (level_load_file(&lv, path, err, sizeof err)) {
            fprintf(stderr, "%s\n", err);
            failures++;
            continue;
        }
        for (int mode = MODE_COOP; mode <= MODE_EATMATCH; mode++) {
            RunResult a = run(&lv, (GameMode)mode, 1234u + (uint32_t)n, 60 * 120, name);
            RunResult b = run(&lv, (GameMode)mode, 1234u + (uint32_t)n, 60 * 120, name);
            CHECK(memcmp(&a, &b, sizeof a) == 0, "%s mode %d: not deterministic", name, mode);
            total_events += a.events;
        }
        levels++;
    }
    printf("%d levels x 3 modes simulated (%ld events), %d failures\n", levels, total_events, failures);
    return failures ? 1 : 0;
}
