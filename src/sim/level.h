/* Level data: the text level format (docs/formats.md) parsed into tile codes of the original
 * game. Pure C, no SDL. */
#ifndef CAPMAN_SIM_LEVEL_H
#define CAPMAN_SIM_LEVEL_H

#include <stddef.h>
#include <stdint.h>

#define TILE_SIZE     24  /* px */
#define LEVEL_MAX_W   32  /* columns */
#define LEVEL_H       24  /* rows, fixed (as in the original) */
#define LEVEL_NAME_MAX 64

/* Tile codes, identical to the original .lev files. 1..15 are wall pieces whose value is also
 * the column in the tiles sheet. */
enum {
    TILE_EMPTY   = 0x00,
    TILE_WALL_FIRST = 0x01,
    TILE_WALL_LAST  = 0x0f,
    TILE_CAPSULE = 0x10,
    TILE_MINE    = 0x14,
};

enum { BUG_YELLOW, BUG_RED, BUG_BLUE, BUG_TYPES };
enum { WALL_RANDOM = -1, WALL_YELLOW = 0, WALL_RED = 1, WALL_BLUE = 2 };

typedef struct CellPos {
    int x, y; /* (0, 0) means unused, as in the original */
} CellPos;

typedef struct LevelData {
    char name[LEVEL_NAME_MAX];
    int w, h;
    uint8_t tiles[LEVEL_H][LEVEL_MAX_W];
    int bugs[BUG_TYPES];
    CellPos player_start[4];
    CellPos bug_nest;
    CellPos bonus_spawn[4];
    int wall_color; /* WALL_RANDOM or 0..2 */
} LevelData;

static inline int tile_is_wall(uint8_t t) { return t >= TILE_WALL_FIRST && t <= TILE_WALL_LAST; }

/* Parse a level from UTF-8 text. Returns 0 on success; on failure returns -1 and writes a
 * message (with line number) to err. */
int level_parse(LevelData *lv, const char *text, size_t len, char *err, size_t errlen);

/* Read and parse a level file. */
int level_load_file(LevelData *lv, const char *path, char *err, size_t errlen);

#endif
