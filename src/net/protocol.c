#include "net/protocol.h"

/* ---- views -------------------------------------------------------------------------- */

/* Sprite ids: one range per kind of game object, in slot order. */
enum {
    ID_FUSE = 0,
    ID_BLOOD = ID_FUSE + SIM_MAX_FUSES,
    ID_PLAYER = ID_BLOOD + SIM_MAX_BLOOD,
    ID_PLAYER_BULLET = ID_PLAYER + SIM_MAX_PLAYERS,
    ID_BUG = ID_PLAYER_BULLET + SIM_MAX_PLAYERS * SIM_BULLETS,
    ID_BUG_BULLET = ID_BUG + SIM_MAX_BUGS,
    ID_EFFECT = ID_BUG_BULLET + SIM_MAX_BUGS * SIM_BULLETS,
    ID_END = ID_EFFECT + SIM_MAX_EFFECTS * (1 + SIM_SMOKE),
};
_Static_assert(ID_END == VIEW_MAX_SPRITES, "sprite id ranges");

void view_level_from_game(ViewLevel *vl, const Game *g, int level_no)
{
    memset(vl, 0, sizeof *vl);
    vl->no = (uint8_t)level_no;
    vl->mode = (uint8_t)g->opt.mode;
    memcpy(vl->name, g->level.name, sizeof vl->name);
    vl->name[sizeof vl->name - 1] = 0;
    vl->w = (uint8_t)g->level.w;
    vl->h = (uint8_t)g->level.h;
    vl->wall_color = (uint8_t)g->wall_color;
    memcpy(vl->tiles, g->tiles, sizeof vl->tiles);
    memcpy(vl->bonus_spawn, g->level.bonus_spawn, sizeof vl->bonus_spawn);
}

static void add(View *v, int id, const Sprite *s, uint8_t flags)
{
    if (!s->visible || !s->active || v->sprite_count >= VIEW_MAX_SPRITES) return;
    int sx, sy;
    sprite_src_rect(s, &sx, &sy);
    ViewSprite *o = &v->sprites[v->sprite_count++];
    o->id = (uint16_t)id;
    o->sheet = s->sheet;
    o->flags = flags;
    o->sx = (uint16_t)sx;
    o->sy = (uint16_t)sy;
    o->w = s->w;
    o->h = s->h;
    o->x = (int16_t)ftol(s->x);
    o->y = (int16_t)ftol(s->y);
}

static void add_weapon(View *v, int id, const Weapon *w)
{
    for (int i = 0; i < SIM_BULLETS; i++)
        if (w->bullets[i].active) add(v, id + i, &w->bullets[i], 0);
}

/* The drawing order of Game_Frame 0x409a00 (fuses and blood are the original's projectiles). */
void view_from_game(View *v, const Game *g)
{
    v->phase = (uint8_t)g->phase;
    v->shake_x = (int8_t)g->shake_x;
    v->shake_y = (int8_t)g->shake_y;
    for (int i = 0; i < SIM_MAX_PLAYERS; i++) {
        const Player *p = &g->players[i];
        ViewPlayer *o = &v->players[i];
        o->present = p->present;
        o->weapon = p->weapon.type;
        o->special = p->special;
        o->health = p->health;
        o->lives = p->lives;
        o->score = p->score;
    }
    for (int i = 0; i < SIM_BONUS_SLOTS; i++) v->bonus[i] = g->bonus[i].type;

    v->sprite_count = 0;
    for (int i = 0; i < SIM_MAX_FUSES; i++)
        if (g->fuses[i].present) add(v, ID_FUSE + i, &g->fuses[i].spr, 0);
    for (int i = 0; i < SIM_MAX_BLOOD; i++)
        if (g->blood_alive[i]) add(v, ID_BLOOD + i, &g->blood[i], 0);
    for (int i = 0; i < SIM_MAX_PLAYERS; i++) {
        if (!g->players[i].present) continue;
        add(v, ID_PLAYER + i, &g->players[i].spr, 0);
        add_weapon(v, ID_PLAYER_BULLET + i * SIM_BULLETS, &g->players[i].weapon);
    }
    for (int i = 0; i < g->bug_count; i++) {
        add(v, ID_BUG + i, &g->bugs[i].spr, 0);
        if (g->bugs[i].armed) add_weapon(v, ID_BUG_BULLET + i * SIM_BULLETS, &g->bugs[i].weapon);
    }
    for (int i = 0; i < SIM_MAX_EFFECTS; i++) {
        const Explosion *e = &g->effects[i];
        if (!e->present) continue;
        int id = ID_EFFECT + i * (1 + SIM_SMOKE);
        for (int k = 0; k < SIM_SMOKE; k++)
            if (e->smoke_alive[k]) add(v, id + 1 + k, &e->smoke[k], 0);
        add(v, id, &e->bang, VS_HALF);
    }
}

bool event_is_level_event(const GameEvent *e)
{
    return e->type == EV_CAPSULE_EATEN || e->type == EV_MINE_PLACED || e->type == EV_MINE_EXPLODED ||
           e->type == EV_BLOOD_DECAL;
}

