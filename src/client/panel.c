#include "client/panel.h"
#include "client/audio.h"
#include "client/input.h"
#include "sim/level.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

static void text_centered(Panel *p, int y, const char *t)
{
    font_draw(&g_font, p->box.w / 2 - (int)strlen(t) * 5, y, t, true);
}

/* What the player can do, where that depends on who is the host. Into the box, between
 * framebox_begin and framebox_end. */
static void draw_prompt(Panel *p)
{
    int cx = p->box.w / 2, h = p->box.h;
    if (p->type != PANEL_LEVEL_COMPLETE && p->type != PANEL_GAME_OVER) return; /* the others say the same to all */
    framebox_clear(&p->box, TILE_SIZE, h - 55, p->box.w - TILE_SIZE, h - TILE_SIZE);
    if (p->type == PANEL_GAME_OVER) {
        if (p->waiting) font_draw(&g_font, cx - 110, 125, "PRESS ESC TO QUIT GAME", true);
        else font_draw(&g_font, cx - 115, 125, "PRESS ENTER TO CONTINUE", true);
    } else if (p->waiting) {
        font_draw(&g_font, cx - 115, h - 55, "WAITING FOR NEW LEVEL..", true);
        font_draw(&g_font, cx - 110, h - 40, "PRESS ESC TO QUIT GAME", true);
    } else {
        font_draw(&g_font, cx - 115, h - 40, "PRESS ENTER TO CONTINUE", true);
    }
}

void panel_open(Panel *p, PanelType type, const PanelInfo *in)
{
    int level_no = in->level_no, center_x = in->center_x;
    const char *level_name = in->level_name;
    bool custom_level = in->no_level_number;
    int w = 350, h = type == PANEL_QUIT ? 100 : 170;
    memset(p, 0, sizeof *p);
    p->type = type;
    p->y = 599;
    p->x = (float)(center_x - w / 2);
    audio_stop(SND_FUSE);
    if (!framebox_create(&p->box, w, h, SDL_rand(3), true)) return;
    p->open = true;
    p->fresh = true;
    p->waiting = in->network && !in->host && type != PANEL_PAUSE && type != PANEL_QUIT;

    int cx = w / 2;
    char buf[64];
    framebox_begin(&p->box);
    switch (type) {
    case PANEL_PAUSE:
        font_draw(&g_font, cx - 25, 30, "PAUSE", true);
        font_draw(&g_font, cx - 65, 65, "CONTINUE GAME", true);
        font_draw(&g_font, cx - 45, 95, "QUIT GAME", true);
        cursor_init(&p->cursor);
        p->has_cursor = true;
        p->cursor.y = 599;
        p->cursor.target_y = 599;
        p->cursor.x = p->x + 35;
        p->cursor.target_x = (int)(p->x + 35);
        p->cursor.count = 1;
        break;
    case PANEL_GET_READY:
        audio_music_play(MUSIC_GAME);
        font_draw(&g_font, cx - 55, 30, "GET READY !", true);
        if (custom_level) {
            font_draw(&g_font, cx - 30, 65, "LEVEL:", true);
        } else {
            snprintf(buf, sizeof buf, "LEVEL %d:", level_no);
            ui_text_centered(cx, 65, buf);
        }
        ui_text_centered(cx, 80, level_name);
        font_draw(&g_font, cx - 115, 125, "PRESS ENTER TO CONTINUE", true);
        break;
    case PANEL_LEVEL_COMPLETE:
        audio_music_stop();
        if (in->network && in->winner) { /* deathmatch and eatmatch */
            font_draw(&g_font, cx - 55, 30, "SUMMARY OF:", true);
            ui_text_centered(cx, 45, level_name);
            snprintf(buf, sizeof buf, "WINNER: %s", in->winner);
            text_centered(p, 65, buf);
            snprintf(buf, sizeof buf, "LOSER: %s", in->loser ? in->loser : "");
            text_centered(p, 80, buf);
        } else {
            ui_text_centered(cx, 30, level_name);
            font_draw(&g_font, cx - 50, 45, "COMPLETED!", true);
        }
        break;
    case PANEL_GAME_OVER:
        audio_music_stop();
        font_draw(&g_font, cx - 55, 65, "GAME OVER !", true);
        p->quit_on_enter = !in->network;
        break;
    case PANEL_QUIT:
        font_draw(&g_font, cx - 55, 30, "QUIT GAME ?", true);
        font_draw(&g_font, cx - 15, 50, "Y/N", true);
        break;
    }
    draw_prompt(p);
    framebox_end();
}

