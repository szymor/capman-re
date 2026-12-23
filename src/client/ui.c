#include "client/ui.h"
#include "client/paths.h"
#include "sim/level.h"

#include <SDL3/SDL.h>
#include <string.h>

static Image g_tiles, g_player, g_background, g_logo;

bool ui_init(void)
{
    if (!image_load(&g_tiles, asset_path("gfx/tiles.png")) || !image_load(&g_player, asset_path("gfx/player.png")) ||
        !image_load(&g_background, asset_path("gfx/background.png")) || !image_load(&g_logo, asset_path("gfx/logo.png")))
        return false;
    image_set_smooth(&g_background, true);
    return true;
}

void ui_shutdown(void)
{
    image_free(&g_tiles);
    image_free(&g_player);
    image_free(&g_background);
    image_free(&g_logo);
}

/* ---- frame boxes ---------------------------------------------------------------------- */

static const Color FILL = { 0, 0, 8, 255 }; /* RGB565 colour 1 */

static void piece(int t, int row, int x, int y)
{
    video_blit(&g_tiles, t * TILE_SIZE, row * TILE_SIZE, TILE_SIZE, TILE_SIZE, x, y);
}

bool framebox_create(FrameBox *b, int w, int h, int wall_color, bool filled)
{
    memset(b, 0, sizeof *b);
    if (!image_create_target(&b->img, w, h)) return false;
    b->w = w;
    b->h = h;
    b->filled = filled;
    video_set_target(&b->img);
    if (filled) video_fill_rect(0, 0, w, h, FILL);
    for (int x = TILE_SIZE; x < w - TILE_SIZE; x += TILE_SIZE) { /* ─ */
        piece(2, wall_color, x, 0);
        piece(2, wall_color, x, h - TILE_SIZE);
    }
    for (int y = TILE_SIZE; y < h - TILE_SIZE; y += TILE_SIZE) { /* │ */
        piece(4, wall_color, 0, y);
        piece(4, wall_color, w - TILE_SIZE, y);
    }
    piece(1, wall_color, 0, 0);                         /* ┌ */
    piece(3, wall_color, w - TILE_SIZE, 0);             /* ┐ */
    piece(5, wall_color, w - TILE_SIZE, h - TILE_SIZE); /* ┘ */
    piece(6, wall_color, 0, h - TILE_SIZE);             /* └ */
    video_set_target(NULL);
    return true;
}

void framebox_free(FrameBox *b) { image_free(&b->img); }

void framebox_begin(FrameBox *b) { video_set_target(&b->img); }

void framebox_end(void) { video_set_target(NULL); }

void framebox_clear(FrameBox *b, int x0, int y0, int x1, int y1)
{
    Color c = b->filled ? FILL : (Color){ 0, 0, 0, 0 };
    video_fill_rect_raw(x0, y0, x1 - x0, y1 - y0, c);
}

void framebox_draw(const FrameBox *b, int x, int y, uint8_t alpha)
{
    video_blit_alpha(&b->img, 0, 0, b->w, b->h, x, y, alpha);
}

/* ---- cursor --------------------------------------------------------------------------- */

void cursor_init(Cursor *c)
{
    memset(c, 0, sizeof *c);
    c->color = SDL_rand(4);
    c->step = 30;
    c->count = -1;
    c->wrap = true;
    c->visible = true;
}

void cursor_up(Cursor *c)
{
    if (c->count <= 0) return;
    c->target_y -= c->step;
    c->index--;
    if (c->target_y < c->top && c->wrap) {
        c->index = c->count;
        c->target_y = c->count * c->step + c->top;
    }
}

void cursor_down(Cursor *c)
{
    if (c->count <= 0) return;
    c->target_y += c->step;
    c->index++;
    if (c->step * c->count + c->top < c->target_y && c->wrap) {
        c->target_y = c->top;
        c->index = 0;
    }
}

void cursor_set(Cursor *c, int index)
{
    c->index = index;
    c->target_y = c->top + index * c->step;
}

void cursor_update(Cursor *c, float dt)
{
    static const uint8_t WALK[8] = { 0, 1, 2, 3, 4, 3, 2, 1 };
    c->anim_time += dt * 15;
    int frame = WALK[(int)c->anim_time % 8];
    if (c->count >= 0 && c->visible)
        video_blit(&g_player, 120 + frame * 24, c->color * 96, 24, 24, UI_X0 + (int)c->x, (int)c->y);
    if (c->y < c->target_y) c->y += (c->target_y - c->y) * 5 * dt;
    if (c->y > c->target_y) c->y -= (c->y - c->target_y) * 5 * dt;
    if (c->x < c->target_x) c->x += (c->target_x - c->x) * 5 * dt;
    if (c->x > c->target_x) c->x -= (c->x - c->target_x) * 5 * dt;
}

/* ---- screen --------------------------------------------------------------------------- */

void ui_draw_background_plain(void)
{
    /* the 400x300 picture, which the original stretched to 800x600, scaled to cover the
     * canvas: the 16:9 band out of the middle */
    int sh = g_background.w * CANVAS_H / CANVAS_W;
    video_blit_scaled(&g_background, 0, (g_background.h - sh) / 2, g_background.w, sh, 0, 0, CANVAS_W, CANVAS_H, 255);
}

void ui_draw_logo(float level)
{
    /* the logo, blended in at (320, 30); level 1 is the original's half-translucent blit */
    if (level <= 0) return;
    if (level > 1) level = 1;
    video_blit_alpha(&g_logo, 0, 0, 480, 120, UI_X0 + 320, 30, (uint8_t)(UI_HALF * level));
}

void ui_draw_background(void)
{
    ui_draw_background_plain();
    ui_draw_logo(1);
}

void ui_text_centered(int cx, int y, const char *text)
{
    font_draw(&g_font, cx - (int)strlen(text) * 5, y, text, true);
}

void ui_fade(float level)
{
    if (level <= 0) return;
    if (level > 1) level = 1;
    video_fill_rect(0, 0, CANVAS_W, CANVAS_H, (Color){ 0, 0, 0, (uint8_t)(level * 255) });
}
