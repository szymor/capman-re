#include "sim/sprite.h"

#include <string.h>

const int32_t DIR_X[DIRS] = {
    0, 12785, 25080, 36410, 46341, 54491, 60547, 64277, 65536, 64277, 60547,
    54491, 46341, 36410, 25080, 12785, 0, -12785, -25080, -36410, -46341, -54491,
    -60547, -64277, -65536, -64277, -60547, -54491, -46341, -36410, -25080, -12785,
};
const int32_t DIR_Y[DIRS] = {
    -65536, -64277, -60547, -54491, -46341, -36410, -25080, -12785, 0, 12785, 25080,
    36410, 46341, 54491, 60547, 64277, 65536, 64277, 60547, 54491, 46341, 36410,
    25080, 12785, 0, -12785, -25080, -36410, -46341, -54491, -60547, -64277,
};

/* Frame sequences, as set up by the constructors of the original. */
static const uint8_t SEQ_0_11[12] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
static const uint8_t SEQ_ZERO[5] = { 0 };
static const uint8_t PLAYER_WALK[8] = { 0, 1, 2, 3, 4, 3, 2, 1 };
static const uint8_t PLAYER_HURT[5] = { 0, 1, 2, 1, 0 };
static const uint8_t BUG_WALK[18] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 8, 7, 6, 5, 4, 3, 2, 1 };
static const uint8_t BUG_TURN[4] = { 0, 1, 2, 0 };
static const uint8_t BUG_DEATH[64] = { 0, 1, 2, 3, 4, 5, 6, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7,
                                       7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7,
                                       7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7 };
static const uint8_t BUG_BORN[24] = { 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 0, 1, 1, 2, 2, 3, 3 };
static const uint8_t FUSE[20] = { 0, 1, 0, 1, 2, 3, 2, 3, 4, 5, 4, 5, 6, 7, 6, 7, 8, 9, 8, 9 };

#define ANIM(seq, n, fps, loop, x0, y0, x1) { seq, n, fps, loop, x0, y0, x1 }

static const SpriteKindDef KINDS[SK_COUNT] = {
    /* Player_ctor 0x413cf0; rows are offset by 96 px per player (src_dy) */
    [SK_PLAYER] = { 24, 24, {
        ANIM(PLAYER_WALK, 8, 15, true, 0, 0, 120),     /* walk up */
        ANIM(PLAYER_WALK, 8, 15, true, 120, 0, 240),   /* right */
        ANIM(PLAYER_WALK, 8, 15, true, 0, 24, 120),    /* down */
        ANIM(PLAYER_WALK, 8, 15, true, 120, 24, 240),  /* left */
        ANIM(PLAYER_HURT, 5, 10, false, 0, 48, 72),    /* hurt, per direction */
        ANIM(PLAYER_HURT, 5, 10, false, 72, 48, 144),
        ANIM(PLAYER_HURT, 5, 10, false, 144, 48, 216),
        ANIM(PLAYER_HURT, 5, 10, false, 216, 48, 288),
        ANIM(SEQ_0_11, 7, 10, false, 96, 72, 264),     /* death */
        ANIM(SEQ_0_11, 4, 8, false, 0, 72, 96),        /* born */
    } },
    /* Bug_ctor 0x401bf0 */
    [SK_BUG] = { 24, 24, {
        ANIM(BUG_WALK, 18, 15, true, 0, 0, 240),
        ANIM(BUG_WALK, 18, 15, true, 0, 24, 240),
        ANIM(BUG_WALK, 18, 15, true, 0, 48, 240),
        ANIM(BUG_WALK, 18, 15, true, 0, 72, 240),
        ANIM(BUG_TURN, 4, 10, false, 0, 96, 72),
        ANIM(BUG_TURN, 4, 10, false, 72, 96, 144),
        ANIM(BUG_TURN, 4, 10, false, 144, 96, 216),
        ANIM(BUG_TURN, 4, 10, false, 0, 120, 72),
        ANIM(BUG_DEATH, 64, 12, false, 72, 120, 240),
        ANIM(BUG_BORN, 24, 10, false, 48, 0, 72),
    } },
    /* Weapon_ctor 0x417990: animation = type * 2 + rubber; its length is the bullet's range */
    [SK_BULLET] = { 3, 3, {
        ANIM(SEQ_ZERO, 5, 8, false, 0, 120, 3),
        ANIM(SEQ_ZERO, 5, 7, false, 3, 120, 6),
        ANIM(SEQ_ZERO, 5, 6, false, 0, 120, 3),
        ANIM(SEQ_ZERO, 5, 5, false, 3, 120, 6),
        ANIM(SEQ_ZERO, 5, 5, false, 0, 120, 3),
        ANIM(SEQ_ZERO, 5, 4, false, 3, 120, 6),
    } },
    /* Level_AddBangSprite 0x40d090: 0 = dynamite, 1 = nuke */
    [SK_FUSE] = { 24, 24, {
        ANIM(FUSE, 20, 8, false, 0, 0, 240),
        ANIM(FUSE, 20, 5, false, 0, 24, 240),
    } },
    [SK_MINE_BANG] = { 24, 24, { ANIM(SEQ_0_11, 12, 15, false, 0, 48, 240) } },
    [SK_BIG_BANG] = { 128, 128, { ANIM(SEQ_0_11, 12, 15, false, 0, 0, 512) } },
    [SK_DYNA_BANG] = { 64, 64, { ANIM(SEQ_0_11, 12, 15, false, 0, 0, 256) } },
    [SK_MINE_SMOKE] = { 10, 10, { ANIM(SEQ_0_11, 8, 12, false, 5, 120, 85) } },
    [SK_SMOKE] = { 24, 24, { ANIM(SEQ_0_11, 8, 12, false, 48, 72, 240) } },
    /* AddBlood 0x40b580 */
    [SK_BLOOD_SPLAT] = { 24, 24, { ANIM(SEQ_0_11, 5, 7, false, 96, 120, 216) } },
    [SK_BLOOD_DROP] = { 2, 2, { ANIM(SEQ_ZERO, 5, 20, false, 0, 123, 2) } },
};