void panel_become_host(Panel *p)
{
    if (!p->open || !p->waiting) return;
    p->waiting = false;
    framebox_begin(&p->box);
    draw_prompt(p);
    framebox_end();
}

void panel_free(Panel *p)
{
    if (p->open) framebox_free(&p->box);
    p->open = false;
}

void panel_close(Panel *p, bool quit)
{
    p->mode = 1; /* 0x413b00 */
    p->closing = true;
    p->quit = quit;
}

static void handle_keys(Panel *p)
{
    if (p->closing) return;
    if (key_pressed(SDL_SCANCODE_ESCAPE)) {
        if (p->type != PANEL_QUIT) panel_close(p, p->type == PANEL_GAME_OVER || p->waiting);
        return;
    }
    if (p->waiting) return; /* the host moves the game on; the panel goes with the new level */
    if (p->has_cursor) {
        if (key_repeated(SDL_SCANCODE_UP)) cursor_up(&p->cursor);
        if (key_repeated(SDL_SCANCODE_DOWN)) cursor_down(&p->cursor);
    }
    if (key_pressed(SDL_SCANCODE_RETURN) || key_pressed(SDL_SCANCODE_KP_ENTER)) {
        switch (p->type) {
        case PANEL_PAUSE: panel_close(p, p->cursor.index == 1); break;
        case PANEL_GAME_OVER: panel_close(p, p->quit_on_enter); break; /* network: the host starts anew */
        case PANEL_GET_READY:
        case PANEL_LEVEL_COMPLETE: panel_close(p, false); break;
        default: break;
        }
    }
    if (p->type == PANEL_QUIT) {
        if (key_pressed(SDL_SCANCODE_Y) || pad_accept_pressed()) panel_close(p, true); /* gamepad: A yes, B no */
        else if (key_pressed(SDL_SCANCODE_N) || pad_back_pressed()) panel_close(p, false);
    }
}

PanelResult panel_frame(Panel *p, float dt)
{
    if (!p->open) return PANEL_CLOSED;
    if (!p->fresh) handle_keys(p);
    p->fresh = false;
    bool done = false;
    if (p->mode == 0) {
        p->y -= dt * UI_SLIDE_SPEED;
        if (p->has_cursor) p->cursor.target_y = (int)p->y;
        float top = (float)(300 - p->box.h / 2);
        if (p->y <= top || p->y > 10000) {
            p->y = top;
            if (p->has_cursor) {
                p->cursor.top = (int)(top + 60);
                p->cursor.target_y = p->cursor.top;
            }
            p->mode = 2;
        }
    } else if (p->mode == 1) {
        p->y += dt * UI_SLIDE_SPEED;
        if (p->has_cursor) p->cursor.target_y = (int)p->y;
        if (p->y > p->box.h + 599 || p->y < 0) {
            p->mode = 2;
            p->y = 600;
            done = p->closing;
        }
    }
    framebox_draw(&p->box, UI_X0 + (int)p->x, (int)p->y, UI_HALF);
    if (p->has_cursor) cursor_update(&p->cursor, dt);
    if (!done) return PANEL_RUNNING;
    return p->quit ? PANEL_QUIT_GAME : PANEL_CLOSED;
}
