#include "sim/level.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Box-drawing code point for wall pieces 1..15 (see docs/formats.md). */
static const uint32_t WALL_CODEPOINTS[15] = {
    0x250C, 0x2500, 0x2510, 0x2502, 0x2518, 0x2514, /* ┌ ─ ┐ │ ┘ └ */
    0x2577, 0x2574, 0x2575, 0x2576,                 /* ╷ ╴ ╵ ╶ (end caps) */
    0x2534, 0x251C, 0x252C, 0x2524, 0x253C,         /* ┴ ├ ┬ ┤ ┼ */
};

/* Wall piece by neighbour mask (up = 1, right = 2, down = 4, left = 8); 0 = no piece. */
static const uint8_t WALL_BY_MASK[16] = {
    [0x6] = 1, [0xA] = 2, [0xC] = 3, [0x5] = 4, [0x9] = 5, [0x3] = 6,
    [0x4] = 7, [0x8] = 8, [0x1] = 9, [0x2] = 10,
    [0xB] = 11, [0x7] = 12, [0xE] = 13, [0xD] = 14, [0xF] = 15,
};

#define TILE_AUTOWALL 0xff /* '#' before auto-tiling */

typedef struct Parser {
    const char *p, *end;
    int line;
    char *err;
    size_t errlen;
} Parser;

static int fail(Parser *ps, const char *fmt, ...)
{
    if (ps->err && ps->errlen) {
        int n = snprintf(ps->err, ps->errlen, "line %d: ", ps->line);
        va_list ap;
        va_start(ap, fmt);
        if (n >= 0 && (size_t)n < ps->errlen)
            vsnprintf(ps->err + n, ps->errlen - (size_t)n, fmt, ap);
        va_end(ap);
    }
    return -1;
}

/* Decode one UTF-8 code point; returns 0 on malformed input. */
static uint32_t utf8_next(const char **s, const char *end)
{
    const unsigned char *u = (const unsigned char *)*s;
    if (u >= (const unsigned char *)end) return 0;
    uint32_t c = u[0];
    int n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    if (n == 0 || (const char *)u + n > end) return 0;
    if (n > 1) {
        c &= 0x3F >> (n - 1);
        for (int i = 1; i < n; i++) {
            if ((u[i] & 0xC0) != 0x80) return 0;
            c = (c << 6) | (u[i] & 0x3F);
        }
    }
    *s += n;
    return c;
}

static int tile_from_codepoint(uint32_t c)
{
    switch (c) {
    case ' ': return TILE_EMPTY;
    case '.': return TILE_CAPSULE;
    case 'm': return TILE_MINE;
    case '#': return TILE_AUTOWALL;
    }
    for (int i = 0; i < 15; i++)
        if (WALL_CODEPOINTS[i] == c) return i + 1;
    return -1;
}

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    size_t i = 0;
    while (s[i] && isspace((unsigned char)s[i])) i++;
    memmove(s, s + i, strlen(s + i) + 1);
}

/* Parse "x,y  x,y ..." into exactly n points. */
static int parse_points(const char *v, CellPos *out, int n)
{
    for (int i = 0; i < n; i++) {
        char *e;
        long x = strtol(v, &e, 10);
        if (e == v || *e != ',') return -1;
        v = e + 1;
        long y = strtol(v, &e, 10);
        if (e == v) return -1;
        v = e;
        out[i].x = (int)x;
        out[i].y = (int)y;
    }
    while (isspace((unsigned char)*v)) v++;
    return *v ? -1 : 0;
}

static int parse_int(const char *v, int *out)
{
    char *e;
    long x = strtol(v, &e, 10);
    if (e == v) return -1;
    while (isspace((unsigned char)*e)) e++;
    if (*e) return -1;
    *out = (int)x;
    return 0;
}

static int header_line(Parser *ps, LevelData *lv, char *line)
{
    char *eq = strchr(line, '=');
    if (!eq) return fail(ps, "expected 'key = value'");
    *eq = 0;
    char *key = line, *val = eq + 1;
    trim(key);
    trim(val);

    if (!strcmp(key, "name")) {
        snprintf(lv->name, sizeof lv->name, "%s", val);
    } else if (!strcmp(key, "size")) {
        if (sscanf(val, "%d %d", &lv->w, &lv->h) != 2) return fail(ps, "bad size");
        if (lv->w < 1 || lv->w > LEVEL_MAX_W) return fail(ps, "width must be 1..%d", LEVEL_MAX_W);
        if (lv->h != LEVEL_H) return fail(ps, "height must be %d", LEVEL_H);
    } else if (!strcmp(key, "bugs_yellow")) {
        if (parse_int(val, &lv->bugs[BUG_YELLOW])) return fail(ps, "bad bug count");
    } else if (!strcmp(key, "bugs_red")) {
        if (parse_int(val, &lv->bugs[BUG_RED])) return fail(ps, "bad bug count");
    } else if (!strcmp(key, "bugs_blue")) {
        if (parse_int(val, &lv->bugs[BUG_BLUE])) return fail(ps, "bad bug count");
    } else if (!strcmp(key, "player_starts")) {
        if (parse_points(val, lv->player_start, 4)) return fail(ps, "expected 4 points x,y");
    } else if (!strcmp(key, "bug_nest")) {
        if (parse_points(val, &lv->bug_nest, 1)) return fail(ps, "expected 1 point x,y");
    } else if (!strcmp(key, "bonus_spawns")) {
        if (parse_points(val, lv->bonus_spawn, 4)) return fail(ps, "expected 4 points x,y");
    } else if (!strcmp(key, "wall_color")) {
        if (!strcmp(val, "random")) lv->wall_color = WALL_RANDOM;
        else if (!strcmp(val, "yellow")) lv->wall_color = WALL_YELLOW;
        else if (!strcmp(val, "red")) lv->wall_color = WALL_RED;
        else if (!strcmp(val, "blue")) lv->wall_color = WALL_BLUE;
        else return fail(ps, "wall_color must be random, yellow, red or blue");
    } else {
        return fail(ps, "unknown key '%s'", key);
    }
    return 0;
}