const SpriteKindDef *sprite_kind(SpriteKind k) { return &KINDS[k]; }

void sprite_init(Sprite *s, SpriteKind kind, SheetId sheet)
{
    memset(s, 0, sizeof *s);
    s->kind = (uint8_t)kind;
    s->sheet = (uint8_t)sheet;
    s->w = KINDS[kind].w;
    s->h = KINDS[kind].h;
    s->active = s->visible = true;
}

void sprite_set_anim(Sprite *s, int anim)
{
    if (anim < 0 || anim >= SPRITE_ANIMS) return;
    s->anim = (uint8_t)anim;
    s->finished = false;
    s->frame = 0;
    s->anim_time = 0;
}

void sprite_update(Sprite *s, float dt, const SimBounds *b)
{
    if (!s->active) return;
    /* The original computes in x87 extended precision and rounds when storing a float. */
    s->vx = (float)((double)DIR_X[s->dir] * s->speed * (1.0 / 65536));
    s->vy = (float)((double)DIR_Y[s->dir] * s->speed * (1.0 / 65536));
    s->x = (float)((double)dt * s->vx + s->x);
    s->y = (float)((double)dt * s->vy + s->y);
    float x = s->x, y = s->y;
    if ((float)b->right < x) s->x = (float)(b->left - s->w);
    if ((float)b->bottom < y) s->y = (float)(b->top - s->h);
    if (s->x < (float)(b->left - s->w)) s->x = (float)b->right;
    if (s->y < (float)(b->top - s->h)) s->y = (float)b->bottom;

    const AnimDef *a = &KINDS[s->kind].anims[s->anim];
    s->anim_time = (float)((double)a->fps * dt + s->anim_time);
    int f = ftol(s->anim_time);
    uint8_t last = a->count ? (uint8_t)(a->count - 1) : 0;
    s->frame = (uint8_t)f;
    if ((uint8_t)f > last) {
        if (a->loop) {
            s->anim_time = 0;
            s->frame = 0;
            return;
        }
        s->frame = last;
        s->finished = true;
        s->anim_time = last;
    }
}

void sprite_nudge(Sprite *s, int dir, int dist)
{
    s->x = (float)((double)DIR_X[dir & 31] * dist * (1.0 / 65536) + s->x);
    s->y = (float)((double)DIR_Y[dir & 31] * dist * (1.0 / 65536) + s->y);
}

bool sprite_overlaps(const Sprite *s, int x, int y, int w, int h)
{
    int l = ftol(s->x), t = ftol(s->y);
    int r = ftol((double)s->w + s->x), btm = ftol((double)s->h + s->y);
    int l2 = x, t2 = y, r2 = x + (w & 0xff), b2 = y + (h & 0xff);
    int il = l > l2 ? l : l2, ir = r < r2 ? r : r2;
    int it = t > t2 ? t : t2, ib = btm < b2 ? btm : b2;
    return il < ir && it < ib; /* IntersectRect: non-empty intersection */
}

void sprite_src_rect(const Sprite *s, int *sx, int *sy)
{
    const AnimDef *a = &KINDS[s->kind].anims[s->anim];
    int cols = (a->x1 - a->x0) / s->w;
    if (cols < 1) cols = 1;
    int f = a->frames ? a->frames[s->frame < a->count ? s->frame : a->count - 1] : 0;
    *sx = a->x0 + (f % cols) * s->w;
    *sy = a->y0 + s->src_dy + (f / cols) * s->h;
}
