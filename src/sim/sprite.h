/* Sprite base: position, direction-based movement with wrap-around at the play bounds, and
 * frame animation. Port of the original Sprite class (Sprite_Update 0x406780 and friends).
 *
 * Animations are fixed per sprite kind and live in static tables, so a sprite only carries
 * small ids (kind, animation, frame), which the client uses to find the image to draw. */
#ifndef CAPMAN_SIM_SPRITE_H
#define CAPMAN_SIM_SPRITE_H

#include <stdbool.h>
#include <stdint.h>

#define SPRITE_ANIMS 10
#define DIRS 32 /* 0 = up, 8 = right, 16 = down, 24 = left */

/* 16.16 fixed point unit vectors, copied from the original (DIR_X 0x422268, DIR_Y 0x4222e8). */
extern const int32_t DIR_X[DIRS], DIR_Y[DIRS];

/* Images sprites are cut from. SHEET_BIGBANG_HALF is the bigbang sheet scaled to half size,
 * which the original builds at run time for the dynamite explosion. */
typedef enum SheetId {
    SHEET_PLAYER,
    SHEET_YELLOWBUGS,
    SHEET_REDBUGS,
    SHEET_BLUEBUGS,
    SHEET_WEAPONS,
    SHEET_BIGBANG,
    SHEET_BIGBANG_HALF,
    SHEET_COUNT
} SheetId;

typedef enum SpriteKind {
    SK_PLAYER,
    SK_BUG,
    SK_BULLET,
    SK_FUSE,        /* dynamite / nuke waiting to go off */
    SK_MINE_BANG,
    SK_BIG_BANG,    /* nuke */
    SK_DYNA_BANG,
    SK_MINE_SMOKE,
    SK_SMOKE,       /* dynamite and nuke debris */
    SK_BLOOD_SPLAT,
    SK_BLOOD_DROP,
    SK_COUNT
} SpriteKind;

typedef struct AnimDef {
    const uint8_t *frames;
    uint8_t count;
    uint8_t fps;
    bool loop;
    int16_t x0, y0, x1; /* source area: left, top, right; columns = (x1 - x0) / width */
} AnimDef;

typedef struct SpriteKindDef {
    uint8_t w, h;
    AnimDef anims[SPRITE_ANIMS];
} SpriteKindDef;

typedef struct SimBounds {
    int left, top, right, bottom;
} SimBounds;

typedef struct Sprite {
    float x, y;
    float vx, vy; /* velocity of the last update, px/s */
    float speed;  /* px/s */
    int dir;      /* 0..31 */
    uint8_t w, h;
    uint8_t kind;  /* SpriteKind */
    uint8_t sheet; /* SheetId */
    int16_t src_dy; /* added to the animation source rows (player colour) */
    uint8_t anim, frame;
    bool finished; /* a non-looping animation reached its last frame */
    bool visible, active;
    float anim_time; /* in frames */
} Sprite;

const SpriteKindDef *sprite_kind(SpriteKind k);

/* Sprite_ctor2 + Sprite_Init: everything cleared, animation 0, active and visible. */
void sprite_init(Sprite *s, SpriteKind kind, SheetId sheet);
void sprite_set_anim(Sprite *s, int anim);
/* Move by dir/speed, wrap at the bounds, advance the animation. Does nothing when inactive. */
void sprite_update(Sprite *s, float dt, const SimBounds *b);
/* Move dist px in direction dir. */
void sprite_nudge(Sprite *s, int dir, int dist);
/* RectOverlap 0x406d30: does the sprite's rectangle intersect (x, y, w, h)? */
bool sprite_overlaps(const Sprite *s, int x, int y, int w, int h);
/* Source rectangle of the current frame in the sprite's sheet. */
void sprite_src_rect(const Sprite *s, int *sx, int *sy);

/* __ftol: float to int, truncating towards zero, as every pixel lookup of the original does. */
static inline int ftol(double v) { return (int)v; }

#endif
