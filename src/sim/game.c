/* Port of the original's in-game logic. Each function names the original it comes from
 * (address in Capman.exe 1.01, names as in docs/symbols.tsv). The control flow, constants and
 * the order of random number draws follow the original, so a game played with the same seed
 * and inputs makes the same decisions. */
#include "sim/game.h"

#include <string.h>

/* ---- helpers ---------------------------------------------------------------------------- */

static void emit(Game *g, EventType type, int a, int x, int y)
{
    if (g->event_count >= SIM_MAX_EVENTS) return;
    GameEvent *e = &g->events[g->event_count++];
    e->type = (uint8_t)type;
    e->a = (uint8_t)a;
    e->x = (int16_t)x;
    e->y = (int16_t)y;
}

static void sound(Game *g, SoundId id) { emit(g, EV_SOUND, id, 0, 0); }

void game_clear_events(Game *g) { g->event_count = 0; }

/* MSVC rand() (0x41a10a). */
int game_rand(Game *g)
{
    g->rng = g->rng * 214013u + 2531011u;
    return (int)((g->rng >> 16) & 0x7fff);
}

/* RandRange 0x40b3a0 */
int game_rand_range(Game *g, int lo, int hi) { return game_rand(g) % (hi - lo + 1) + lo; }

#define RR(lo, hi) game_rand_range(g, lo, hi)

/* The original's timers test timeGetTime() as `since + ms < now`. With a millisecond clock
 * and a smooth frame rate that passes within a frame of `ms` (a chaingun under wine fires
 * every 104 ms, bonuses are tried every 2.00 s); on our 60 Hz steps the strict test would
 * always wait a whole extra step (116.7 ms, 2.017 s). So: true once ms have passed. */
static bool elapsed(const Game *g, uint32_t since, uint32_t ms) { return g->now_ms - since >= ms; }

static bool is_coop(const Game *g) { return g->opt.mode == MODE_COOP; }

/* Snd_Bounce 0x4172f0: picks one of 21 outcomes, only three of which make a sound. */
static void snd_bounce(Game *g)
{
    int r = RR(0, 20);
    if (r < 3) sound(g, (SoundId)(SND_BOUNCE1 + r));
}

static const SoundId BUG_DAMAGE[BUG_TYPES] = { SND_YELLOWBUG_DAMAGE1, SND_REDBUG_DAMAGE1, SND_BLUEBUG_DAMAGE1 };
static const SoundId BUG_DIE[BUG_TYPES] = { SND_YELLOWBUG_DIE, SND_REDBUG_DIE, SND_BLUEBUG_DIE };
static const SoundId BUG_BORN[BUG_TYPES] = { SND_YELLOWBUG_BORN, SND_REDBUG_BORN, SND_BLUEBUG_BORN };
static const SheetId BUG_SHEET[BUG_TYPES] = { SHEET_YELLOWBUGS, SHEET_REDBUGS, SHEET_BLUEBUGS };

/* ---- level geometry --------------------------------------------------------------------- */

/* Level_PixelToCell 0x40c970 */
static void pixel_to_cell(int px, int py, int *cx, int *cy)
{
    px -= SIM_ORIGIN_X;
    py -= SIM_ORIGIN_Y;
    *cx = px < 0 ? -1 : px / TILE_SIZE;
    *cy = py < 0 ? -1 : py / TILE_SIZE;
}

static bool cell_in_grid(const Game *g, int cx, int cy)
{
    return cx >= 0 && cx < g->level.w && cy >= 0 && cy < g->level.h;
}

/* Level_TileAtPixel 0x40c6e0 */
int game_tile_at(const Game *g, int px, int py)
{
    int cx, cy;
    pixel_to_cell(px, py, &cx, &cy);
    return cell_in_grid(g, cx, cy) ? g->tiles[cy][cx] : 0;
}

/* Level_IsWallAtPixel 0x40c7e0 */
bool game_wall_at(const Game *g, int px, int py) { return tile_is_wall((uint8_t)game_tile_at(g, px, py)); }

static bool wall(const Game *g, double px, double py) { return game_wall_at(g, ftol(px), ftol(py)); }

/* Level_SnapToCell 0x40c860: top-left pixel of the cell under (px, py). (The original wraps
 * negative offsets through 16 bits, which only happens in nonsense cases; this floors.) */
static void snap_to_cell(int px, int py, int *sx, int *sy)
{
    int dx = px - SIM_ORIGIN_X, dy = py - SIM_ORIGIN_Y;
    int cx = dx >= 0 ? dx / TILE_SIZE : -((-dx + TILE_SIZE - 1) / TILE_SIZE);
    int cy = dy >= 0 ? dy / TILE_SIZE : -((-dy + TILE_SIZE - 1) / TILE_SIZE);
    *sx = SIM_ORIGIN_X + cx * TILE_SIZE;
    *sy = SIM_ORIGIN_Y + cy * TILE_SIZE;
}

static int cell_px(int cx) { return SIM_ORIGIN_X + cx * TILE_SIZE; }
static int cell_py(int cy) { return SIM_ORIGIN_Y + cy * TILE_SIZE; }

static void set_tile(Game *g, int px, int py, uint8_t t)
{
    int cx, cy;
    pixel_to_cell(px, py, &cx, &cy);
    if (cell_in_grid(g, cx, cy)) g->tiles[cy][cx] = t;
}

/* ---- blood, explosions, fuses ----------------------------------------------------------- */

/* AddBlood 0x40b580: type 0 = splat (leaves a decal when its animation ends), 1 = drop. */
static void add_blood(Game *g, int x, int y, int type, int dir)
{
    if (!g->opt.blood) return;
    int slot = 0;
    while (slot < SIM_MAX_BLOOD && g->blood_alive[slot]) slot++;
    if (slot == SIM_MAX_BLOOD) return;
    Sprite *s = &g->blood[slot];
    if (type == 0) {
        sprite_init(s, SK_BLOOD_SPLAT, SHEET_WEAPONS);
    } else {
        int8_t d = (int8_t)(dir + RR(1, 2));
        if (d > 31) d = (int8_t)(d - ((unsigned)(int)d >> 5) * 32);
        sprite_init(s, SK_BLOOD_DROP, SHEET_WEAPONS);
        s->speed = (float)(RR(0, 50) + 100);
        s->dir = d;
    }
    s->x = (float)(uint16_t)x;
    s->y = (float)(uint16_t)y;
    g->blood_alive[slot] = true;
}

/* Level_GetWallColour 0x40cc40 (misnamed: it starts the nuke screen shake). */
static void start_shake(Game *g)
{
    g->shaking = true;
    g->shake_frames = 0;
}

/* Explosion_ctor 0x407370 and the Explosion_Add* helpers. */
static void explosion_init(Game *g, Explosion *e, int x, int y, int type, int owner)
{
    memset(e, 0, sizeof *e);
    e->present = true;
    e->type = (uint8_t)type;
    e->owner = (uint8_t)owner;
    SpriteKind smoke_kind = SK_SMOKE;
    float smoke_speed = 0;
    int sx = x, sy = y;
    switch (type) {
    case EXPLOSION_MINE:
        sound(g, SND_MINEBANG);
        sprite_init(&e->bang, SK_MINE_BANG, SHEET_WEAPONS);
        e->bang.x = (float)x;
        e->bang.y = (float)y;
        smoke_kind = SK_MINE_SMOKE;
        smoke_speed = 50;
        sx = x + 8;
        sy = y + 8;
        break;
    case EXPLOSION_NUKE:
        sound(g, SND_BIGBANG);
        start_shake(g);
        sprite_init(&e->bang, SK_BIG_BANG, SHEET_BIGBANG);
        e->bang.x = (float)(x - 52);
        e->bang.y = (float)(y - 52);
        smoke_speed = 250;
        break;
    case EXPLOSION_DYNAMITE:
        sound(g, SND_DYNYBANG);
        sprite_init(&e->bang, SK_DYNA_BANG, SHEET_BIGBANG_HALF);
        e->bang.x = (float)(x - 20);
        e->bang.y = (float)(y - 20);
        smoke_speed = 150;
        break;
    default:
        e->present = false;
        return;
    }
    for (int i = 0; i < SIM_SMOKE; i++) {
        Sprite *s = &e->smoke[i];
        sprite_init(s, smoke_kind, SHEET_WEAPONS);
        s->x = (float)sx;
        s->y = (float)sy;
        s->dir = i * 2;
        s->speed = smoke_speed;
        e->smoke_alive[i] = true;
    }
}

