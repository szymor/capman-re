#include "client/render.h"
#include "client/audio.h"
#include "client/paths.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#define HALF 128 /* the original's translucent blit averages source and destination */

static const char *const SHEET_FILES[SHEET_COUNT] = {
    [SHEET_PLAYER] = "gfx/player.png",       [SHEET_YELLOWBUGS] = "gfx/yellowbugs.png",
    [SHEET_REDBUGS] = "gfx/redbugs.png",     [SHEET_BLUEBUGS] = "gfx/bluebugs.png",
    [SHEET_WEAPONS] = "gfx/weapons.png",     [SHEET_BIGBANG] = "gfx/bigbang.png",
    [SHEET_BIGBANG_HALF] = NULL,
};

static Image g_sheets[SHEET_COUNT];
static Image g_tiles;
static Image g_layer; /* LEVEL_MAX_W*24 x LEVEL_H*24 */
static bool g_bloody[LEVEL_H][LEVEL_MAX_W];
static int g_level_x, g_level_y; /* canvas position of the level's top-left corner */
static char g_names[SIM_MAX_PLAYERS][16] = { "CAPMAN1", "CAPMAN2", "CAPMAN3", "CAPMAN4" };
static char g_message[32];
static Uint64 g_message_until;

bool render_init(void)
{
    for (int i = 0; i < SHEET_COUNT; i++)
        if (SHEET_FILES[i] && !image_load(&g_sheets[i], asset_path(SHEET_FILES[i]))) return false;
    g_sheets[SHEET_BIGBANG_HALF] = g_sheets[SHEET_BIGBANG]; /* drawn at half size */
    if (!image_load(&g_tiles, asset_path("gfx/tiles.png"))) return false;
    return image_create_target(&g_layer, LEVEL_MAX_W * TILE_SIZE, LEVEL_H * TILE_SIZE);
}

void render_shutdown(void)
{
    for (int i = 0; i < SHEET_COUNT; i++)
        if (SHEET_FILES[i]) image_free(&g_sheets[i]);
    image_free(&g_tiles);
    image_free(&g_layer);
}

void render_set_player_name(int idx, const char *name)
{
    if (idx >= 0 && idx < SIM_MAX_PLAYERS) SDL_strlcpy(g_names[idx], name, sizeof g_names[idx]);
}

void render_message(const char *text)
{
    SDL_strlcpy(g_message, text, 21); /* ShowMessage keeps 20 characters */
    g_message_until = SDL_GetTicks() + 3000;
}

/* ---- level layer ---------------------------------------------------------------------- */

static void tile(int col, int row, int cx, int cy)
{
    video_blit(&g_tiles, col * TILE_SIZE, row * TILE_SIZE, TILE_SIZE, TILE_SIZE, cx * TILE_SIZE, cy * TILE_SIZE);
}

static void weapons_cell(int sx, int sy, int cx, int cy, uint8_t alpha)
{
    video_blit_alpha(&g_sheets[SHEET_WEAPONS], sx, sy, TILE_SIZE, TILE_SIZE, cx * TILE_SIZE, cy * TILE_SIZE, alpha);
}

/* Level_Start 0x40bf50 */
void render_level_start(const Game *g)
{
    const LevelData *lv = &g->level;
    g_level_x = HUD_W + (CANVAS_W - HUD_W - lv->w * TILE_SIZE) / 2;
    g_level_y = (CANVAS_H - lv->h * TILE_SIZE) / 2;
    memset(g_bloody, 0, sizeof g_bloody);
    video_set_target(&g_layer);
    video_fill_rect(0, 0, g_layer.w, g_layer.h, (Color){ 0, 0, 0, 255 });
    for (int y = 0; y < lv->h; y++)
        for (int x = 0; x < lv->w; x++) {
            int t = g->tiles[y][x];
            if (tile_is_wall((uint8_t)t)) {
                tile(t, g->wall_color, x, y);
                continue;
            }
            tile(0, 0, x, y);
            if (t == TILE_CAPSULE) tile(16, g->wall_color, x, y);
            if (t == TILE_MINE) weapons_cell(216, 120, x, y, 255);
        }
    video_set_target(NULL);
}

