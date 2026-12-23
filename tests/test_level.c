/* Parses every converted level. If the original game directory is given, also checks that
 * the parsed data matches the original .lev files byte for byte.
 * Usage: test_level <assets/levels> [<original capman dir>] */
#include "sim/level.h"

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static int read_i32(const unsigned char *p) { return (int)(p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24); }

static void compare_original(const LevelData *lv, const char *path)
{
    unsigned char raw[612];
    FILE *f = fopen(path, "rb");
    if (!f) { CHECK(0, "cannot open %s", path); return; }
    size_t n = fread(raw, 1, sizeof raw, f);
    fclose(f);
    CHECK(n == sizeof raw, "%s: short file", path);
    CHECK(lv->w == 21 && lv->h == 24, "%s: size %dx%d", path, lv->w, lv->h);
    for (int y = 0; y < 24; y++)
        for (int x = 0; x < 21; x++)
            CHECK(lv->tiles[y][x] == raw[y * 21 + x], "%s: tile %d,%d is %d, original %d", path, x, y,
                  lv->tiles[y][x], raw[y * 21 + x]);
    const CellPos *pts[9] = { &lv->player_start[0], &lv->player_start[1], &lv->player_start[2],
                              &lv->player_start[3], &lv->bug_nest, &lv->bonus_spawn[0],
                              &lv->bonus_spawn[1], &lv->bonus_spawn[2], &lv->bonus_spawn[3] };
    for (int i = 0; i < 9; i++)
        CHECK(pts[i]->x == read_i32(raw + 504 + i * 8) && pts[i]->y == read_i32(raw + 508 + i * 8),
              "%s: point %d differs", path, i);
    CHECK(lv->bugs[BUG_RED] == raw[576] && lv->bugs[BUG_YELLOW] == raw[577] && lv->bugs[BUG_BLUE] == raw[578],
          "%s: bug counts differ", path);
    CHECK(!strcmp(lv->name, (const char *)raw + 579), "%s: name '%s' differs", path, lv->name);
}

static void test_autotile(void)
{
    static const char text[] =
        "name = auto\nsize = 3 24\nmap:\n"
        "|###|\n|#.#|\n|# #|\n|#m#|\n|#.#|\n|#.#|\n|#.#|\n|#.#|\n|#.#|\n|#.#|\n|#.#|\n|#.#|\n"
        "|#.#|\n|#.#|\n|#.#|\n|#.#|\n|#.#|\n|#.#|\n|#.#|\n|#.#|\n|#.#|\n|#.#|\n|#.#|\n|###|\n";
    LevelData lv;
    char err[128];
    int r = level_parse(&lv, text, sizeof text - 1, err, sizeof err);
    CHECK(r == 0, "autotile level: %s", err);
    if (r) return;
    CHECK(lv.tiles[0][0] == 1 && lv.tiles[0][1] == 2 && lv.tiles[0][2] == 3, "top row pieces");
    CHECK(lv.tiles[5][0] == 4 && lv.tiles[23][0] == 6 && lv.tiles[23][2] == 5, "side/bottom pieces");
    CHECK(lv.tiles[2][1] == TILE_EMPTY && lv.tiles[3][1] == TILE_MINE && lv.tiles[1][1] == TILE_CAPSULE, "cells");
    static const char bad[] = "size = 3 24\nmap:\n|#  |\n";
    CHECK(level_parse(&lv, bad, sizeof bad - 1, err, sizeof err) != 0, "isolated wall rejected");
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s <levels dir> [<original dir>]\n", argv[0]); return 2; }
    test_autotile();
    char path[1024], err[256];
    int count = 0;
    for (int i = 1; i <= 33; i++) {
        LevelData lv;
        if (i <= 32) snprintf(path, sizeof path, "%s/level%02d.txt", argv[1], i);
        else snprintf(path, sizeof path, "%s/custom_testi.txt", argv[1]);
        if (level_load_file(&lv, path, err, sizeof err)) { CHECK(0, "%s: %s", path, err); continue; }
        count++;
        if (argc > 2) {
            if (i <= 32) snprintf(path, sizeof path, "%s/levels/level%d.lev", argv[2], i);
            else snprintf(path, sizeof path, "%s/custom levels/testi.lev", argv[2]);
            compare_original(&lv, path);
        }
    }
    /* the new test levels (other widths, drawn centred), and custom levels made for the original
     * (github.com/szymor/misc, capman-levels), converted */
    static const struct { const char *file; int w; } NEW[] = {
        { "custom_wide_awake.txt", 32 }, { "custom_twin_chambers.txt", 28 }, { "custom_narrow_escape.txt", 13 },
        { "custom_avantgarde.txt", 21 }, { "custom_holycrap.txt", 21 },      { "custom_labyrinth.txt", 21 },
        { "custom_longway.txt", 21 },    { "custom_love.txt", 21 },          { "custom_minefield.txt", 21 },
        { "custom_spiral.txt", 21 } };
    for (size_t i = 0; i < sizeof NEW / sizeof NEW[0]; i++) {
        LevelData lv;
        snprintf(path, sizeof path, "%s/%s", argv[1], NEW[i].file);
        if (level_load_file(&lv, path, err, sizeof err)) { CHECK(0, "%s: %s", path, err); continue; }
        count++;
        CHECK(lv.w == NEW[i].w && lv.h == LEVEL_H, "%s: size %dx%d", path, lv.w, lv.h);
        for (int p = 0; p < 4; p++) {
            CellPos c = lv.player_start[p];
            CHECK(!tile_is_wall(lv.tiles[c.y][c.x]), "%s: player %d starts in a wall", path, p + 1);
        }
        CHECK(!tile_is_wall(lv.tiles[lv.bug_nest.y][lv.bug_nest.x]), "%s: the bug nest is in a wall", path);
    }
    printf("%d levels parsed%s, %d failures\n", count, argc > 2 ? " and compared" : "", failures);
    return failures ? 1 : 0;
}