/* AddExplosion 0x40b3c0 */
static bool add_explosion(Game *g, int x, int y, int type, int owner)
{
    for (int i = 0; i < SIM_MAX_EFFECTS; i++)
        if (!g->effects[i].present) {
            explosion_init(g, &g->effects[i], (uint16_t)x, (uint16_t)y, type, owner);
            return true;
        }
    return false;
}

/* Explosion_Update 0x4074a0. Returns false when the explosion is over. */
static bool explosion_update(Game *g, Explosion *e)
{
    const SimBounds *b = &g->bounds;
    for (int i = 0; i < SIM_SMOKE; i++) {
        if (!e->smoke_alive[i]) continue;
        Sprite *s = &e->smoke[i];
        sprite_update(s, SIM_DT, b);
        if ((double)s->x + 4.0 < b->left || b->right < (double)s->x - 4.0 ||
            (double)s->y + 4.0 < b->top || b->bottom < (double)s->y - 4.0)
            e->smoke_alive[i] = false;
        else if (e->type == EXPLOSION_DYNAMITE && wall(g, (double)s->x + 12, (double)s->y + 12))
            e->smoke_alive[i] = false;
    }
    sprite_update(&e->bang, SIM_DT, b);
    return !e->bang.finished;
}

/* Level_AddBangSprite 0x40d090: type 1 = dynamite, 2 = nuke. Only slots 0..6 are used. */
static void add_fuse(Game *g, int x, int y, int type, int owner)
{
    for (int i = 0; i < 7; i++) {
        Fuse *f = &g->fuses[i];
        if (f->present) continue;
        sound(g, SND_FUSE);
        sprite_init(&f->spr, SK_FUSE, SHEET_WEAPONS);
        f->spr.x = (float)(uint16_t)x;
        f->spr.y = (float)(uint16_t)y;
        f->owner = (uint8_t)owner;
        f->present = true;
        if (type == 2) sprite_set_anim(&f->spr, 1);
        return;
    }
}

/* ---- level: capsules, mines, bonuses ---------------------------------------------------- */

/* Level_EatCapsule 0x40c9e0 */
static void eat_capsule(Game *g, int px, int py)
{
    int cx, cy;
    sound(g, SND_EAT);
    set_tile(g, px, py, TILE_EMPTY);
    g->capsules--;
    pixel_to_cell(px, py, &cx, &cy);
    emit(g, EV_CAPSULE_EATEN, 0, cx, cy);
    /* Level_EatCapsule 0x40c9e0 resets the new-bug count, but only inside its blood branch
     * (the jump at 0x40caa8 skips it with blood off) */
    if (g->opt.blood && is_coop(g)) g->timer_secs = 0;
}

/* Level_PlaceMine 0x40cc60 */
static bool place_mine(Game *g, int px, int py, int owner)
{
    int cx, cy;
    pixel_to_cell(px & 0xffff, py & 0xffff, &cx, &cy);
    if (!cell_in_grid(g, cx, cy)) return false;
    g->mine_owner[cy][cx] = (uint8_t)owner;
    if (g->tiles[cy][cx] == TILE_CAPSULE) g->capsules--;
    g->tiles[cy][cx] = TILE_MINE;
    emit(g, EV_MINE_PLACED, 0, cx, cy);
    return true;
}

/* Level_RemoveMine 0x40ce00: the mine goes off. Returns its owner. */
static int remove_mine(Game *g, int px, int py)
{
    int cx, cy, sx, sy;
    pixel_to_cell(px & 0xffff, py & 0xffff, &cx, &cy);
    if (!cell_in_grid(g, cx, cy)) return NOBODY;
    int owner = g->mine_owner[cy][cx];
    g->mine_owner[cy][cx] = 0;
    snap_to_cell(px, py, &sx, &sy);
    add_explosion(g, sx, sy, EXPLOSION_MINE, owner);
    g->tiles[cy][cx] = TILE_EMPTY;
    emit(g, EV_MINE_EXPLODED, 0, cx, cy);
    return owner;
}

/* Level_GetBonusSpawn 0x40cbf0 */
static void bonus_pixel(const Game *g, int slot, int *px, int *py)
{
    *px = cell_px(g->level.bonus_spawn[slot].x);
    *py = cell_py(g->level.bonus_spawn[slot].y);
}

static bool any_bonus(const Game *g)
{
    for (int i = 0; i < SIM_BONUS_SLOTS; i++)
        if (g->bonus[i].type) return true;
    return false;
}

/* Level_Update 0x40c200 */
static void level_update(Game *g)
{
    for (int i = 0; i < SIM_MAX_FUSES; i++) {
        Fuse *f = &g->fuses[i];
        if (!f->present) continue;
        sprite_update(&f->spr, SIM_DT, &g->bounds);
        if (!f->spr.finished) continue;
        int type = f->spr.anim == 0 ? EXPLOSION_DYNAMITE : EXPLOSION_NUKE;
        if (add_explosion(g, ftol(f->spr.x), ftol(f->spr.y), type, f->owner)) {
            emit(g, EV_SOUND_STOP, SND_FUSE, 0, 0);
            f->present = false;
        }
    }

    /* Dynamite and nukes set off the mines they cover. */
    for (int i = 0; i < SIM_MAX_EFFECTS; i++) {
        Explosion *e = &g->effects[i];
        if (!e->present || e->type == EXPLOSION_MINE) continue;
        int cx, cy;
        pixel_to_cell(ftol(e->bang.x), ftol(e->bang.y), &cx, &cy);
        int n = e->bang.w < 0x51 ? 3 : 5;
        for (int y = cy; y < cy + n; y++)
            for (int x = cx; x < cx + n; x++)
                if (cell_in_grid(g, x, y) && g->tiles[y][x] == TILE_MINE) remove_mine(g, cell_px(x), cell_py(y));
    }

    if (elapsed(g, g->last_bonus_try, 2000)) {
        int slot = RR(0, 3);
        if (g->level.bonus_spawn[slot].x != 0 && !g->bonus[slot].type) {
            int t = RR(0, 8);
            sound(g, SND_NEWBONUS); /* Level_SpawnBonus 0x40cfa0 */
            g->bonus[slot].type = (uint8_t)(t + 1);
            g->bonus[slot].age = 0;
        }
        g->last_bonus_try = g->now_ms;
    }
    for (int i = 0; i < SIM_BONUS_SLOTS; i++) {
        if (!g->bonus[i].type) continue;
        g->bonus[i].age++;
        if (15.0f / SIM_DT < (float)g->bonus[i].age) {
            sound(g, SND_BONUSGONE);
            g->bonus[i].type = 0; /* Level_RemoveBonus 0x40d010 */
        }
    }
}

