#include "client/render.h"
#include "client/audio.h"
#include "client/paths.h"

#include "version.h"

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
static Image g_tiles_half; /* the HUD boxes */
static Image g_layer; /* LEVEL_MAX_W*24 x LEVEL_H*24 */
static bool g_bloody[LEVEL_H][LEVEL_MAX_W];
static int g_level_x, g_level_y; /* canvas position of the level's top-left corner */
static ViewLevel g_level;                         /* the level as it started */
static uint8_t g_cells[LEVEL_H][LEVEL_MAX_W];     /* ... and as it is now */
static char g_message[32];
static Uint64 g_message_until;

bool render_init(void)
{
    for (int i = 0; i < SHEET_COUNT; i++)
        if (SHEET_FILES[i] && !image_load(&g_sheets[i], asset_path(SHEET_FILES[i]))) return false;
    g_sheets[SHEET_BIGBANG_HALF] = g_sheets[SHEET_BIGBANG]; /* drawn at half size */
    if (!image_load(&g_tiles, asset_path("gfx/tiles.png"))) return false;
    if (!image_load_half(&g_tiles_half, asset_path("gfx/tiles.png"))) return false;
    return image_create_target(&g_layer, LEVEL_MAX_W * TILE_SIZE, LEVEL_H * TILE_SIZE);
}

void render_shutdown(void)
{
    for (int i = 0; i < SHEET_COUNT; i++)
        if (SHEET_FILES[i]) image_free(&g_sheets[i]);
    image_free(&g_tiles);
    image_free(&g_tiles_half);
    image_free(&g_layer);
}

int render_level_center_x(void) { return g_level_x + g_level.w * TILE_SIZE / 2; }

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
void render_level_start(const ViewLevel *lv)
{
    g_level = *lv;
    memcpy(g_cells, lv->tiles, sizeof g_cells);
    g_level_x = HUD_W + (CANVAS_W - HUD_W - lv->w * TILE_SIZE) / 2;
    g_level_y = (CANVAS_H - lv->h * TILE_SIZE) / 2;
    memset(g_bloody, 0, sizeof g_bloody);
    video_set_target(&g_layer);
    video_fill_rect(0, 0, g_layer.w, g_layer.h, (Color){ 0, 0, 0, 255 });
    for (int y = 0; y < lv->h; y++)
        for (int x = 0; x < lv->w; x++) {
            int t = lv->tiles[y][x];
            if (tile_is_wall((uint8_t)t)) {
                tile(t, lv->wall_color, x, y);
                continue;
            }
            tile(0, 0, x, y);
            if (t == TILE_CAPSULE) tile(16, lv->wall_color, x, y);
            if (t == TILE_MINE) weapons_cell(216, 120, x, y, 255);
        }
    video_set_target(NULL);
}

static bool in_level(int x, int y) { return x >= 0 && y >= 0 && x < g_level.w && y < g_level.h; }