static int map_row(Parser *ps, LevelData *lv, int row, const char *s, const char *end)
{
    if (s >= end || *s != '|') return fail(ps, "map row must start with '|'");
    s++;
    int x = 0;
    for (;;) {
        uint32_t c = utf8_next(&s, end);
        if (c == 0) return fail(ps, "map row must end with '|'");
        if (c == '|' && (s == end || *s == '\r' || *s == '\n')) break;
        int t = tile_from_codepoint(c);
        if (t < 0) return fail(ps, "unknown map character at column %d", x + 1);
        if (x >= lv->w) return fail(ps, "map row longer than width %d", lv->w);
        lv->tiles[row][x++] = (uint8_t)t;
    }
    if (x != lv->w) return fail(ps, "map row has %d cells, expected %d", x, lv->w);
    return 0;
}

static int is_wall_or_auto(const LevelData *lv, int x, int y)
{
    if (x < 0 || y < 0 || x >= lv->w || y >= lv->h) return 0;
    uint8_t t = lv->tiles[y][x];
    return t == TILE_AUTOWALL || tile_is_wall(t);
}

static int autotile(Parser *ps, LevelData *lv)
{
    uint8_t out[LEVEL_H][LEVEL_MAX_W];
    memcpy(out, lv->tiles, sizeof out);
    for (int y = 0; y < lv->h; y++)
        for (int x = 0; x < lv->w; x++) {
            if (lv->tiles[y][x] != TILE_AUTOWALL) continue;
            int m = is_wall_or_auto(lv, x, y - 1) | is_wall_or_auto(lv, x + 1, y) << 1 |
                    is_wall_or_auto(lv, x, y + 1) << 2 | is_wall_or_auto(lv, x - 1, y) << 3;
            if (!WALL_BY_MASK[m]) return fail(ps, "isolated '#' wall at %d,%d", x, y);
            out[y][x] = WALL_BY_MASK[m];
        }
    memcpy(lv->tiles, out, sizeof out);
    return 0;
}

static int check_point(Parser *ps, const LevelData *lv, CellPos p, const char *what)
{
    if (p.x == 0 && p.y == 0) return 0;
    if (p.x < 0 || p.y < 0 || p.x >= lv->w || p.y >= lv->h)
        return fail(ps, "%s %d,%d is outside the map", what, p.x, p.y);
    return 0;
}

int level_parse(LevelData *lv, const char *text, size_t len, char *err, size_t errlen)
{
    Parser ps = { text, text + len, 0, err, errlen };
    memset(lv, 0, sizeof *lv);
    lv->wall_color = WALL_RANDOM;
    int in_map = 0, rows = 0;

    while (ps.p < ps.end) {
        const char *ls = ps.p;
        const char *le = memchr(ls, '\n', (size_t)(ps.end - ls));
        if (!le) le = ps.end;
        ps.p = le < ps.end ? le + 1 : le;
        ps.line++;
        const char *trim_end = le;
        if (trim_end > ls && trim_end[-1] == '\r') trim_end--;

        if (in_map) {
            if (trim_end == ls) continue;
            if (rows >= lv->h) return fail(&ps, "more than %d map rows", lv->h);
            if (map_row(&ps, lv, rows, ls, trim_end)) return -1;
            rows++;
            continue;
        }
        char line[512];
        size_t n = (size_t)(trim_end - ls);
        if (n >= sizeof line) return fail(&ps, "line too long");
        memcpy(line, ls, n);
        line[n] = 0;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        trim(line);
        if (!line[0]) continue;
        if (!strcmp(line, "map:")) {
            if (!lv->w) return fail(&ps, "'size' must come before 'map:'");
            in_map = 1;
            continue;
        }
        if (header_line(&ps, lv, line)) return -1;
    }
    if (!in_map) return fail(&ps, "missing 'map:'");
    if (rows != lv->h) return fail(&ps, "map has %d rows, expected %d", rows, lv->h);
    if (autotile(&ps, lv)) return -1;
    for (int i = 0; i < 4; i++) {
        if (check_point(&ps, lv, lv->player_start[i], "player start")) return -1;
        if (check_point(&ps, lv, lv->bonus_spawn[i], "bonus spawn")) return -1;
    }
    if (check_point(&ps, lv, lv->bug_nest, "bug nest")) return -1;
    for (int i = 0; i < BUG_TYPES; i++)
        if (lv->bugs[i] < 0 || lv->bugs[i] > 32) return fail(&ps, "bug counts must be 0..32");
    return 0;
}

int level_load_file(LevelData *lv, const char *path, char *err, size_t errlen)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, errlen, "cannot open %s", path);
        return -1;
    }
    char buf[16384];
    size_t n = fread(buf, 1, sizeof buf, f);
    int too_big = !feof(f);
    fclose(f);
    if (too_big) {
        snprintf(err, errlen, "%s: file too large", path);
        return -1;
    }
    return level_parse(lv, buf, n, err, errlen);
}