/* The screen shake of Level_Draw 0x40c5c0; it draws random numbers, so it is simulated. */
static void level_shake(Game *g)
{
    g->shake_x = g->shake_y = 0;
    if (!g->shaking) return;
    if (g->shake_frames > 20) g->shaking = false;
    if (!g->shaking) return;
    g->shake_x = RR(-5, 5);
    g->shake_y = RR(-5, 5);
    g->shake_frames++;
}

/* ---- weapon ----------------------------------------------------------------------------- */

static void weapon_set_type(Weapon *w, int type);

/* Weapon_ctor 0x417990 */
static void weapon_init(Weapon *w)
{
    memset(w, 0, sizeof *w);
    for (int i = 0; i < SIM_BULLETS; i++) {
        Sprite *b = &w->bullets[i];
        sprite_init(b, SK_BULLET, SHEET_WEAPONS);
        b->speed = 250;
        b->active = false;
    }
    w->type = WEAPON_PISTOL;
    w->damage = 10;
    w->interval = 600;
}

/* Weapon_SetType 0x418010 */
static void weapon_set_type(Weapon *w, int type)
{
    static const uint32_t INTERVAL[3] = { 600, 700, 100 };
    if (type == w->type || type < 0 || type > 2) return;
    w->type = (uint8_t)type;
    w->interval = INTERVAL[type];
    w->damage = 10;
}

/* Weapon_Fire 0x417c00 */
static void weapon_fire(Game *g, Weapon *w, int x, int y, int dir)
{
    static const SoundId SOUND[3] = { SND_PISTOL, SND_SHOTGUN, SND_CHAINGUN };
    if (!elapsed(g, w->last_shot, w->interval)) return;
    w->last_shot = g->now_ms;
    sound(g, SOUND[w->type]);
    int n = w->type == WEAPON_SHOTGUN ? 4 : 1;
    for (int k = 0; k < n; k++) {
        Sprite *b = &w->bullets[w->next];
        if (b->active) continue;
        sprite_set_anim(b, w->type * 2 + (w->rubber ? 1 : 0));
        if (w->type != WEAPON_PISTOL) {
            x += RR(-5, 5);
            y += RR(-5, 5);
        }
        b->x = (float)((x & 0xffff) + 10);
        b->y = (float)((y & 0xffff) + 10);
        b->dir = (int16_t)dir;
        b->active = true;
        if (++w->next > 9) w->next = 0;
    }
}

/* Weapon_BulletHitWall 0x418070: a diagonal (bounced) bullet hits a wall. */
static void bullet_hit_wall(Game *g, Sprite *b)
{
    snd_bounce(g);
    int8_t d = (int8_t)b->dir;
    int8_t right = (int8_t)(d + 8), left = (int8_t)(d - 8);
    if (left < 0) left = (int8_t)(d + 24);
    if (right > 31) right = (int8_t)(d - 24);
    int ox = ftol(b->x), oy = ftol(b->y);
    sprite_nudge(b, left, 5);
    if (!wall(g, b->x, b->y)) {
        b->dir = left;
        return;
    }
    b->x = (float)ox;
    b->y = (float)oy;
    sprite_nudge(b, right, 5);
    if (!wall(g, b->x, b->y)) {
        b->dir = right;
        return;
    }
    int8_t back = (int8_t)(right + 8);
    if (back > 31) back = (int8_t)(right - 24);
    b->dir = back;
    sprite_nudge(b, back, 5);
}

/* Weapon_Update 0x417d40 */
static void weapon_update(Game *g, Weapon *w)
{
    for (int i = 0; i < SIM_BULLETS; i++) {
        Sprite *b = &w->bullets[i];
        if (!b->active) continue;
        sprite_update(b, SIM_DT, &g->bounds);
        bool gone = false;
        int bounce_a = -1, bounce_b = -1;
        switch (b->dir) {
        case 0: bounce_a = 0x14; bounce_b = 0x0c; break;
        case 8: bounce_a = 0x1c; bounce_b = 0x14; break;
        case 16: bounce_a = 0x1c; bounce_b = 0x04; break;
        case 24: bounce_a = 0x04; bounce_b = 0x0c; break;
        case 4: case 12: case 20: case 28:
            if (wall(g, b->x, b->y)) bullet_hit_wall(g, b);
            break;
        default: break;
        }
        if (bounce_a >= 0 && wall(g, b->x, b->y)) {
            if (!w->rubber) {
                gone = true;
            } else {
                b->dir = RR(0, 10) < 6 ? bounce_a : bounce_b;
                snd_bounce(g);
            }
        }
        if (b->finished || gone) b->active = false;
    }
}

/* The three blood drops of a bullet hit (Bug_CheckHits / Player_CheckHits). */
static void bullet_blood(Game *g, const Weapon *w, const Sprite *b)
{
    int8_t d = (int8_t)b->dir;
    int8_t dir = w->type == WEAPON_CHAINGUN ? (int8_t)(d - 1) : (int8_t)(d + 15);
    for (int k = 0; k < 3; k++) add_blood(g, ftol(b->x), ftol(b->y), 1, dir);
}

/* ---- player ----------------------------------------------------------------------------- */

/* The extra lives of Player_DrawStatus 0x4158a0 (co-op only): one per score band, at most
 * one per call. */
static void add_score(Game *g, Player *p, int points)
{
    p->score += points;
    if (!is_coop(g)) return;
    uint32_t u = (uint32_t)p->score;
    uint8_t band = u < 50000 ? 0 : u < 120000 ? 1 : u < 200000 ? 2 : u < 300000 ? 3 : u < 400000 ? 4 : u < 500000 ? 5 : 0;
    if (band > p->extra_lives) {
        p->extra_lives = band;
        p->lives++;
        emit(g, EV_MESSAGE, MSG_EXTRA_LIFE, 0, 0);
    }
}

static void player_take_damage(Game *g, Player *p, int amount, int attacker);

static CellPos player_start(const Game *g, int idx)
{
    CellPos c = g->level.player_start[idx];
    if (c.x || c.y) return c;
    for (int i = 0; i < 4; i++) /* fewer start points than players: share the first one */
        if (g->level.player_start[i].x || g->level.player_start[i].y) return g->level.player_start[i];
    return c;
}

/* Player_ctor 0x413cf0 */
static void player_init(Game *g, Player *p, int idx)
{
    memset(p, 0, sizeof *p);
    p->present = true;
    sprite_init(&p->spr, SK_PLAYER, SHEET_PLAYER);
    p->spr.src_dy = (int16_t)(idx * 96);
    p->attacker = NOBODY;
    p->base_speed = 100;
    p->health = 200;
    weapon_init(&p->weapon);
    p->lives = is_coop(g) ? 3 : 0;
    p->wish_dir = 1;
    p->spr.dir = 1;
    p->blinking = true;
}

/* Player_Spawn 0x4162a0: placed at the level start. */
static void player_spawn(Game *g, Player *p, int idx)
{
    CellPos c = player_start(g, idx);
    if (c.x || c.y) {
        p->spr.x = (float)cell_px(c.x);
        p->spr.y = (float)cell_py(c.y);
    } else {
        p->spr.x = p->spr.y = 0;
    }
    sprite_set_anim(&p->spr, 0);
    p->health = 200;
    p->base_speed = 100;
    p->wish_dir = 1;
    p->spr.dir = 1;
    p->spr.speed = 0;
    p->dying = p->hurt = false;
    p->firing = false;
    p->blinking = true;
    if (!is_coop(g)) {
        p->score = 0;
        p->lives = 0;
    }
    for (int i = 0; i < SIM_BULLETS; i++) p->weapon.bullets[i].active = false;
    p->weapon.rubber = false;
    weapon_set_type(&p->weapon, WEAPON_PISTOL);
    p->special = 0;
}