void render_events(const GameEvent *events, int n, bool replay)
{
    bool layer = false;
    int color = g_level.wall_color;
    for (int i = 0; i < n; i++) {
        const GameEvent *e = &events[i];
        bool cell = in_level(e->x, e->y);
        switch (e->type) {
        case EV_SOUND:
            if (!replay && e->a < SND_COUNT) audio_play((SoundId)e->a);
            break;
        case EV_SOUND_STOP:
            if (!replay && e->a < SND_COUNT) audio_stop((SoundId)e->a);
            break;
        case EV_MESSAGE: {
            static const char *const TEXT[] = { "SCORE +1000 !",   "EXTRA LIFE !",       "NEW BUG..10 SECS",
                                                "NEW BUG..5 SECS", "NEW LEVEL..10 SECS", "NEW LEVEL..5 SECS" };
            if (!replay && e->a < (int)(sizeof TEXT / sizeof *TEXT)) render_message(TEXT[e->a]);
            break;
        }
        case EV_CAPSULE_EATEN: /* Level_EatCapsule 0x40c9e0 */
            if (!cell) break;
            g_cells[e->y][e->x] = TILE_EMPTY;
            if (!layer) video_set_target(&g_layer), layer = true;
            tile(17, color, e->x, e->y);
            if (g_bloody[e->y][e->x]) {
                video_blit_alpha(&g_tiles, 18 * TILE_SIZE, color * TILE_SIZE, TILE_SIZE, TILE_SIZE,
                                 e->x * TILE_SIZE, e->y * TILE_SIZE, HALF);
            }
            break;
        case EV_MINE_PLACED:
            if (!cell) break;
            g_cells[e->y][e->x] = TILE_MINE;
            if (!layer) video_set_target(&g_layer), layer = true;
            weapons_cell(216, 120, e->x, e->y, 255);
            break;
        case EV_MINE_EXPLODED:
            if (!cell) break;
            g_cells[e->y][e->x] = TILE_EMPTY;
            if (!layer) video_set_target(&g_layer), layer = true;
            weapons_cell(216, 96, e->x, e->y, 255);
            break;
        case EV_BLOOD_DECAL: { /* Level_BlastWall? 0x40d300 */
            if (!layer) video_set_target(&g_layer), layer = true;
            int lx = e->x - SIM_ORIGIN_X, ly = e->y - SIM_ORIGIN_Y;
            video_blit_alpha(&g_sheets[SHEET_WEAPONS], 192, 120, 24, 24, lx, ly, HALF);
            int cx = (lx + 12) / TILE_SIZE, cy = (ly + 12) / TILE_SIZE;
            if (lx + 12 >= 0 && ly + 12 >= 0 && cx > 0 && cx < g_level.w - 1 && cy > 0 && cy < g_level.h - 1 &&
                g_cells[cy][cx] == TILE_CAPSULE)
                tile(16, color, cx, cy);
            for (int y = 0; y < g_level.h; y++) /* cells whose centre the splat covers */
                for (int x = 0; x < g_level.w; x++) {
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

static void draw_sprite(const View *v, const ViewSprite *s)
{
    int x = s->x - SIM_ORIGIN_X + g_level_x + v->shake_x, y = s->y - SIM_ORIGIN_Y + g_level_y + v->shake_y;
    uint8_t alpha = (s->flags & VS_HALF) ? HALF : 255;
    const Image *img = &g_sheets[s->sheet];
    if (s->sheet == SHEET_BIGBANG_HALF)
        video_blit_scaled(img, s->sx * 2, s->sy * 2, s->w * 2, s->h * 2, x, y, s->w, s->h, alpha);
    else
        video_blit_alpha(img, s->sx, s->sy, s->w, s->h, x, y, alpha);
}

/* ---- HUD ------------------------------------------------------------------------------ */

/* A 230x120 status box framed with wall pieces (DrawFrameBox 0x40b830): whole 24x24 pieces
 * stretch-blitted into 12x12 cells, which DirectDraw's software blit does by taking every
 * other pixel (g_tiles_half). */
static void frame_box(int x, int y, int w, int h, int color)
{
    const int c = TILE_SIZE / 2, row = color * c;
    video_fill_rect(x, y, w, h, (Color){ 0, 0, 0, 255 });
    for (int i = c; i < w - c; i += c) {
        int n = SDL_min(c, w - c - i);
        video_blit(&g_tiles_half, 2 * c, row, n, c, x + i, y); /* ─ */
        video_blit(&g_tiles_half, 2 * c, row, n, c, x + i, y + h - c);
    }
    for (int i = c; i < h - c; i += c) {
        int n = SDL_min(c, h - c - i);
        video_blit(&g_tiles_half, 4 * c, row, c, n, x, y + i); /* │ */
        video_blit(&g_tiles_half, 4 * c, row, c, n, x + w - c, y + i);
    }
    video_blit(&g_tiles_half, 1 * c, row, c, c, x, y);                 /* ┌ */
    video_blit(&g_tiles_half, 3 * c, row, c, c, x + w - c, y);         /* ┐ */
    video_blit(&g_tiles_half, 6 * c, row, c, c, x, y + h - c);         /* └ */
    video_blit(&g_tiles_half, 5 * c, row, c, c, x + w - c, y + h - c); /* ┘ */
}

/* Player_ctor's box and Player_DrawStatus 0x4158a0 */
static void draw_status(const View *v, const Roster *ro, const Font *font, int idx)
{
    static const int BOX_COLOR[4] = { WALL_YELLOW, WALL_YELLOW, WALL_RED, WALL_BLUE };
    const ViewPlayer *p = &v->players[idx];
    int x = 25, y = 20 + idx * 140;
    char buf[32];
    frame_box(x, y, 230, 120, BOX_COLOR[idx]);
    font_draw(font, x + 15, y + 17, ro->names[idx], true);
    video_blit(&g_sheets[SHEET_PLAYER], 0, idx * 96, 24, 24, x + 192, y + 13);
    video_blit(&g_sheets[SHEET_WEAPONS], p->weapon * 24, 96, 24, 24, x + 15, y + 32);
    if (p->special) video_blit(&g_sheets[SHEET_WEAPONS], (p->special - 1) * 24, 96, 24, 24, x + 60, y + 32);
    font_draw(font, x + 15, y + 60, "HEALTH:", true);
    const char *l2 = "SCORE:", *l3 = "LIVES:";
    if (g_level.mode == MODE_DEATHMATCH) l2 = "KILLS:", l3 = "DEATHS:";
    if (g_level.mode == MODE_EATMATCH) l2 = "CAPSULES:", l3 = "DEATHS:";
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
void render_game(const View *v, const Roster *ro, const Font *font, bool frozen)
{
    int pw = g_level.w * TILE_SIZE, ph = g_level.h * TILE_SIZE;
    View still;
    if (frozen) { /* the level surface is blitted directly, without Level_Draw's shake */
        still = *v;
        still.shake_x = still.shake_y = 0;
        v = &still;
    }
    video_blit(&g_layer, 0, 0, pw, ph, g_level_x + v->shake_x, g_level_y + v->shake_y);

    for (int i = 0; i < SIM_BONUS_SLOTS && !frozen; i++) { /* Level_Draw draws the bonuses */
        if (!v->bonus[i]) continue;
        video_blit(&g_sheets[SHEET_WEAPONS], (v->bonus[i] - 1) * 24, 96, 24, 24,
                   g_level.bonus_spawn[i].x * TILE_SIZE + g_level_x, g_level.bonus_spawn[i].y * TILE_SIZE + g_level_y);
    }

    /* sprites are clipped to the play bounds, 5 px inside the playfield */
    video_set_clip(g_level_x + 5 + v->shake_x, g_level_y + 5 + v->shake_y, pw - 10, ph - 10);
    for (int i = 0; i < v->sprite_count; i++) {
        const ViewSprite *sp = &v->sprites[i];
        /* frozen: no thrown dynamite, flying blood, explosions or smoke */
        if (frozen && (sp->id < ID_PLAYER || sp->id >= ID_EFFECT)) continue;
        draw_sprite(v, sp);
    }
    video_set_clip(0, 0, 0, 0);

    for (int i = 0; i < SIM_MAX_PLAYERS; i++)
        if (v->players[i].present) draw_status(v, ro, font, i);

    const char *line = CAPMAN_VERSION; /* the git commit; the original showed "V 1.01" */
    if (g_message[0] && SDL_GetTicks() < g_message_until && !frozen) line = g_message; /* State_PauseMenu: version only */
    font_draw(font, 10, 585, line, true);
}