void render_events(const Game *g)
{
    bool layer = false;
    for (int i = 0; i < g->event_count; i++) {
        const GameEvent *e = &g->events[i];
        switch (e->type) {
        case EV_SOUND: audio_play((SoundId)e->a); break;
        case EV_SOUND_STOP: audio_stop((SoundId)e->a); break;
        case EV_MESSAGE:
            render_message(e->a == MSG_SCORE_1000 ? "SCORE +1000 !" : "EXTRA LIFE !");
            break;
        case EV_CAPSULE_EATEN: /* Level_EatCapsule 0x40c9e0 */
            if (!layer) video_set_target(&g_layer), layer = true;
            tile(17, g->wall_color, e->x, e->y);
            if (g_bloody[e->y][e->x]) {
                video_blit_alpha(&g_tiles, 18 * TILE_SIZE, g->wall_color * TILE_SIZE, TILE_SIZE, TILE_SIZE,
                                 e->x * TILE_SIZE, e->y * TILE_SIZE, HALF);
            }
            break;
        case EV_MINE_PLACED:
            if (!layer) video_set_target(&g_layer), layer = true;
            weapons_cell(216, 120, e->x, e->y, 255);
            break;
        case EV_MINE_EXPLODED:
            if (!layer) video_set_target(&g_layer), layer = true;
            weapons_cell(216, 96, e->x, e->y, 255);
            break;
        case EV_BLOOD_DECAL: { /* Level_BlastWall? 0x40d300 */
            if (!layer) video_set_target(&g_layer), layer = true;
            int lx = e->x - SIM_ORIGIN_X, ly = e->y - SIM_ORIGIN_Y;
            video_blit_alpha(&g_sheets[SHEET_WEAPONS], 192, 120, 24, 24, lx, ly, HALF);
            int cx = (lx + 12) / TILE_SIZE, cy = (ly + 12) / TILE_SIZE;
            if (lx + 12 >= 0 && ly + 12 >= 0 && cx > 0 && cx < g->level.w - 1 && cy > 0 && cy < g->level.h - 1 &&
                g->tiles[cy][cx] == TILE_CAPSULE)
                tile(16, g->wall_color, cx, cy);
            for (int y = 0; y < g->level.h; y++) /* cells whose centre the splat covers */
                for (int x = 0; x < g->level.w; x++) {
                    int px = x * TILE_SIZE + 12, py = y * TILE_SIZE + 12;
                    if (px >= lx + 4 && px < lx + 20 && py >= ly + 4 && py < ly + 20) g_bloody[y][x] = true;
                }
            break;
        }
        default: break;
        }
    }
    if (layer) video_set_target(NULL);
}

/* ---- sprites -------------------------------------------------------------------------- */

static int sx_(const Game *g, float x) { return ftol(x) - SIM_ORIGIN_X + g_level_x + g->shake_x; }
static int sy_(const Game *g, float y) { return ftol(y) - SIM_ORIGIN_Y + g_level_y + g->shake_y; }

static void draw_sprite(const Game *g, const Sprite *s, uint8_t alpha)
{
    if (!s->visible || !s->active) return;
    int sx, sy;
    sprite_src_rect(s, &sx, &sy);
    const Image *img = &g_sheets[s->sheet];
    if (s->sheet == SHEET_BIGBANG_HALF)
        video_blit_scaled(img, sx * 2, sy * 2, s->w * 2, s->h * 2, sx_(g, s->x), sy_(g, s->y), s->w, s->h, alpha);
    else
        video_blit_alpha(img, sx, sy, s->w, s->h, sx_(g, s->x), sy_(g, s->y), alpha);
}

static void draw_weapon(const Game *g, const Weapon *w)
{
    for (int i = 0; i < SIM_BULLETS; i++)
        if (w->bullets[i].active) draw_sprite(g, &w->bullets[i], 255);
}

/* ---- HUD ------------------------------------------------------------------------------ */

/* A 230x120 status box framed with wall pieces (CreateFrameBox / DrawFrameBox). */
static void frame_box(int x, int y, int w, int h, int color)
{
    int row = color * TILE_SIZE;
    video_fill_rect(x, y, w, h, (Color){ 0, 0, 0, 255 });
    for (int i = 12; i < w - 12; i += 12) {
        int n = SDL_min(12, w - 12 - i);
        video_blit(&g_tiles, 2 * TILE_SIZE, row, n, 12, x + i, y);           /* ─ top half */
        video_blit(&g_tiles, 2 * TILE_SIZE, row + 12, n, 12, x + i, y + h - 12);
    }
    for (int i = 12; i < h - 12; i += 12) {
        int n = SDL_min(12, h - 12 - i);
        video_blit(&g_tiles, 4 * TILE_SIZE, row, 12, n, x, y + i);           /* │ left half */
        video_blit(&g_tiles, 4 * TILE_SIZE + 12, row, 12, n, x + w - 12, y + i);
    }
    video_blit(&g_tiles, 1 * TILE_SIZE, row, 12, 12, x, y);                    /* ┌ */
    video_blit(&g_tiles, 3 * TILE_SIZE + 12, row, 12, 12, x + w - 12, y);      /* ┐ */
    video_blit(&g_tiles, 6 * TILE_SIZE, row + 12, 12, 12, x, y + h - 12);      /* └ */
    video_blit(&g_tiles, 5 * TILE_SIZE + 12, row + 12, 12, 12, x + w - 12, y + h - 12); /* ┘ */
}

