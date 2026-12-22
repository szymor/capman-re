/* Capman client. For now it runs the simulation in-process (phase 4 of PLAN.md); the embedded
 * server and the protocol replace the direct calls in phase 5. Menus are not ported yet.
 *
 * Usage: capman [-2] [level]     -2: two players on one keyboard (hotseat)
 * Keys:  player 1 arrows, Right Ctrl fire, Right Shift drop;
 *        player 2 W A S D, Left Ctrl fire, Left Shift drop;
 *        Enter continue, P pause, F1 filter, F11 or Alt+Enter fullscreen,
 *        F5/F6 sound volume, F7/F8 music volume, Esc quit.
 * Test hooks (environment): CAPMAN_WINDOW=WxH, CAPMAN_FILTER=n, CAPMAN_SEED=n,
 *        CAPMAN_AUTOPLAY=1 (random input), CAPMAN_SCREENSHOT=file.png and
 *        CAPMAN_SCREENSHOT_AT=steps (save one frame then quit). */
#include "client/audio.h"
#include "client/font.h"
#include "client/input.h"
#include "client/paths.h"
#include "client/render.h"
#include "client/video.h"
#include "sim/game.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>

#define LAST_LEVEL 32
#define MAX_CATCHUP 5

typedef struct KeySet {
    SDL_Scancode up, down, left, right, fire, drop;
} KeySet;

static const KeySet KEYS[2] = {
    { SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_RCTRL, SDL_SCANCODE_RSHIFT },
    { SDL_SCANCODE_W, SDL_SCANCODE_S, SDL_SCANCODE_A, SDL_SCANCODE_D, SDL_SCANCODE_LCTRL, SDL_SCANCODE_LSHIFT },
};

static Game g_game;
static Font g_font;
static int g_level_no = 1;
static int g_players = 1;
static bool g_autoplay;

static uint8_t read_keys(const KeySet *k)
{
    uint8_t in = 0;
    if (key_down(k->up)) in |= IN_UP;
    if (key_down(k->down)) in |= IN_DOWN;
    if (key_down(k->left)) in |= IN_LEFT;
    if (key_down(k->right)) in |= IN_RIGHT;
    if (key_down(k->fire)) in |= IN_FIRE;
    if (key_down(k->drop)) in |= IN_DROP;
    return in;
}

static uint8_t auto_input(int idx)
{
    static uint8_t held[SIM_MAX_PLAYERS];
    static const uint8_t DIRS4[4] = { IN_UP, IN_DOWN, IN_LEFT, IN_RIGHT };
    if (SDL_rand(40) == 0) held[idx] = DIRS4[SDL_rand(4)];
    uint8_t in = held[idx];
    if (SDL_rand(3) == 0) in |= IN_FIRE;
    if (SDL_rand(60) == 0) in |= IN_DROP;
    return in;
}

static bool start_level(int no)
{
    char rel[64], err[256];
    LevelData lv;
    snprintf(rel, sizeof rel, "levels/level%02d.txt", no);
    if (level_load_file(&lv, asset_path(rel), err, sizeof err)) {
        SDL_Log("%s", err);
        return false;
    }
    g_level_no = no;
    game_start_level(&g_game, &lv);
    render_level_start(&g_game);
    return true;
}

static void new_game(uint32_t seed, int level)
{
    GameOptions opt = { MODE_COOP, true, true };
    game_init(&g_game, &opt, seed);
    for (int i = 0; i < g_players; i++) game_add_player(&g_game, i);
    start_level(level);
}

/* The original's pause-menu panels, reduced to a centred caption for now. */
static void draw_caption(const char *line1, const char *line2)
{
    int w = SDL_max(font_text_width(&g_font, line1), line2 ? font_text_width(&g_font, line2) : 0) + 40;
    int h = line2 ? 60 : 40;
    int x = HUD_W + (CANVAS_W - HUD_W - w) / 2, y = (CANVAS_H - h) / 2;
    video_fill_rect(x, y, w, h, (Color){ 0, 0, 0, 200 });
    font_draw(&g_font, x + (w - font_text_width(&g_font, line1)) / 2, y + 13, line1, true);
    if (line2) font_draw(&g_font, x + (w - font_text_width(&g_font, line2)) / 2, y + 33, line2, true);
}