/* Player_Respawn 0x415cb0: back to the start after dying. */
static void player_respawn(Game *g, Player *p, int idx)
{
    sound(g, SND_PLAYER_BORN);
    CellPos c = player_start(g, idx);
    p->spr.x = (float)cell_px(c.x);
    p->spr.y = (float)cell_py(c.y);
    sprite_set_anim(&p->spr, 9);
    p->health = 200;
    p->base_speed = 100;
    p->weapon.rubber = false;
    weapon_set_type(&p->weapon, WEAPON_PISTOL);
}

/* Player_TakeDamage 0x4161a0 */
static void player_take_damage(Game *g, Player *p, int amount, int attacker)
{
    sound(g, SND_PLAYER_DAMAGE);
    p->attacker = (uint8_t)attacker;
    p->health = (int16_t)((uint16_t)p->health < amount ? 0 : p->health - amount);
    p->hurt = true;
}

/* Player_Die 0x415b00 */
static void player_die(Game *g, Player *p, int idx)
{
    sound(g, SND_PLAYER_DIE);
    add_blood(g, ftol(p->spr.x), ftol(p->spr.y), 0, 0);
    for (int k = 0; k < 10; k++) {
        int8_t d = (int8_t)(RR(-3, 3) + p->spr.dir);
        if (d < 0) d = (int8_t)(d + 32);
        if (d > 31) d = (int8_t)(d - 32);
        add_blood(g, ftol((double)p->spr.x + 12), ftol((double)p->spr.y + 12), 1, d);
    }
    if (is_coop(g)) {
        if (p->lives) p->lives--;
    } else {
        p->lives++;
    }
    p->health = 0;
    p->spr.speed = 0;
    p->special = 0;
    p->dying = true;
    sprite_set_anim(&p->spr, 8);
    p->firing = false;
    p->hurt = false;
    if (g->opt.mode == MODE_DEATHMATCH && p->attacker != NOBODY && p->attacker != idx &&
        p->attacker < SIM_MAX_PLAYERS && g->players[p->attacker].present)
        g->players[p->attacker].score++;
    p->attacker = NOBODY;
}

/* Player_DropMine 0x415db0: use the held mine, dynamite or nuke. */
static void player_drop(Game *g, Player *p, int idx)
{
    if (p->special != BONUS_MINE) {
        if (p->special == BONUS_DYNAMITE) add_fuse(g, ftol(p->spr.x), ftol(p->spr.y), 1, idx);
        if (p->special == BONUS_NUKE) add_fuse(g, ftol(p->spr.x), ftol(p->spr.y), 2, idx);
        p->special = 0;
        return;
    }
    double x = p->spr.x, y = p->spr.y;
    int mx, my;
    switch (p->spr.dir) { /* the mine goes on the cell behind the player */
    case 0: mx = ftol(x + 12); my = ftol(y + 36); break;
    case 8: mx = ftol(x + 12 - 24); my = ftol(y + 12); break;
    case 16: mx = ftol(x + 12); my = ftol(y + 12 - 24); break;
    case 24: mx = ftol(x + 36); my = ftol(y + 12); break;
    default: p->special = 0; return;
    }
    if (game_wall_at(g, mx, my)) return;
    if (place_mine(g, mx, my, idx)) p->special = 0;
}

/* Player_GotBonus 0x416020 */
static void player_got_bonus(Game *g, Player *p, int type)
{
    if (p->blinking) return;
    sound(g, SND_GOTBONUS);
    if (type < BONUS_MINE) {
        weapon_set_type(&p->weapon, type - 1);
        if (is_coop(g)) add_score(g, p, 100);
    } else if (type == BONUS_HEALTH) {
        p->health = (int16_t)(p->health + 100);
        if ((uint16_t)p->health > 350) p->health = 350;
        if (is_coop(g)) add_score(g, p, 300);
    } else {
        p->base_speed = 100;
        p->weapon.rubber = false;
        if (type == BONUS_RUBBER) p->weapon.rubber = true;
        else if (type == BONUS_SPEED) p->base_speed = 180;
        p->special = (uint8_t)type;
        p->spr.speed = p->base_speed;
        if (is_coop(g)) add_score(g, p, 200);
    }
}

/* Player_HandleFire 0x414720: read the keys. */
static void player_handle_keys(Game *g, Player *p, int idx, uint8_t in)
{
    if (in & IN_UP) p->wish_dir = 0;
    if (in & IN_RIGHT) p->wish_dir = 8;
    if (in & IN_DOWN) p->wish_dir = 16;
    if (in & IN_LEFT) p->wish_dir = 24;
    if ((in & IN_DROP) && p->special > 3 && p->special < 7) player_drop(g, p, idx);
    p->firing = (in & IN_FIRE) && p->spr.dir != 1;
}

/* Player_HandleMove 0x414820: turn into the wished direction when there is room. */
static void player_handle_move(const Game *g, Player *p)
{
    Sprite *s = &p->spr;
    int w = p->wish_dir;
    if (w == s->dir || w == 1 || p->dying) return;
    const SimBounds *b = &g->bounds;
    if (s->x < (float)(b->left - 20) || (float)(b->right - 4) < s->x) return;
    if (s->y < (float)(b->top - 20) || (float)(b->bottom - 4) < s->y) return;
    double x = s->x, y = s->y;
    int sx, sy;
    switch (w) {
    case 0:
        if (wall(g, x + 4, y - 4) || wall(g, x + 24 - 4, y - 4)) return;
        s->dir = 0;
        s->speed = p->base_speed;
        if (!wall(g, x + 12, y - 4) && (wall(g, x, y - 4) || wall(g, x + 24, y - 4))) {
            snap_to_cell(ftol(x + 12), ftol(y + 12), &sx, &sy);
            s->x = (float)sx;
        }
        break;
    case 8:
        if (wall(g, x + 28, y + 4) || wall(g, x + 28, y + 24 - 4)) return;
        s->dir = 8;
        s->speed = p->base_speed;
        if (!wall(g, x + 28, y + 12) && (wall(g, x + 28, y) || wall(g, x + 24, y + 24))) {
            snap_to_cell(ftol(x + 12), ftol(y + 12), &sx, &sy);
            s->y = (float)sy;
        }
        break;
    case 16:
        if (wall(g, x + 4, y + 28) || wall(g, x + 24 - 4, y + 28)) return;
        s->dir = 16;
        s->speed = p->base_speed;
        if (!wall(g, x + 12, y + 28) && (wall(g, x, y + 28) || wall(g, x + 24, y + 28))) {
            snap_to_cell(ftol(x + 12), ftol(y + 12), &sx, &sy);
            s->x = (float)sx;
        }
        break;
    case 24:
        if (wall(g, x - 4, y + 4) || wall(g, x - 4, y + 24 - 4)) return;
        s->dir = 24;
        s->speed = p->base_speed;
        if (!wall(g, x - 4, y + 12) && (wall(g, x - 4, y) || wall(g, x - 4, y + 24))) {
            snap_to_cell(ftol(x + 12), ftol(y + 12), &sx, &sy);
            s->y = (float)sy;
        }
        break;
    default: return;
    }
    sprite_set_anim(s, s->dir / 8);
}

