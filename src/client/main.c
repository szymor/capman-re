/* Capman client. For now this is the platform-layer test bench (phase 3 of PLAN.md): it shows
 * a level with animated sprites, the HUD column, text, music and sound, and lets you switch
 * the scaling filters. The real game loop replaces it in phase 5.
 *
 * Keys: PgUp/PgDn level, W wall colour, F1 filter, F11 or Alt+Enter fullscreen,
 *       F5/F6 sound volume, F7/F8 music volume, M music, Space sound, Esc quit. */
#include "client/audio.h"
#include "client/font.h"
#include "client/input.h"
#include "client/paths.h"
#include "client/video.h"
#include "sim/level.h"

#include <SDL3/SDL.h>
#include <stdio.h>

#define HUD_W 280

enum { SHEET_TILES, SHEET_PLAYER, SHEET_YELLOWBUGS, SHEET_REDBUGS, SHEET_BLUEBUGS, SHEET_WEAPONS,
       SHEET_COUNT };
static const char *const SHEET_FILES[SHEET_COUNT] = {
    "gfx/tiles.png", "gfx/player.png", "gfx/yellowbugs.png", "gfx/redbugs.png",
    "gfx/bluebugs.png", "gfx/weapons.png",
};

static Image g_sheets[SHEET_COUNT];
static Font g_font;
static LevelData g_level;
static int g_level_no = 1;
static int g_wall_color;
static char g_message[128];

static bool load_level(int no)
{
    char rel[64], err[256];
    if (no <= 32) snprintf(rel, sizeof rel, "levels/level%02d.txt", no);
    else snprintf(rel, sizeof rel, "levels/custom_testi.txt");
    if (level_load_file(&g_level, asset_path(rel), err, sizeof err)) {
        SDL_Log("%s", err);
        return false;
    }
    g_level_no = no;
    g_wall_color = g_level.wall_color >= 0 ? g_level.wall_color : SDL_rand(3);
    return true;
}

static int level_origin_x(void) { return HUD_W + (CANVAS_W - HUD_W - g_level.w * TILE_SIZE) / 2; }
static int level_origin_y(void) { return (CANVAS_H - g_level.h * TILE_SIZE) / 2; }

static void draw_level(void)
{
    int ox = level_origin_x(), oy = level_origin_y();
    int row = g_wall_color * TILE_SIZE;
    for (int y = 0; y < g_level.h; y++)
        for (int x = 0; x < g_level.w; x++) {
            int t = g_level.tiles[y][x], px = ox + x * TILE_SIZE, py = oy + y * TILE_SIZE;
            if (tile_is_wall((uint8_t)t)) {
                video_blit(&g_sheets[SHEET_TILES], t * TILE_SIZE, row, TILE_SIZE, TILE_SIZE, px, py);
                continue;
            }
            video_blit(&g_sheets[SHEET_TILES], 0, row, TILE_SIZE, TILE_SIZE, px, py);
            if (t == TILE_CAPSULE)
                video_blit(&g_sheets[SHEET_TILES], 16 * TILE_SIZE, row, TILE_SIZE, TILE_SIZE, px, py);
            else if (t == TILE_MINE)
                video_blit(&g_sheets[SHEET_WEAPONS], 216, 120, TILE_SIZE, TILE_SIZE, px, py);
        }
}

/* Demo sprites: the four players on their start cells, a bug of each colour at the nest. */
static void draw_sprites(double t)
{
    int ox = level_origin_x(), oy = level_origin_y();
    int walk = (int)(t * 15) % 4;
    for (int i = 0; i < 4; i++) {
        CellPos p = g_level.player_start[i];
        if (!p.x && !p.y) continue;
        int dir = ((int)t + i) % 4; /* rows: 0/1 = up/right in row 0, 2/3 = down/left in row 1 */
        int sx = (dir & 1) * 120 + walk * 24, sy = i * 96 + (dir >> 1) * 24;
        video_blit(&g_sheets[SHEET_PLAYER], sx, sy, 24, 24, ox + p.x * TILE_SIZE, oy + p.y * TILE_SIZE);
    }
    static const int pingpong[18] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 8, 7, 6, 5, 4, 3, 2, 1 };
    int f = pingpong[(int)(t * 15) % 18];
    for (int b = 0; b < 3; b++) {
        int dir = ((int)(t / 2) + b) % 4;
        video_blit(&g_sheets[SHEET_YELLOWBUGS + b], f * 24, dir * 24, 24, 24,
                   ox + (g_level.bug_nest.x - 1 + b) * TILE_SIZE, oy + g_level.bug_nest.y * TILE_SIZE);
    }
}