int main(int argc, char **argv)
{
    int first_level = 1;
    for (int i = 1; i < argc; i++) {
        if (SDL_strcmp(argv[i], "-2") == 0) g_players = 2;
        else first_level = SDL_clamp(SDL_atoi(argv[i]), 1, LAST_LEVEL);
    }
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        SDL_Log("SDL_Init: %s", SDL_GetError());
        return 1;
    }
    if (!paths_init()) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Capman", "Cannot find the assets directory.", NULL);
        return 1;
    }
    if (!video_init("Capman")) return 1;
    if (!render_init() || !font_load(&g_font, asset_path("gfx/font.png"), 12, 14, -2)) return 1;
    bool have_audio = audio_init();
    if (have_audio) audio_music_play(MUSIC_GAME);

    const char *env;
    if ((env = SDL_getenv("CAPMAN_FILTER"))) video_set_filter((VideoFilter)SDL_atoi(env));
    g_autoplay = SDL_getenv("CAPMAN_AUTOPLAY") != NULL;
    const char *shot = SDL_getenv("CAPMAN_SCREENSHOT");
    long shot_at = (env = SDL_getenv("CAPMAN_SCREENSHOT_AT")) ? SDL_atoi(env) : 30;
    uint32_t seed = (env = SDL_getenv("CAPMAN_SEED")) ? (uint32_t)SDL_strtoul(env, NULL, 10) : (uint32_t)SDL_GetTicks();
    if (g_autoplay) SDL_srand(seed);
    new_game(seed, first_level);

    const Uint64 step_ns = SDL_NS_PER_SECOND / SIM_HZ;
    Uint64 last = SDL_GetTicksNS(), acc = 0;
    long steps = 0;
    bool running = true, paused = false;
    while (running) {
        input_begin_frame();
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) running = false;
            input_handle_event(&ev);
        }
        bool alt = (SDL_GetModState() & SDL_KMOD_ALT) != 0;
        if (key_pressed(SDL_SCANCODE_ESCAPE)) running = false;
        if (key_pressed(SDL_SCANCODE_F11) || (key_pressed(SDL_SCANCODE_RETURN) && alt)) video_toggle_fullscreen();
        if (key_pressed(SDL_SCANCODE_F1)) video_set_filter((video_get_filter() + 1) % FILTER_COUNT);
        if (key_repeated(SDL_SCANCODE_F5)) audio_set_sound_volume(audio_sound_volume() - 4);
        if (key_repeated(SDL_SCANCODE_F6)) audio_set_sound_volume(audio_sound_volume() + 4);
        if (key_repeated(SDL_SCANCODE_F7)) audio_set_music_volume(audio_music_volume() - 4);
        if (key_repeated(SDL_SCANCODE_F8)) audio_set_music_volume(audio_music_volume() + 4);
        if (key_pressed(SDL_SCANCODE_P)) paused = !paused;
        bool confirm = key_pressed(SDL_SCANCODE_RETURN) && !alt;

        uint8_t in[SIM_MAX_PLAYERS] = { 0 };
        for (int i = 0; i < g_players; i++) in[i] = g_autoplay ? auto_input(i) : read_keys(&KEYS[i]);

        switch (g_game.phase) {
        case PHASE_READY: /* the original's "get ready" panel closes when a player moves */
            for (int i = 0; i < g_players; i++)
                if (in[i] & (IN_UP | IN_DOWN | IN_LEFT | IN_RIGHT)) game_begin(&g_game);
            if (confirm) game_begin(&g_game);
            break;
        case PHASE_LEVEL_COMPLETE:
            if (confirm || g_autoplay) {
                if (g_level_no < LAST_LEVEL) start_level(g_level_no + 1);
                else new_game(seed + 1, 1); /* the game-completed screen is not ported yet */
            }
            break;
        case PHASE_GAME_OVER:
            if (confirm || g_autoplay) new_game(++seed, first_level);
            break;
        default: break;
        }

        Uint64 now = SDL_GetTicksNS();
        acc += now - last;
        last = now;
        if (acc > MAX_CATCHUP * step_ns) acc = MAX_CATCHUP * step_ns;
        while (acc >= step_ns) {
            acc -= step_ns;
            if (paused || g_game.phase != PHASE_PLAYING) continue;
            game_step(&g_game, in);
            render_events(&g_game);
            game_clear_events(&g_game);
            steps++;
        }

        video_begin_frame();
        render_game(&g_game, &g_font);
        char status[64];
        snprintf(status, sizeof status, "LEVEL %d", g_level_no);
        font_draw(&g_font, CANVAS_W - 10 - font_text_width(&g_font, status), 585, status, true);
        if (paused) draw_caption("PAUSED", NULL);
        else if (g_game.phase == PHASE_READY) draw_caption(g_game.level.name, "GET READY");
        else if (g_game.phase == PHASE_LEVEL_COMPLETE) draw_caption("LEVEL COMPLETE", "PRESS ENTER");
        else if (g_game.phase == PHASE_GAME_OVER) draw_caption("GAME OVER", "PRESS ENTER");
        video_end_frame();
        if (shot && steps >= shot_at) {
            if (!video_save_screenshot(shot)) SDL_Log("screenshot: %s", SDL_GetError());
            running = false;
        }
        video_present();
    }

    audio_shutdown();
    font_free(&g_font);
    render_shutdown();
    video_shutdown();
    SDL_Quit();
    return 0;
}