/* Player_AlignToGrid? 0x414e80: keep the player in its corridor and stop it at walls. */
static void player_align(const Game *g, Player *p)
{
    Sprite *s = &p->spr;
    double x = s->x, y = s->y;
    int cx, cy;
    snap_to_cell(ftol(x + 12), ftol(y + 12), &cx, &cy);
    if (wall(g, x + 12, y + 12)) {
        /* pushed into a wall: back to the cell behind */
        switch (s->dir) {
        case 0: snap_to_cell(ftol(x + 12), ftol(y + 36), &cx, &cy); break;
        case 8: snap_to_cell(ftol(x - 12), ftol(y + 12), &cx, &cy); break;
        case 16: snap_to_cell(ftol(x + 12), ftol(y - 12), &cx, &cy); break;
        case 24: snap_to_cell(ftol(x + 36), ftol(y + 12), &cx, &cy); break;
        default: break;
        }
        s->x = (float)cx;
        s->y = (float)cy;
    } else if (wall(g, x, y + 12) || wall(g, x + 24, y + 12)) {
        s->x = (float)cx;
    } else if (wall(g, x + 12, y) || wall(g, x + 12, y + 24)) {
        s->y = (float)cy;
    }
    x = s->x;
    y = s->y;
    switch (s->dir) {
    case 0:
        if (wall(g, x + 6, y - 2) || wall(g, x + 18, y - 2)) {
            s->speed = 0;
            s->y = (float)cy;
        }
        break;
    case 8:
        if (wall(g, x + 26, y + 6) || wall(g, x + 26, y + 18)) {
            s->speed = 0;
            s->x = (float)cx;
        }
        break;
    case 16:
        if (wall(g, x + 6, y + 26) || wall(g, x + 18, y + 26)) {
            s->speed = 0;
            s->y = (float)cy;
        }
        break;
    case 24:
        if (wall(g, x - 2, y + 6) || wall(g, x - 2, y + 18)) {
            s->speed = 0;
            s->x = (float)cx;
        }
        break;
    default: break;
    }
}

/* Player_CheckPickups 0x415750 */
static void player_pickups(Game *g, Player *p)
{
    int px = ftol((double)p->spr.x + 12), py = ftol((double)p->spr.y + 12);
    if (game_tile_at(g, (int16_t)px, (int16_t)py) == TILE_MINE) {
        int owner = remove_mine(g, px, py);
        player_take_damage(g, p, 180, owner);
    }
    if (!any_bonus(g)) return;
    for (int i = 0; i < SIM_BONUS_SLOTS; i++) {
        if (!g->bonus[i].type) continue;
        int bx, by;
        bonus_pixel(g, i, &bx, &by);
        if (sprite_overlaps(&p->spr, bx, by, 24, 24)) {
            player_got_bonus(g, p, g->bonus[i].type);
            g->bonus[i].type = 0;
            return;
        }
    }
}

/* Player_CheckHits 0x415290 */
static void player_check_hits(Game *g, Player *p, int idx)
{
    for (int i = 0; i < SIM_MAX_EFFECTS; i++) {
        Explosion *e = &g->effects[i];
        if (!e->present) continue;
        if (e->type != EXPLOSION_MINE &&
            sprite_overlaps(&p->spr, ftol(e->bang.x), ftol(e->bang.y), e->bang.w, e->bang.h)) {
            p->health = 0;
            p->attacker = e->owner;
            return;
        }
        bool touching = false;
        if (e->type != EXPLOSION_MINE)
            for (int k = 0; k < SIM_SMOKE; k++) {
                if (!e->smoke_alive[k]) continue;
                if (sprite_overlaps(&p->spr, ftol(e->smoke[k].x), ftol(e->smoke[k].y), 24, 24)) {
                    touching = true;
                    if (!p->smoke_contact) {
                        player_take_damage(g, p, 50, e->owner);
                        p->smoke_contact = true;
                    }
                }
            }
        if (p->smoke_contact && !touching) p->smoke_contact = false;
    }

    bool touching = false;
    for (int i = 0; i < g->bug_count; i++) {
        Bug *bug = &g->bugs[i];
        if (sprite_overlaps(&p->spr, ftol((double)bug->spr.x + 5), ftol((double)bug->spr.y + 5), 19, 19) &&
            !bug->dying) {
            touching = true;
            if (!p->bug_contact) {
                player_take_damage(g, p, 50, NOBODY);
                p->bug_contact = true;
                p->bug_contact_time = g->now_ms;
            }
        }
        if (!bug->armed) continue;
        for (int k = 0; k < SIM_BULLETS; k++) {
            Sprite *b = &bug->weapon.bullets[k];
            if (!b->active) continue;
            if (sprite_overlaps(b, ftol(p->spr.x), ftol(p->spr.y), 24, 24) && !p->dying) {
                player_take_damage(g, p, bug->weapon.damage, NOBODY);
                bullet_blood(g, &bug->weapon, b);
                b->active = false;
            }
        }
    }
    if (p->bug_contact && !(touching && !elapsed(g, p->bug_contact_time, 1000))) p->bug_contact = false;

    for (int j = 0; j < SIM_MAX_PLAYERS; j++) {
        Player *o = &g->players[j];
        if (!o->present || j == idx) continue;
        for (int k = 0; k < SIM_BULLETS; k++) {
            Sprite *b = &o->weapon.bullets[k];
            if (!b->active) continue;
            if (sprite_overlaps(b, ftol(p->spr.x), ftol(p->spr.y), 24, 24)) {
                player_take_damage(g, p, o->weapon.damage, j);
                bullet_blood(g, &o->weapon, b);
                b->active = false;
            }
        }
    }
}

static bool nobody_in_play(const Game *g)
{
    for (int i = 0; i < SIM_MAX_PLAYERS; i++)
        if (g->players[i].present) return false;
    return true;
}

static void player_out(Game *g, int idx)
{
    emit(g, EV_PLAYER_OUT, idx, 0, 0);
    g->players[idx].present = false;
    if (nobody_in_play(g)) g->phase = PHASE_GAME_OVER;
}

/* Player_Update 0x414380 */
static void player_update(Game *g, int idx, uint8_t in)
{
    Player *p = &g->players[idx];
    Sprite *s = &p->spr;
    sprite_update(s, SIM_DT, &g->bounds);
    if (p->dying) {
        weapon_update(g, &p->weapon);
        if (s->anim == 8 && s->finished) {
            if (is_coop(g) && p->lives == 0) {
                player_out(g, idx);
                return;
            }
            player_respawn(g, p, idx);
            return;
        }
        if (s->anim != 9 || !s->finished) return;
        sprite_set_anim(s, 0);
        s->speed = 0;
        p->dying = p->hurt = false;
        p->wish_dir = 1;
        s->dir = 1;
        p->blinking = true;
        return;
    }
    if (p->blinking) {
        s->visible = !s->visible;
        if (s->dir != 1) {
            s->visible = true;
            p->blinking = false;
        }
    }
    if (p->firing) weapon_fire(g, &p->weapon, ftol(s->x), ftol(s->y), s->dir);
    if (p->health == 0) {
        player_die(g, p, idx);
        return;
    }
    player_handle_keys(g, p, idx, in);
    player_handle_move(g, p);
    player_pickups(g, p);
    if (!p->blinking) player_check_hits(g, p, idx);
    if (p->dying) return;
    player_align(g, p);
    int px = ftol((double)s->x + 12), py = ftol((double)s->y + 12);
    if (game_tile_at(g, (int16_t)px, (int16_t)py) == TILE_CAPSULE) {
        eat_capsule(g, px, py);
        if (g->opt.mode == MODE_EATMATCH) p->score += 1;
        if (is_coop(g)) add_score(g, p, 10);
    }
    weapon_update(g, &p->weapon);
    if (!p->hurt) return;
    int hurt_anim = -1;
    switch (s->dir) {
    case 0: hurt_anim = 4; break;
    case 8: hurt_anim = 5; break;
    case 16: hurt_anim = 6; break;
    case 24: hurt_anim = 7; break;
    default: break;
    }
    if (hurt_anim >= 0 && s->anim != hurt_anim) sprite_set_anim(s, hurt_anim);
    if (s->finished) {
        sprite_set_anim(s, s->dir / 8);
        p->hurt = false;
    }
}