/* Player_ctor's box and Player_DrawStatus 0x4158a0 */
static void draw_status(const Game *g, const Font *font, int idx)
{
    static const int BOX_COLOR[4] = { WALL_YELLOW, WALL_YELLOW, WALL_RED, WALL_BLUE };
    const Player *p = &g->players[idx];
    int x = 25, y = 20 + idx * 140;
    char buf[32];
    frame_box(x, y, 230, 120, BOX_COLOR[idx]);
    font_draw(font, x + 15, y + 17, g_names[idx], true);
    video_blit(&g_sheets[SHEET_PLAYER], 0, idx * 96, 24, 24, x + 192, y + 13);
    video_blit(&g_sheets[SHEET_WEAPONS], p->weapon.type * 24, 96, 24, 24, x + 15, y + 32);
    if (p->special) video_blit(&g_sheets[SHEET_WEAPONS], (p->special - 1) * 24, 96, 24, 24, x + 60, y + 32);
    font_draw(font, x + 15, y + 60, "HEALTH:", true);
    const char *l2 = "SCORE:", *l3 = "LIVES:";
    if (g->opt.mode == MODE_DEATHMATCH) l2 = "KILLS:", l3 = "DEATHS:";
    if (g->opt.mode == MODE_EATMATCH) l2 = "CAPSULES:", l3 = "DEATHS:";
    font_draw(font, x + 15, y + 75, l2, true);
    font_draw(font, x + 15, y + 90, l3, true);
    snprintf(buf, sizeof buf, "%d", (uint16_t)p->health);
    font_draw(font, x + 110, y + 60, buf, true);
    snprintf(buf, sizeof buf, "%d", p->score);
    font_draw(font, x + 110, y + 75, buf, true);
    snprintf(buf, sizeof buf, "%d", (uint16_t)p->lives);
    font_draw(font, x + 110, y + 90, buf, true);
}

/* Level_Draw 0x40c5c0 and Game_Frame 0x409a00 */
void render_game(const Game *g, const Font *font)
{
    const LevelData *lv = &g->level;
    int pw = lv->w * TILE_SIZE, ph = lv->h * TILE_SIZE;
    video_blit(&g_layer, 0, 0, pw, ph, g_level_x + g->shake_x, g_level_y + g->shake_y);

    for (int i = 0; i < SIM_BONUS_SLOTS; i++) {
        if (!g->bonus[i].type) continue;
        int px = SIM_ORIGIN_X + lv->bonus_spawn[i].x * TILE_SIZE, py = SIM_ORIGIN_Y + lv->bonus_spawn[i].y * TILE_SIZE;
        video_blit(&g_sheets[SHEET_WEAPONS], (g->bonus[i].type - 1) * 24, 96, 24, 24,
                   px - SIM_ORIGIN_X + g_level_x, py - SIM_ORIGIN_Y + g_level_y);
    }

    /* sprites are clipped to the play bounds, 5 px inside the playfield */
    video_set_clip(g_level_x + 5 + g->shake_x, g_level_y + 5 + g->shake_y, pw - 10, ph - 10);
    for (int i = 0; i < SIM_MAX_FUSES; i++)
        if (g->fuses[i].present) draw_sprite(g, &g->fuses[i].spr, 255);
    for (int i = 0; i < SIM_MAX_BLOOD; i++)
        if (g->blood_alive[i]) draw_sprite(g, &g->blood[i], 255);
    for (int i = 0; i < SIM_MAX_PLAYERS; i++) {
        if (!g->players[i].present) continue;
        draw_sprite(g, &g->players[i].spr, 255);
        draw_weapon(g, &g->players[i].weapon);
    }
    for (int i = 0; i < g->bug_count; i++) {
        draw_sprite(g, &g->bugs[i].spr, 255);
        if (g->bugs[i].armed) draw_weapon(g, &g->bugs[i].weapon);
    }
    for (int i = 0; i < SIM_MAX_EFFECTS; i++) {
        const Explosion *e = &g->effects[i];
        if (!e->present) continue;
        for (int k = 0; k < SIM_SMOKE; k++)
            if (e->smoke_alive[k]) draw_sprite(g, &e->smoke[k], 255);
        draw_sprite(g, &e->bang, HALF);
    }
    video_set_clip(0, 0, 0, 0);

    for (int i = 0; i < SIM_MAX_PLAYERS; i++)
        if (g->players[i].present) draw_status(g, font, i);

    const char *line = "V 1.01";
    if (g_message[0] && SDL_GetTicks() < g_message_until) line = g_message;
    font_draw(font, 10, 585, line, true);
}