/* ---- encoders ----------------------------------------------------------------------- */

static size_t done(const Writer *w) { return w->overflow ? 0 : w->len; }

size_t msg_hello(uint8_t *buf, size_t cap, int n, const char *const names[])
{
    Writer w = writer(buf, cap);
    w_u8(&w, C_HELLO);
    w_u16(&w, PROTOCOL_VERSION);
    w_u8(&w, (uint8_t)n);
    for (int i = 0; i < n; i++) w_str(&w, names[i], NET_NAME_MAX);
    return done(&w);
}

size_t msg_input(uint8_t *buf, size_t cap, uint32_t seq, int n, const uint8_t input[])
{
    Writer w = writer(buf, cap);
    w_u8(&w, C_INPUT);
    w_u32(&w, seq);
    w_u8(&w, (uint8_t)n);
    w_bytes(&w, input, (size_t)n);
    return done(&w);
}

size_t msg_simple(uint8_t *buf, size_t cap, MsgId id)
{
    Writer w = writer(buf, cap);
    w_u8(&w, (uint8_t)id);
    return done(&w);
}

size_t msg_pause(uint8_t *buf, size_t cap, bool on)
{
    Writer w = writer(buf, cap);
    w_u8(&w, C_PAUSE);
    w_u8(&w, on);
    return done(&w);
}

size_t msg_welcome(uint8_t *buf, size_t cap, int n, const uint8_t slots[])
{
    Writer w = writer(buf, cap);
    w_u8(&w, S_WELCOME);
    w_u16(&w, PROTOCOL_VERSION);
    w_u8(&w, (uint8_t)n);
    w_bytes(&w, slots, (size_t)n);
    return done(&w);
}

size_t msg_reject(uint8_t *buf, size_t cap, const char *reason)
{
    Writer w = writer(buf, cap);
    w_u8(&w, S_REJECT);
    w_str(&w, reason, 128);
    return done(&w);
}

size_t msg_roster(uint8_t *buf, size_t cap, const Roster *r)
{
    Writer w = writer(buf, cap);
    w_u8(&w, S_ROSTER);
    for (int i = 0; i < SIM_MAX_PLAYERS; i++) {
        w_u8(&w, r->present[i]);
        w_str(&w, r->names[i], NET_NAME_MAX);
    }
    return done(&w);
}

size_t msg_level(uint8_t *buf, size_t cap, const ViewLevel *vl)
{
    Writer w = writer(buf, cap);
    w_u8(&w, S_LEVEL);
    w_u8(&w, vl->no);
    w_u8(&w, vl->mode);
    w_str(&w, vl->name, LEVEL_NAME_MAX);
    w_u8(&w, vl->w);
    w_u8(&w, vl->h);
    w_u8(&w, vl->wall_color);
    for (int y = 0; y < vl->h; y++) w_bytes(&w, vl->tiles[y], vl->w);
    for (int i = 0; i < SIM_BONUS_SLOTS; i++) {
        w_u8(&w, (uint8_t)vl->bonus_spawn[i].x);
        w_u8(&w, (uint8_t)vl->bonus_spawn[i].y);
    }
    return done(&w);
}

size_t msg_events(uint8_t *buf, size_t cap, bool replay, int n, const GameEvent ev[])
{
    Writer w = writer(buf, cap);
    w_u8(&w, S_EVENTS);
    w_u8(&w, replay);
    w_u16(&w, (uint16_t)n);
    for (int i = 0; i < n; i++) {
        w_u8(&w, ev[i].type);
        w_u8(&w, ev[i].a);
        w_i16(&w, ev[i].x);
        w_i16(&w, ev[i].y);
    }
    return done(&w);
}

size_t msg_snapshot(uint8_t *buf, size_t cap, const View *v)
{
    Writer w = writer(buf, cap);
    w_u8(&w, S_SNAPSHOT);
    w_u32(&w, v->frame);
    w_u32(&w, v->ack_seq);
    w_u8(&w, v->phase);
    w_u8(&w, v->flags);
    w_u8(&w, (uint8_t)v->shake_x);
    w_u8(&w, (uint8_t)v->shake_y);
    for (int i = 0; i < SIM_MAX_PLAYERS; i++) {
        const ViewPlayer *p = &v->players[i];
        w_u8(&w, p->present);
        if (!p->present) continue;
        w_u8(&w, p->weapon);
        w_u8(&w, p->special);
        w_i16(&w, p->health);
        w_i16(&w, p->lives);
        w_i32(&w, p->score);
    }
    w_bytes(&w, v->bonus, SIM_BONUS_SLOTS);
    w_u16(&w, v->sprite_count);
    for (int i = 0; i < v->sprite_count; i++) {
        const ViewSprite *s = &v->sprites[i];
        w_u16(&w, s->id);
        w_u8(&w, s->sheet);
        w_u8(&w, s->flags);
        w_u16(&w, s->sx);
        w_u16(&w, s->sy);
        w_u8(&w, s->w);
        w_u8(&w, s->h);
        w_i16(&w, s->x);
        w_i16(&w, s->y);
    }
    return done(&w);
}

