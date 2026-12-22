#include "client/intro.h"
#include "client/audio.h"
#include "client/credits.h"
#include "client/input.h"
#include "client/paths.h"
#include "client/ui.h"
#include "sim/level.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

/* The original's Blitter_FadeOut blocks while the screen fades to black; here the last
 * FADE seconds of a stage fade out instead. */
#define FADE 0.4f

static float fade_out(float t, float end) { return t > end - FADE ? (t - (end - FADE)) / FADE : 0; }

/* ---- intro ---------------------------------------------------------------------------- */

static struct {
    Image capsule, logo;
    int stage;
    float t;      /* seconds in the stage */
    float echo_t; /* since the last echo */
    int echoes;
} I;

bool intro_start(void)
{
    memset(&I, 0, sizeof I);
    return image_load(&I.capsule, asset_path("gfx/capsulelogo.png")) && image_load(&I.logo, asset_path("gfx/logo.png"));
}

void intro_stop(void)
{
    image_free(&I.capsule);
    image_free(&I.logo);
}

static void next(int stage, int volume)
{
    I.stage = stage;
    I.t = 0;
    if (volume) audio_play_ex(SND_INTRO, 0, volume / 64.0f);
}

bool intro_frame(float dt)
{
    if (key_pressed(SDL_SCANCODE_ESCAPE) || key_pressed(SDL_SCANCODE_RETURN) || key_pressed(SDL_SCANCODE_SPACE))
        return true;
    I.t += dt;
    I.echo_t += dt;
    if (I.echo_t > 0.7f && I.stage == 3) { /* the logo's echoing sound */
        audio_play_ex(SND_INTRO, 1, SDL_max(0, 20 - 3 * I.echoes) / 64.0f);
        I.echo_t = 0;
        I.echoes++;
    }
    switch (I.stage) {
    case 0:
        if (I.t > 1.5f) next(1, 0x20);
        break;
    case 1:
        font_draw(&g_font, UI_X0 + 290, 290, "JANI IMMONEN PRESENTS:", true);
        ui_fade(fade_out(I.t, 2.5f));
        if (I.t > 2.5f) next(2, 0x30);
        break;
    case 2:
        if (I.t > 0.1f) {
            video_blit(&I.capsule, 0, 0, I.capsule.w, I.capsule.h, UI_X0 + 300, 276);
            font_draw(&g_font, UI_X0 + 300, 271, "A", true);
            font_draw(&g_font, UI_X0 + 410, 316, "SERIES GAME...", true);
        }
        ui_fade(fade_out(I.t, 3.5f));
        if (I.t > 3.5f) next(3, 0x40);
        break;
    case 3:
        if (I.t > 0.1f) video_blit(&I.logo, 0, 0, I.logo.w, I.logo.h, UI_X0 + 170, 220);
        if (I.t > 3.5f) next(4, 0);
        break;
    case 4:
        video_blit(&I.logo, 0, 0, I.logo.w, I.logo.h, UI_X0 + 170, 220);
        ui_fade(fade_out(I.t, 1.0f));
        if (I.t > 1.0f) return true;
        break;
    }
    return false;
}

/* ---- game completed ------------------------------------------------------------------- */

#define MAX_BUGS 2000

typedef struct CBug {
    float x, y, speed, anim_time;
    int sheet, dir; /* dir 0..3: up, right, down, left (also the sheet row) */
} CBug;

static struct {
    Image sheets[3], logo;
    CBug *bugs;
    int count;
    float spawn_t;
    float left, top; /* the growing logo */
    int stage;
    FrameBox box;
} P;

bool completro_start(void)
{
    static const char *const SHEETS[3] = { "gfx/bluebugs.png", "gfx/redbugs.png", "gfx/yellowbugs.png" };
    memset(&P, 0, sizeof P);
    for (int i = 0; i < 3; i++)
        if (!image_load(&P.sheets[i], asset_path(SHEETS[i]))) return false;
    if (!image_load(&P.logo, asset_path("gfx/logo.png"))) return false;
    P.bugs = calloc(MAX_BUGS, sizeof *P.bugs);
    if (!P.bugs) return false;
    P.left = 410;
    P.top = 80;
    audio_music_play(MUSIC_TITLE);
    return true;
}