static void draw_hud(void)
{
    static const Color frame = { 40, 40, 90, 255 };
    for (int i = 0; i < 4; i++) {
        int y = 10 + i * 125;
        video_fill_rect(25, y, 230, 120, frame);
        video_fill_rect(28, y + 3, 224, 114, (Color){ 0, 0, 0, 255 });
        char line[32];
        snprintf(line, sizeof line, "PLAYER %d", i + 1);
        font_draw(&g_font, 40, y + 17, line, true);
        font_draw(&g_font, 40, y + 60, "HEALTH: 200", true);
        font_draw(&g_font, 40, y + 75, "SCORE:  0", true);
        font_draw(&g_font, 40, y + 90, "LIVES:  3", true);
        video_blit(&g_sheets[SHEET_PLAYER], 0, i * 96, 24, 24, 25 + 192, y + 13);
    }
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        SDL_Log("SDL_Init: %s", SDL_GetError());
        return 1;
    }
    if (!paths_init()) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Capman", "Cannot find the assets directory.", NULL);
        return 1;
    }
    if (!video_init("Capman")) return 1;
    for (int i = 0; i < SHEET_COUNT; i++)
        if (!image_load(&g_sheets[i], asset_path(SHEET_FILES[i]))) return 1;
    if (!font_load(&g_font, asset_path("gfx/font.png"), 12, 14, -2)) return 1;
    bool have_audio = audio_init();
    if (have_audio) audio_music_play(MUSIC_TITLE);
    if (!load_level(1)) return 1;

    Uint64 start = SDL_GetTicksNS(), last = start;
    double fps = 0;
    const char *shot = SDL_getenv("CAPMAN_SCREENSHOT");
    int frames = 0;
    if (SDL_getenv("CAPMAN_FILTER")) video_set_filter((VideoFilter)SDL_atoi(SDL_getenv("CAPMAN_FILTER")));
    if (SDL_getenv("CAPMAN_LEVEL")) load_level(SDL_atoi(SDL_getenv("CAPMAN_LEVEL")));
    bool running = true;
    while (running) {
        input_begin_frame();
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) running = false;
            input_handle_event(&ev);
        }
        if (key_pressed(SDL_SCANCODE_ESCAPE)) running = false;
        if (key_pressed(SDL_SCANCODE_F11) ||
            (key_pressed(SDL_SCANCODE_RETURN) && (SDL_GetModState() & SDL_KMOD_ALT)))
            video_toggle_fullscreen();
        if (key_pressed(SDL_SCANCODE_F1)) video_set_filter((video_get_filter() + 1) % FILTER_COUNT);
        if (key_repeated(SDL_SCANCODE_PAGEDOWN)) load_level(g_level_no % 33 + 1);
        if (key_repeated(SDL_SCANCODE_PAGEUP)) load_level((g_level_no + 31) % 33 + 1);
        if (key_pressed(SDL_SCANCODE_W)) g_wall_color = (g_wall_color + 1) % 3;
        if (key_repeated(SDL_SCANCODE_F5)) audio_set_sound_volume(audio_sound_volume() - 4);
        if (key_repeated(SDL_SCANCODE_F6)) audio_set_sound_volume(audio_sound_volume() + 4);
        if (key_repeated(SDL_SCANCODE_F7)) audio_set_music_volume(audio_music_volume() - 4);
        if (key_repeated(SDL_SCANCODE_F8)) audio_set_music_volume(audio_music_volume() + 4);
        if (key_pressed(SDL_SCANCODE_M)) {
            static int m = MUSIC_TITLE;
            m = (m + 1) % MUSIC_COUNT;
            audio_music_play((MusicId)m);
        }
        if (key_pressed(SDL_SCANCODE_SPACE)) audio_play((SoundId)SDL_rand(SND_COUNT));

        Uint64 now = SDL_GetTicksNS();
        double dt = (double)(now - last) / 1e9, t = (double)(now - start) / 1e9;
        last = now;
        if (dt > 0) fps = fps * 0.95 + 0.05 / dt;

        video_begin_frame();
        draw_level();
        draw_sprites(t);
        draw_hud();
        snprintf(g_message, sizeof g_message, "LEVEL %d: %s", g_level_no, g_level.name);
        font_draw(&g_font, 10, 585, g_message, true);
        char status[96];
        snprintf(status, sizeof status, "%s  SND %d  MUS %d  FPS %.0f", video_filter_name(video_get_filter()),
                 audio_sound_volume(), audio_music_volume(), fps);
        font_draw(&g_font, CANVAS_W - 10 - font_text_width(&g_font, status), 585, status, true);
        video_end_frame();
        if (shot && ++frames == 30) { /* CAPMAN_SCREENSHOT=file.png: save one frame and quit */
            if (!video_save_screenshot(shot)) SDL_Log("screenshot: %s", SDL_GetError());
            running = false;
        }
        video_present();
    }

    audio_shutdown();
    font_free(&g_font);
    for (int i = 0; i < SHEET_COUNT; i++) image_free(&g_sheets[i]);
    video_shutdown();
    SDL_Quit();
    return 0;
}