/* ---- decoders ----------------------------------------------------------------------- */

static bool ok(const Reader *r) { return !r->error && r->pos == r->len; }

bool read_hello(Reader *r, int *version, int *n, char names[][NET_NAME_MAX])
{
    *version = r_u16(r);
    *n = r_u8(r);
    if (*n < 1 || *n > NET_MAX_LOCAL) return false;
    for (int i = 0; i < *n; i++) r_str(r, names[i], NET_NAME_MAX);
    return ok(r);
}

bool read_input(Reader *r, uint32_t *seq, int *n, uint8_t input[NET_MAX_LOCAL])
{
    *seq = r_u32(r);
    *n = r_u8(r);
    if (*n > NET_MAX_LOCAL) return false;
    r_bytes(r, input, (size_t)*n);
    return ok(r);
}

bool read_pause(Reader *r, bool *on)
{
    *on = r_u8(r) != 0;
    return ok(r);
}

bool read_welcome(Reader *r, int *version, int *n, uint8_t slots[NET_MAX_LOCAL])
{
    *version = r_u16(r);
    *n = r_u8(r);
    if (*n > NET_MAX_LOCAL) return false;
    r_bytes(r, slots, (size_t)*n);
    for (int i = 0; i < *n; i++)
        if (slots[i] >= SIM_MAX_PLAYERS) return false;
    return ok(r);
}

bool read_reject(Reader *r, char *reason, size_t max)
{
    r_str(r, reason, max);
    return ok(r);
}

bool read_roster(Reader *r, Roster *out)
{
    for (int i = 0; i < SIM_MAX_PLAYERS; i++) {
        out->present[i] = r_u8(r) != 0;
        r_str(r, out->names[i], NET_NAME_MAX);
    }
    return ok(r);
}

bool read_level(Reader *r, ViewLevel *vl)
{
    memset(vl, 0, sizeof *vl);
    vl->no = r_u8(r);
    vl->mode = r_u8(r);
    r_str(r, vl->name, LEVEL_NAME_MAX);
    vl->w = r_u8(r);
    vl->h = r_u8(r);
    vl->wall_color = r_u8(r);
    if (vl->w < 1 || vl->w > LEVEL_MAX_W || vl->h < 1 || vl->h > LEVEL_H || vl->wall_color > WALL_BLUE ||
        vl->mode > MODE_EATMATCH)
        return false;
    for (int y = 0; y < vl->h; y++) r_bytes(r, vl->tiles[y], vl->w);
    for (int i = 0; i < SIM_BONUS_SLOTS; i++) {
        vl->bonus_spawn[i].x = r_u8(r);
        vl->bonus_spawn[i].y = r_u8(r);
        if (vl->bonus_spawn[i].x >= vl->w || vl->bonus_spawn[i].y >= vl->h) return false;
    }
    return ok(r);
}

bool read_events(Reader *r, bool *replay, int *n, GameEvent out[], int max)
{
    *replay = r_u8(r) != 0;
    *n = r_u16(r);
    if (*n > max) return false;
    for (int i = 0; i < *n; i++) {
        out[i].type = r_u8(r);
        out[i].a = r_u8(r);
        out[i].x = r_i16(r);
        out[i].y = r_i16(r);
    }
    return ok(r);
}

bool read_snapshot(Reader *r, View *v)
{
    v->frame = r_u32(r);
    v->ack_seq = r_u32(r);
    v->phase = r_u8(r);
    v->flags = r_u8(r);
    v->shake_x = (int8_t)r_u8(r);
    v->shake_y = (int8_t)r_u8(r);
    if (v->phase > PHASE_GAME_OVER) return false;
    for (int i = 0; i < SIM_MAX_PLAYERS; i++) {
        ViewPlayer *p = &v->players[i];
        memset(p, 0, sizeof *p);
        p->present = r_u8(r) != 0;
        if (!p->present) continue;
        p->weapon = r_u8(r);
        p->special = r_u8(r);
        p->health = r_i16(r);
        p->lives = r_i16(r);
        p->score = r_i32(r);
        if (p->weapon > WEAPON_CHAINGUN || p->special > BONUS_SPEED) return false;
    }
    r_bytes(r, v->bonus, SIM_BONUS_SLOTS);
    for (int i = 0; i < SIM_BONUS_SLOTS; i++)
        if (v->bonus[i] > BONUS_SPEED) return false;
    v->sprite_count = r_u16(r);
    if (v->sprite_count > VIEW_MAX_SPRITES) return false;
    for (int i = 0; i < v->sprite_count; i++) {
        ViewSprite *s = &v->sprites[i];
        s->id = r_u16(r);
        s->sheet = r_u8(r);
        s->flags = r_u8(r);
        s->sx = r_u16(r);
        s->sy = r_u16(r);
        s->w = r_u8(r);
        s->h = r_u8(r);
        s->x = r_i16(r);
        s->y = r_i16(r);
        if (s->sheet >= SHEET_COUNT || s->id >= VIEW_MAX_SPRITES) return false;
    }
    return ok(r);
}