void completro_stop(void)
{
    for (int i = 0; i < 3; i++) image_free(&P.sheets[i]);
    image_free(&P.logo);
    free(P.bugs);
    P.bugs = NULL;
    if (P.stage >= 1) framebox_free(&P.box);
    if (P.stage == 2) credits_stop();
    P.stage = 0;
}

static int rr(int lo, int hi) { return lo + SDL_rand(hi - lo + 1); }

/* Completro_CreateSprites 0x403c00: a bug walks in from an edge. Positions are spread over
 * the whole canvas width. */
static void spawn_bug(void)
{
    if (P.count >= MAX_BUGS) return;
    CBug *b = &P.bugs[P.count++];
    b->sheet = rr(0, 2);
    int w = CANVAS_W - 10;
    switch (rr(0, 3)) {
    case 0: b->x = (float)rr(0, w), b->y = (float)rr(-48, -24); break;
    case 1: b->x = (float)rr(-48, -24), b->y = (float)rr(0, 590); break;
    case 2: b->x = (float)rr(0, w), b->y = (float)rr(600, 624); break;
    default: b->x = (float)rr(CANVAS_W, CANVAS_W + 24), b->y = (float)rr(0, 590); break;
    }
    b->speed = (float)rr(15, 70);
    b->dir = rr(0, 3);
}

static void update_bugs(float dt)
{
    static const uint8_t WALK[18] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 8, 7, 6, 5, 4, 3, 2, 1 };
    static const int DX[4] = { 0, 1, 0, -1 }, DY[4] = { -1, 0, 1, 0 };
    for (int i = 0; i < P.count; i++) {
        CBug *b = &P.bugs[i];
        if (rr(0, 50) == 0) b->dir = rr(0, 3);
        b->x += DX[b->dir] * b->speed * dt;
        b->y += DY[b->dir] * b->speed * dt;
        /* wrap around the screen like the original's sprite bounds */
        if (b->x < -48) b->x += CANVAS_W + 48;
        if (b->x > CANVAS_W + 24) b->x -= CANVAS_W + 48;
        if (b->y < -48) b->y += 648;
        if (b->y > 624) b->y -= 648;
        b->anim_time += dt * 15;
        int frame = WALK[(int)b->anim_time % 18];
        video_blit(&P.sheets[b->sheet], frame * 24, b->dir * 24, 24, 24, (int)b->x, (int)b->y);
    }
}

bool completro_frame(float dt)
{
    ui_draw_background_plain();
    if (P.stage > 0) {
        P.spawn_t += dt;
        if (P.spawn_t > 0.5f) {
            spawn_bug();
            P.spawn_t = 0;
        }
        update_bugs(dt);
        video_blit(&P.logo, 0, 0, P.logo.w, P.logo.h, UI_X0 + 170, 20);
    }
    switch (P.stage) {
    case 0:
        if (P.left > 170) {
            P.left -= dt * 360;
            P.top -= dt * 90;
            int l = (int)P.left, t = (int)P.top;
            int r = (int)(410 - P.left + 410), b = (int)(80 - P.top + 80);
            if (r > l && b > t) video_blit_scaled(&P.logo, 0, 0, P.logo.w, P.logo.h, UI_X0 + l, t, r - l, b - t, 255);
            break;
        }
        video_blit(&P.logo, 0, 0, P.logo.w, P.logo.h, UI_X0 + 170, 20);
        if (!framebox_create(&P.box, 500, 200, WALL_BLUE, true)) return true;
        framebox_begin(&P.box);
        font_draw(&g_font, 165, 40, "CONGRATULATIONS !", true);
        font_draw(&g_font, 55, 85, "YOU JUST MADE IT TO THE GROUP OF HIGHLY", true);
        font_draw(&g_font, 95, 105, "RESPECTED CHAMPIONS OF CAPMAN !", true);
        font_draw(&g_font, 135, 160, "PRESS ENTER TO CONTINUE", true);
        framebox_end();
        P.stage = 1;
        break;
    case 1:
        framebox_draw(&P.box, UI_X0 + 150, 200, UI_HALF);
        if (key_pressed(SDL_SCANCODE_RETURN) && credits_start()) P.stage = 2;
        break;
    case 2: credits_frame(dt); break;
    }
    return key_pressed(SDL_SCANCODE_ESCAPE);
}