/* ---- prediction (client side; not in the original) --------------------------------------- */

void game_player_motion(const Game *g, int idx, PlayerMotion *m)
{
    const Player *p = &g->players[idx];
    m->spr = p->spr;
    m->wish_dir = p->wish_dir;
    m->base_speed = p->base_speed;
    m->dying = p->dying;
    m->hurt = p->hurt;
    m->blinking = p->blinking;
}

void game_setup_walls(Game *g, const uint8_t tiles[LEVEL_H][LEVEL_MAX_W], int w, int h)
{
    memcpy(g->tiles, tiles, sizeof g->tiles);
    g->level.w = w;
    g->level.h = h;
    g->bounds.left = SIM_ORIGIN_X + 5;
    g->bounds.top = SIM_ORIGIN_Y + 5;
    g->bounds.right = SIM_ORIGIN_X + w * TILE_SIZE - 5;
    g->bounds.bottom = SIM_ORIGIN_Y + h * TILE_SIZE - 5;
}

/* player_update without firing, dying, pickups, hits and capsules. */
void game_predict_move(const Game *g, PlayerMotion *m, uint8_t in)
{
    Player p = { 0 };
    p.present = true;
    p.spr = m->spr;
    p.wish_dir = m->wish_dir;
    p.base_speed = m->base_speed;
    p.dying = m->dying;
    p.hurt = m->hurt;
    p.blinking = m->blinking;
    Sprite *s = &p.spr;
    sprite_update(s, SIM_DT, &g->bounds);
    if (!p.dying) {
        if (p.blinking) {
            s->visible = !s->visible;
            if (s->dir != 1) {
                s->visible = true;
                p.blinking = false;
            }
        }
        if (in & IN_UP) p.wish_dir = 0;
        if (in & IN_RIGHT) p.wish_dir = 8;
        if (in & IN_DOWN) p.wish_dir = 16;
        if (in & IN_LEFT) p.wish_dir = 24;
        player_handle_move(g, &p);
        player_align(g, &p);
        if (p.hurt) {
            int hurt_anim = s->dir == 0 ? 4 : s->dir == 8 ? 5 : s->dir == 16 ? 6 : s->dir == 24 ? 7 : -1;
            if (hurt_anim >= 0 && s->anim != hurt_anim) sprite_set_anim(s, hurt_anim);
            if (s->finished) {
                sprite_set_anim(s, s->dir / 8);
                p.hurt = false;
            }
        }
    }
    m->spr = p.spr;
    m->wish_dir = p.wish_dir;
    m->dying = p.dying;
    m->hurt = p.hurt;
    m->blinking = p.blinking;
}

/* ---- bug -------------------------------------------------------------------------------- */

/* Bug_ctor 0x401bf0 */
static void bug_init(Game *g, Bug *b, int type)
{
    memset(b, 0, sizeof *b);
    b->present = true;
    b->type = (uint8_t)type;
    sprite_init(&b->spr, SK_BUG, BUG_SHEET[type]);
    b->attacker = NOBODY;
    b->base_speed = 60;
    b->health = 100;
    b->spr.x = (float)cell_px(g->level.bug_nest.x);
    b->spr.y = (float)cell_py(g->level.bug_nest.y);
    if (type == g->wall_color) {
        weapon_init(&b->weapon);
        b->base_speed = 115;
        b->health = 200;
        b->armed = true;
    }
    b->wish_dir = 0xff;
    b->spr.dir = 0;
    b->spr.speed = b->base_speed;
}

/* Bug_Damage 0x4035e0 */
static void bug_damage(Game *g, Bug *b, int amount)
{
    sound(g, (SoundId)(BUG_DAMAGE[b->type] + RR(0, 2)));
    b->health -= amount & 0xffff;
    if (b->health < 0) b->health = 0;
    b->turning = true;
}

/* Bug_GotBonus 0x4034f0 (armed bugs pick up weapons and power-ups) */
static void bug_got_bonus(Game *g, Bug *b, int type)
{
    sound(g, SND_GOTBONUS);
    if (type < BONUS_MINE) {
        weapon_set_type(&b->weapon, type - 1);
        return;
    }
    if (type == BONUS_HEALTH) {
        b->health += 100;
        if (b->health > 350) b->health = 350;
        return;
    }
    b->base_speed = 115;
    b->weapon.rubber = false;
    if (type == BONUS_RUBBER) {
        b->weapon.rubber = true;
        b->spr.speed = b->base_speed;
        return;
    }
    if (type == BONUS_SPEED) b->base_speed = 175;
    b->spr.speed = b->base_speed;
}

/* Bug_Die 0x4032f0 */
static void bug_die(Game *g, Bug *b)
{
    sound(g, BUG_DIE[b->type]);
    add_blood(g, ftol(b->spr.x), ftol(b->spr.y), 0, 0);
    b->health = 0;
    for (int k = 0; k < 10; k++) {
        int8_t d = (int8_t)(RR(-3, 3) + b->spr.dir);
        if (d < 0) d = (int8_t)(d + 32);
        if (d > 31) d = (int8_t)(d - 32);
        add_blood(g, ftol((double)b->spr.x + 12), ftol((double)b->spr.y + 12), 1, d);
    }
    b->spr.speed = 0;
    b->spr.dir = 0;
    b->dying = true;
    sprite_set_anim(&b->spr, 8);
    b->firing = false;
    if (is_coop(g) && b->attacker < SIM_MAX_PLAYERS && g->players[b->attacker].present) {
        Player *p = &g->players[b->attacker];
        if (!b->armed) {
            add_score(g, p, 300);
        } else {
            add_score(g, p, 1000);
            emit(g, EV_MESSAGE, MSG_SCORE_1000, 0, 0);
        }
    }
    b->attacker = NOBODY;
}

/* Bug_Respawn 0x403450: death animation over, back to the nest. */
static void bug_respawn(Game *g, Bug *b)
{
    sound(g, BUG_BORN[b->type]);
    b->spr.x = (float)cell_px(g->level.bug_nest.x);
    b->spr.y = (float)cell_py(g->level.bug_nest.y);
    sprite_set_anim(&b->spr, 9);
    b->health = b->armed ? 200 : 100;
    b->base_speed = b->armed ? 115.0f : 60.0f;
    if (b->armed) {
        weapon_set_type(&b->weapon, WEAPON_PISTOL);
        b->weapon.rubber = false;
    }
}

/* Bug_RandomDecisions 0x402560 */
static void bug_decide(Game *g, Bug *b)
{
    if (RR(0, ftol((double)SIM_DT * 1000.0f)) == 1 && elapsed(g, b->last_decision, 2000)) {
        b->last_decision = g->now_ms;
        static const int DIR4[4] = { 0, 8, 16, 24 };
        int d = DIR4[RR(1, 4) - 1];
        if (b->spr.dir != d) b->wish_dir = (uint8_t)d;
    }
    if (b->armed && RR(0, 150) == 1) b->firing = true;
    if (!b->firing) return;
    if (RR(0, 50) == 0) b->firing = false;
}

/* Bug_TryTurn 0x4026d0 */
static void bug_try_turn(Game *g, Bug *b)
{
    Sprite *s = &b->spr;
    int w = b->wish_dir;
    if (w == s->dir || w == 0xff) return;
    const SimBounds *bd = &g->bounds;
    if (s->x < (float)(bd->left - 20) || (float)(bd->right - 4) < s->x) return;
    if (s->y < (float)(bd->top - 20) || (float)(bd->bottom - 4) < s->y) return;
    double x = s->x, y = s->y;
    switch (w) {
    case 0:
        if (wall(g, x + 1, y - 1) || wall(g, x + 24 - 1, y - 1)) return;
        break;
    case 8:
        if (wall(g, x + 25, y + 1) || wall(g, x + 25, y + 24 - 1)) return;
        break;
    case 16:
        if (wall(g, x + 1, y + 25) || wall(g, x + 24 - 1, y + 25)) return;
        break;
    case 24:
        if (wall(g, x - 1, y + 1) || wall(g, x - 1, y + 24 - 1)) return;
        break;
    default: return;
    }
    s->dir = w;
    sprite_set_anim(s, s->dir / 8);
    b->wish_dir = 0xff;
}

/* Bug_CheckTile 0x4029a0 */
static void bug_check_tile(Game *g, Bug *b)
{
    int px = ftol((double)b->spr.x + 12), py = ftol((double)b->spr.y + 12);
    if (game_tile_at(g, (int16_t)px, (int16_t)py) == TILE_MINE) {
        b->attacker = (uint8_t)remove_mine(g, px, py);
        bug_damage(g, b, 180);
    }
    if (!b->armed || !any_bonus(g)) return;
    for (int i = 0; i < SIM_BONUS_SLOTS; i++) {
        int t = g->bonus[i].type;
        if (!t || (t >= BONUS_MINE && t <= BONUS_NUKE)) continue;
        int bx, by;
        bonus_pixel(g, i, &bx, &by);
        if (sprite_overlaps(&b->spr, bx, by, 24, 24)) {
            bug_got_bonus(g, b, t);
            g->bonus[i].type = 0;
            return;
        }
    }
}

/* Bug_CheckHits 0x402aa0 */
static void bug_check_hits(Game *g, Bug *b)
{
    for (int i = 0; i < SIM_MAX_EFFECTS; i++) {
        Explosion *e = &g->effects[i];
        if (!e->present) continue;
        if (e->type != EXPLOSION_MINE &&
            sprite_overlaps(&b->spr, ftol(e->bang.x), ftol(e->bang.y), e->bang.w, e->bang.h)) {
            b->health = 0;
            b->attacker = e->owner;
            return;
        }
        bool touching = false;
        if (e->type != EXPLOSION_MINE)
            for (int k = 0; k < SIM_SMOKE; k++) {
                if (!e->smoke_alive[k]) continue;
                if (sprite_overlaps(&b->spr, ftol(e->smoke[k].x), ftol(e->smoke[k].y), 24, 24)) {
                    touching = true;
                    if (!b->smoke_contact) {
                        b->attacker = e->owner;
                        bug_damage(g, b, 50);
                        b->smoke_contact = true;
                    }
                }
            }
        if (b->smoke_contact && !touching) b->smoke_contact = false;
    }
    for (int j = 0; j < SIM_MAX_PLAYERS; j++) {
        Player *p = &g->players[j];
        if (!p->present) continue;
        for (int k = 0; k < SIM_BULLETS; k++) {
            Sprite *bl = &p->weapon.bullets[k];
            if (!bl->active) continue;
            if (sprite_overlaps(bl, ftol(b->spr.x), ftol(b->spr.y), 24, 24)) {
                b->attacker = (uint8_t)j;
                bug_damage(g, b, p->weapon.damage);
                bullet_blood(g, &p->weapon, bl);
                bl->active = false;
            }
        }
    }
}

/* Bug_Move 0x402d20: at a wall, stop on the cell and pick a free perpendicular direction. */
static void bug_move(Game *g, Bug *b)
{
    Sprite *s = &b->spr;
    int sx, sy;
    snap_to_cell(ftol((double)s->x + 12), ftol((double)s->y + 12), &sx, &sy);
    double x = s->x, y = s->y;
    bool w1, w2;
    switch (s->dir) {
    case 0:
        if (!wall(g, x + 1, y - 1) && !wall(g, x + 24 - 1, y - 1)) return;
        s->y = (float)sy;
        w1 = wall(g, x - 4, (double)sy + 12);   /* left */
        w2 = wall(g, x + 28, (double)s->y + 12); /* right */
        if (!w1) {
            if (!w2) {
                s->dir = RR(0, 1) ? 8 : 24;
                sprite_set_anim(s, s->dir / 8);
                return;
            }
            s->dir = 24;
        } else {
            if (w2) {
                s->dir = 16;
                sprite_set_anim(s, 2);
                return;
            }
            s->dir = 8;
        }
        break;
    case 8:
        if (!wall(g, x + 25, y + 1) && !wall(g, x + 25, y + 24 - 1)) return;
        s->x = (float)sx;
        w1 = wall(g, (double)s->x + 12, y - 4);  /* up */
        w2 = wall(g, (double)s->x + 12, y + 28); /* down */
        if (w1) {
            if (w2) {
                s->dir = 24;
                sprite_set_anim(s, 3);
                return;
            }
            s->dir = 16;
        } else {
            s->dir = !w2 ? (RR(0, 1) ? 16 : 0) : 0;
        }
        break;
    case 16:
        if (!wall(g, x + 1, y + 25) && !wall(g, x + 24 - 1, y + 25)) return;
        s->y = (float)sy;
        w1 = wall(g, x - 4, (double)sy + 12);
        w2 = wall(g, x + 28, (double)s->y + 12);
        if (w1) {
            if (w2) {
                s->dir = 0;
                sprite_set_anim(s, 0);
                return;
            }
            s->dir = 8;
        } else {
            s->dir = w2 ? 24 : (RR(0, 1) ? 8 : 24);
        }
        break;
    case 24:
        if (!wall(g, x - 1, y + 1) && !wall(g, x - 1, y + 24 - 1)) return;
        s->x = (float)sx;
        w1 = wall(g, (double)s->x + 12, y - 4);
        w2 = wall(g, (double)s->x + 12, y + 28);
        if (w1) {
            if (w2) {
                s->dir = 8;
                sprite_set_anim(s, 1);
                return;
            }
            s->dir = 16;
        } else {
            s->dir = !w2 ? (RR(0, 1) ? 16 : 0) : 0;
        }
        break;
    default: return;
    }
    sprite_set_anim(s, s->dir / 8);
}

/* Bug_Update 0x402360 */
static void bug_update(Game *g, Bug *b)
{
    Sprite *s = &b->spr;
    sprite_update(s, SIM_DT, &g->bounds);
    if (b->dying) {
        if (b->armed) weapon_update(g, &b->weapon);
        if (s->anim == 8 && s->finished) {
            bug_respawn(g, b);
            return;
        }
        if (s->anim != 9 || !s->finished) return;
        sprite_set_anim(s, 0);
        b->wish_dir = 0xff;
        s->dir = 0;
        s->speed = b->base_speed;
        b->dying = false;
        b->turning = false;
        return;
    }
    if (b->firing && b->armed) weapon_fire(g, &b->weapon, ftol(s->x), ftol(s->y), s->dir);
    if (b->health < 1) {
        bug_die(g, b);
        return;
    }
    bug_decide(g, b);
    bug_check_tile(g, b);
    bug_try_turn(g, b);
    bug_move(g, b);
    bug_check_hits(g, b);
    if (b->armed) weapon_update(g, &b->weapon);
    if (!b->turning) return;
    int hurt_anim = -1;
    switch (s->dir) {
    case 0: hurt_anim = 4; break;
    case 8: hurt_anim = 5; break;
    case 16: hurt_anim = 6; break;
    case 24: hurt_anim = 7; break;
    default: break;
    }
    if (hurt_anim >= 0 && s->anim != hurt_anim) sprite_set_anim(s, hurt_anim);
    if (s->finished) {
        if (s->dir == 0) sprite_set_anim(s, 0);
        if (s->dir == 8) sprite_set_anim(s, 1);
        if (s->dir == 16) sprite_set_anim(s, 2);
        if (s->dir == 24) sprite_set_anim(s, 3);
        b->turning = false;
    }
}

/* ---- game ------------------------------------------------------------------------------- */

void game_init(Game *g, const GameOptions *opt, uint32_t seed)
{
    memset(g, 0, sizeof *g);
    g->opt = *opt;
    g->rng = seed;
    g->wall_color = WALL_YELLOW;
    g->phase = PHASE_READY;
}

void game_add_player(Game *g, int idx)
{
    if (idx < 0 || idx >= SIM_MAX_PLAYERS || g->players[idx].present) return;
    player_init(g, &g->players[idx], idx);
    if (g->level.w) player_spawn(g, &g->players[idx], idx);
}

void game_remove_player(Game *g, int idx)
{
    if (idx >= 0 && idx < SIM_MAX_PLAYERS) g->players[idx].present = false;
}

/* CreateBugs 0x409cd0: red first, then blue, then yellow. */
static void create_bugs(Game *g)
{
    static const int ORDER[3] = { BUG_RED, BUG_BLUE, BUG_YELLOW };
    g->bug_count = 0;
    if (!g->opt.bugs) return;
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < g->level.bugs[ORDER[k]] && g->bug_count < SIM_MAX_BUGS; i++)
            bug_init(g, &g->bugs[g->bug_count++], ORDER[k]);
}

/* StartGameObjects 0x409f70 / ChangeLevel 0x40a2e0 with Level_Start 0x40bf50. */
void game_start_level(Game *g, const LevelData *lv)
{
    int color = RR(0, 2);
    g->level = *lv;
    g->wall_color = lv->wall_color >= 0 ? lv->wall_color : color;
    memcpy(g->tiles, lv->tiles, sizeof g->tiles);
    memset(g->mine_owner, 0, sizeof g->mine_owner);
    memset(g->bonus, 0, sizeof g->bonus);
    memset(g->fuses, 0, sizeof g->fuses);
    memset(g->effects, 0, sizeof g->effects);
    memset(g->blood_alive, 0, sizeof g->blood_alive);
    memset(g->bugs, 0, sizeof g->bugs);
    g->shaking = false;
    g->shake_frames = g->shake_x = g->shake_y = 0;
    g->capsules = 0;
    g->timer_steps = 0;
    g->timer_secs = 0;
    for (int y = 0; y < lv->h; y++)
        for (int x = 0; x < lv->w; x++) {
            uint8_t *t = &g->tiles[y][x];
            if (*t == TILE_CAPSULE && g->opt.mode == MODE_DEATHMATCH) *t = TILE_EMPTY;
            if (*t == TILE_CAPSULE) g->capsules++;
            if (*t == TILE_MINE) g->mine_owner[y][x] = NOBODY;
        }
    g->bounds.left = SIM_ORIGIN_X + 5;
    g->bounds.top = SIM_ORIGIN_Y + 5;
    g->bounds.right = SIM_ORIGIN_X + lv->w * TILE_SIZE - 5;
    g->bounds.bottom = SIM_ORIGIN_Y + lv->h * TILE_SIZE - 5;
    for (int i = 0; i < SIM_MAX_PLAYERS; i++)
        if (g->players[i].present) player_spawn(g, &g->players[i], i);
    create_bugs(g);
    g->phase = g->opt.mode == MODE_COOP ? PHASE_READY : PHASE_PLAYING;
}

void game_begin(Game *g)
{
    if (g->phase == PHASE_READY) g->phase = PHASE_PLAYING;
    game_restart_timer(g);
}

void game_restart_timer(Game *g) { g->timer_steps = 0; }

/* RecreateBugs? 0x40b4a0: one more bug of a random colour, up to 24. */
static void recreate_bug(Game *g)
{
    if (g->bug_count > 23) return;
    int type = RR(0, 2);
    static const SoundId BORN[3] = { SND_YELLOWBUG_BORN, SND_REDBUG_BORN, SND_BLUEBUG_BORN };
    sound(g, BORN[type]);
    bug_init(g, &g->bugs[g->bug_count++], type);
}

/* The WM_TIMER branch of WndProc 0x408a80, every 5 s. */
static void timer_tick(Game *g)
{
    if (g->opt.mode == MODE_DEATHMATCH) {
        int limit = (g->opt.dm_minutes ? g->opt.dm_minutes : 4) * 60;
        g->timer_secs += 5;
        if (g->timer_secs == limit - 10) emit(g, EV_MESSAGE, MSG_NEW_LEVEL_10, 0, 0);
        if (g->timer_secs == limit - 5) emit(g, EV_MESSAGE, MSG_NEW_LEVEL_5, 0, 0);
        if (g->timer_secs >= limit) {
            g->phase = PHASE_LEVEL_COMPLETE; /* Level_Complete 0x40a240 */
            g->timer_secs = 0;
        }
    } else if (is_coop(g) && g->opt.bugs) {
        g->timer_secs += 5;
        if (g->timer_secs == 20) emit(g, EV_MESSAGE, MSG_NEW_BUG_10, 0, 0);
        if (g->timer_secs == 25) emit(g, EV_MESSAGE, MSG_NEW_BUG_5, 0, 0);
        if (g->timer_secs >= 30) {
            recreate_bug(g);
            g->timer_secs = 0;
        }
    }
}

/* Game_Frame 0x409a00 */
void game_step(Game *g, const uint8_t input[SIM_MAX_PLAYERS])
{
    if (g->phase != PHASE_PLAYING) return;
    if (is_coop(g) && nobody_in_play(g)) { /* the last one in play left (game_remove_player), the others are out */
        g->phase = PHASE_GAME_OVER;
        return;
    }
    g->tick++;
    g->now_ms = (uint32_t)((uint64_t)g->tick * 1000 / SIM_HZ);

    level_update(g);
    level_shake(g);
    for (int i = 0; i < SIM_MAX_BLOOD; i++) {
        if (!g->blood_alive[i]) continue;
        Sprite *s = &g->blood[i];
        sprite_update(s, SIM_DT, &g->bounds);
        if (s->finished) {
            if (s->w == 24) emit(g, EV_BLOOD_DECAL, 0, ftol(s->x), ftol(s->y)); /* Level_BlastWall? 0x40d300 */
            g->blood_alive[i] = false;
        }
    }
    for (int i = 0; i < SIM_MAX_PLAYERS; i++)
        if (g->players[i].present) player_update(g, i, input ? input[i] : 0);
    for (int i = 0; i < g->bug_count; i++)
        if (g->bugs[i].present) bug_update(g, &g->bugs[i]);
    for (int i = 0; i < SIM_MAX_EFFECTS; i++)
        if (g->effects[i].present && !explosion_update(g, &g->effects[i])) g->effects[i].present = false;
    if (g->capsules == 0 && g->opt.mode != MODE_DEATHMATCH && g->phase == PHASE_PLAYING) {
        g->phase = PHASE_LEVEL_COMPLETE;
        g->timer_secs = 0; /* Level_Complete 0x40a240 */
    }
    if (g->phase == PHASE_PLAYING && ++g->timer_steps >= 5 * SIM_HZ) {
        g->timer_steps = 0;
        timer_tick(g);
    }
}
