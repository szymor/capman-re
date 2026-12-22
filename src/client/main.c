/* Capman client: intro, main menu, game, game-completed screen (WinMain 0x409280 and its
 * g_state dispatch). Games run on an embedded server (a thread, over the loopback transport);
 * the client only sends input and draws what the server sends back.
 *
 * Usage: capman [-2] [level]   start a game at once (-2: two players, hotseat); level is a
 *                              number (1..32) or a level file (.txt) played over and over
 * Keys:  F1 scaling filter, F11 or Alt+Enter fullscreen, F5/F6 sound volume,
 *        F7/F8 music volume; the rest as set up in the options.
 * Test hooks (environment): CAPMAN_WINDOW=WxH, CAPMAN_SEED=n, CAPMAN_AUTOPLAY=1 (random
 *        input, panels closed at once, a new game after game over), CAPMAN_SCREEN=intro|menu|
 *        completro|n (start there; n = menu page), CAPMAN_SCREENSHOT=file.png and
 *        CAPMAN_SCREENSHOT_AT=n (in a game: server frames, elsewhere and in the lobby: drawn frames),
 *        CAPMAN_SCREENSHOT_MS=n (instead: n ms after the start),
 *        CAPMAN_SCREENSHOT_DIR=dir (F12 saves dir/shotNN.png; with CAPMAN_RECORD=ms also a frame
 *        every ms milliseconds, as dir/recNNNNNN.bmp named by the time), CAPMAN_JOIN=host[:port] (join that
 *        game at once), CAPMAN_HOST=port (create a network game at once),
 *        CAPMAN_KEYS="ms key, ms +key, ms -key, ..." (scripted keys: tap, hold, release, at ms
 *        after the start; SDL key names such as Return, Right, Escape),
 *        CAPMAN_PAD="ms button, ms +button, ms -button, ms axis=value, ..." (a virtual gamepad with
 *        scripted buttons and axes; SDL names such as a, b, start, dpup, leftx, lefttrigger). */
#include "client/audio.h"
#include "client/font.h"
#include "client/input.h"
#include "client/intro.h"
#include "client/menu.h"
#include "client/paths.h"
#include "client/play.h"
#include "client/render.h"
#include "client/settings.h"
#include "client/ui.h"
#include "client/video.h"
#include "net/enet_host.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h> /* WinMain on Windows */
#include <stdio.h>

Font g_font;

typedef enum Screen { SCREEN_INTRO, SCREEN_MENU, SCREEN_PLAY, SCREEN_COMPLETRO, SCREEN_QUIT } Screen;

static Screen g_screen;
static PlayOptions g_play;
static char g_custom[1024];

/* CAPMAN_KEYS and CAPMAN_PAD: scripted key and virtual gamepad events for tests. */
typedef enum { STEP_KEY, STEP_BUTTON, STEP_AXIS } StepKind;
typedef struct KeyStep {
    uint64_t ms;
    StepKind kind;
    int code; /* scancode, gamepad button or axis */
    int value; /* down (0/1) or axis value */
} KeyStep;
static KeyStep g_steps[256];
static int g_step_count, g_step_next;
static SDL_Joystick *g_vpad;

static void add_event(uint64_t ms, StepKind kind, int code, int value)
{
    if (g_step_count == (int)SDL_arraysize(g_steps)) return;
    int i = g_step_count++;
    while (i > 0 && g_steps[i - 1].ms > ms) g_steps[i] = g_steps[i - 1], i--; /* keep them in time order */
    g_steps[i] = (KeyStep){ ms, kind, code, value };
}

static void add_step(uint64_t ms, SDL_Scancode sc, bool down) { add_event(ms, STEP_KEY, sc, down); }

static void parse_pad(const char *script)
{
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Capman test gamepad";
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    g_vpad = id ? SDL_OpenJoystick(id) : NULL;
    if (!g_vpad) {
        SDL_Log("CAPMAN_PAD: %s", SDL_GetError());
        return;
    }
    char buf[2048];
    SDL_strlcpy(buf, script, sizeof buf);
    char *save = NULL;
    for (char *item = SDL_strtok_r(buf, ",", &save); item; item = SDL_strtok_r(NULL, ",", &save)) {
        char name[64];
        unsigned long ms;
        int value;
        if (SDL_sscanf(item, " %lu %63[^=, ]=%d", &ms, name, &value) == 3) {
            SDL_GamepadAxis a = SDL_GetGamepadAxisFromString(name);
            if (a != SDL_GAMEPAD_AXIS_INVALID) add_event(ms, STEP_AXIS, a, value);
            continue;
        }
        if (SDL_sscanf(item, " %lu %63s", &ms, name) != 2) continue;
        char *n = name + (name[0] == '+' || name[0] == '-');
        SDL_GamepadButton b = SDL_GetGamepadButtonFromString(n);
        if (b == SDL_GAMEPAD_BUTTON_INVALID) {
            SDL_Log("CAPMAN_PAD: unknown button %s", n);
            continue;
        }
        if (name[0] != '-') add_event(ms, STEP_BUTTON, b, 1);
        if (name[0] != '+') add_event(ms + (name[0] == '-' ? 0 : 50), STEP_BUTTON, b, 0);
    }
}

static void parse_keys(const char *script)
{
    char buf[2048];
    SDL_strlcpy(buf, script, sizeof buf);
    char *save = NULL;
    for (char *item = SDL_strtok_r(buf, ",", &save); item; item = SDL_strtok_r(NULL, ",", &save)) {
        char name[64];
        unsigned long ms;
        if (SDL_sscanf(item, " %lu %63[^,]", &ms, name) != 2) continue;
        for (size_t n = SDL_strlen(name); n > 0 && name[n - 1] == ' '; n--) name[n - 1] = '\0'; /* "Right Ctrl" */
        char *key = name + (name[0] == '+' || name[0] == '-');
        SDL_Scancode sc = SDL_GetScancodeFromName(key);
        if (sc == SDL_SCANCODE_UNKNOWN) {
            SDL_Log("CAPMAN_KEYS: unknown key %s", key);
            continue;
        }
        if (name[0] != '-') add_step(ms, sc, true);
        if (name[0] != '+') add_step(ms + (name[0] == '-' ? 0 : 50), sc, false);
    }
}

static void push_steps(void)
{
    while (g_step_next < g_step_count && g_steps[g_step_next].ms <= SDL_GetTicks()) {
        const KeyStep *k = &g_steps[g_step_next++];
        if (k->kind == STEP_BUTTON) {
            if (g_vpad) SDL_SetJoystickVirtualButton(g_vpad, k->code, k->value != 0);
            continue;
        }
        if (k->kind == STEP_AXIS) {
            if (g_vpad) SDL_SetJoystickVirtualAxis(g_vpad, k->code, (Sint16)SDL_clamp(k->value, -32768, 32767));
            continue;
        }
        SDL_Event ev = { 0 };
        ev.type = k->value ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        ev.key.scancode = (SDL_Scancode)k->code;
        ev.key.key = SDL_GetKeyFromScancode((SDL_Scancode)k->code, SDL_KMOD_NONE, false);
        ev.key.down = k->value != 0;
        SDL_PushEvent(&ev);
    }
}
static char g_address[ADDRESS_MAX];
static int g_top_ten = -1; /* carried from a completed game through the completed screen */

static void set_screen(Screen s, int top_ten)
{
    switch (g_screen) { /* leave */
    case SCREEN_INTRO: intro_stop(); break;
    case SCREEN_MENU: menu_close(); break;
    case SCREEN_PLAY: play_stop(); break;
    case SCREEN_COMPLETRO: completro_stop(); break;
    default: break;
    }
    g_screen = s;
    bool ok = true;
    switch (s) {
    case SCREEN_INTRO: ok = intro_start(); break;
    case SCREEN_MENU: {
        const char *const *err = play_error();
        ok = menu_open(top_ten);
        if (ok && err) menu_show_error(err[0], err[1], err[2]);
        break;
    }
    case SCREEN_PLAY:
        /* DoInitGame stops the music; GET READY starts the game song. A network game first
         * waits in the lobby, which keeps the menu's song (the original set those games up in
         * its menus). */
        if (g_play.kind == PLAY_LOCAL) audio_music_stop();
        if (!play_start(&g_play)) { /* back to the menu, which says why */
            g_screen = SCREEN_MENU;
            const char *const *err = play_error();
            ok = menu_open(-1);
            if (ok && err) menu_show_error(err[0], err[1], err[2]);
        }
        break;
    case SCREEN_COMPLETRO: ok = completro_start(); break;
    default: break;
    }
    if (!ok) {
        SDL_Log("cannot open screen %d", s);
        g_screen = SCREEN_QUIT;
    }
}

static void global_keys(void)
{
    bool alt = (SDL_GetModState() & SDL_KMOD_ALT) != 0;
    if (key_pressed(SDL_SCANCODE_F11) || (key_pressed(SDL_SCANCODE_RETURN) && alt)) {
        video_toggle_fullscreen();
        g_settings.fullscreen = !g_settings.fullscreen;
    }
    if (key_pressed(SDL_SCANCODE_F1)) {
        g_settings.filter = (video_get_filter() + 1) % FILTER_COUNT;
        video_set_filter((VideoFilter)g_settings.filter);
    }
    int s = g_settings.sound_volume, m = g_settings.music_volume;
    if (key_repeated(SDL_SCANCODE_F5)) s -= VOLUME_STEP;
    if (key_repeated(SDL_SCANCODE_F6)) s += VOLUME_STEP;
    if (key_repeated(SDL_SCANCODE_F7)) m -= VOLUME_STEP;
    if (key_repeated(SDL_SCANCODE_F8)) m += VOLUME_STEP;
    g_settings.sound_volume = SDL_clamp(s, 0, 100);
    g_settings.music_volume = SDL_clamp(m, 0, 100);
    audio_set_sound_volume(g_settings.sound_volume);
    audio_set_music_volume(g_settings.music_volume);
}

int main(int argc, char **argv)
{
    int first_level = 0, players = 1;
    for (int i = 1; i < argc; i++) {
        size_t n = SDL_strlen(argv[i]);
        if (SDL_strcmp(argv[i], "-2") == 0) players = 2;
        else if (n > 4 && SDL_strcasecmp(argv[i] + n - 4, ".txt") == 0) SDL_strlcpy(g_custom, argv[i], sizeof g_custom);
        else first_level = SDL_clamp(SDL_atoi(argv[i]), 1, 32);
    }
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        SDL_Log("SDL_Init: %s", SDL_GetError());
        return 1;
    }
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) SDL_Log("no gamepads: %s", SDL_GetError()); /* opened as they connect */
    if (!paths_init()) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Capman", "Cannot find the assets directory.", NULL);
        return 1;
    }
    settings_load();
    if (!video_init("Capman")) return 1;
    if (!render_init() || !ui_init() || !font_load(&g_font, asset_path("gfx/font.png"), 12, 14, -2)) return 1;
    video_set_filter((VideoFilter)SDL_clamp(g_settings.filter, 0, FILTER_COUNT - 1));
    if (g_settings.fullscreen) video_toggle_fullscreen();
    audio_init();
    audio_set_sound_volume(g_settings.sound_volume);
    audio_set_music_volume(g_settings.music_volume);

    const char *env;
    bool autoplay = SDL_getenv("CAPMAN_AUTOPLAY") != NULL;
    const char *shot = SDL_getenv("CAPMAN_SCREENSHOT");
    long shot_at = (env = SDL_getenv("CAPMAN_SCREENSHOT_AT")) ? SDL_atoi(env) : 30;
    long shot_ms = (env = SDL_getenv("CAPMAN_SCREENSHOT_MS")) ? SDL_atoi(env) : 0;
    uint32_t seed = (env = SDL_getenv("CAPMAN_SEED")) ? (uint32_t)SDL_strtoul(env, NULL, 10) : (uint32_t)SDL_GetTicks();
    SDL_srand(seed);

    g_play = (PlayOptions){ PLAY_LOCAL, players, first_level ? first_level : 1, g_custom[0] ? g_custom : NULL, seed,
                            autoplay, NULL, 0 };
    g_screen = SCREEN_QUIT; /* nothing to leave yet */
    if ((env = SDL_getenv("CAPMAN_KEYS"))) parse_keys(env);
    if ((env = SDL_getenv("CAPMAN_PAD"))) parse_pad(env);
    const char *start = SDL_getenv("CAPMAN_SCREEN");
    const char *join = SDL_getenv("CAPMAN_JOIN");
    uint16_t join_port;
    if (join && net_parse_address(join, g_address, sizeof g_address, &join_port, NET_DEFAULT_PORT)) {
        g_play = (PlayOptions){ PLAY_JOIN, players, 1, NULL, seed, autoplay, g_address, join_port };
        set_screen(SCREEN_PLAY, -1);
    } else if (SDL_getenv("CAPMAN_HOST")) {
        int port = SDL_atoi(SDL_getenv("CAPMAN_HOST"));
        g_play = (PlayOptions){ PLAY_HOST, players, 1, NULL, seed, autoplay, NULL,
                                (uint16_t)(port > 0 && port < 65536 ? port : NET_DEFAULT_PORT) };
        set_screen(SCREEN_PLAY, -1);
    } else if (first_level || g_custom[0] || autoplay) set_screen(SCREEN_PLAY, -1);
    else if (start && !SDL_strcmp(start, "menu")) set_screen(SCREEN_MENU, -1);
    else if (start && !SDL_strcmp(start, "completro")) set_screen(SCREEN_COMPLETRO, -1);
    else if (start && start[0] >= '0' && start[0] <= '9') {
        set_screen(SCREEN_MENU, -1);
        menu_debug_page(SDL_atoi(start));
    } else set_screen(SCREEN_INTRO, -1);

    const char *shot_dir = SDL_getenv("CAPMAN_SCREENSHOT_DIR");
    long record_ms = (env = SDL_getenv("CAPMAN_RECORD")) ? SDL_atoi(env) : 0;
    uint64_t next_record = 0;
    int shot_no = 0;
    Uint64 last = SDL_GetTicksNS();
    long frames = 0;
    while (g_screen != SCREEN_QUIT) {
        input_begin_frame();
        push_steps();
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) set_screen(SCREEN_QUIT, -1);
            input_handle_event(&ev);
        }
        if (g_screen == SCREEN_QUIT) break;
        global_keys();
        Uint64 now = SDL_GetTicksNS();
        float dt = (float)(now - last) / 1e9f;
        last = now;
        if (dt > 0.8f) dt = 0.05f; /* as WinMain does */

        int top_ten = -1;
        MenuChoice choice;
        if (g_screen != SCREEN_PLAY) video_begin_frame();
        switch (g_screen) {
        case SCREEN_INTRO:
            if (intro_frame(dt)) set_screen(SCREEN_MENU, -1);
            break;
        case SCREEN_MENU:
            switch (menu_frame(dt, &choice)) {
            case MENU_START_GAME:
                snprintf(g_custom, sizeof g_custom, "%s", choice.custom_level);
                snprintf(g_address, sizeof g_address, "%s", choice.address);
                static const PlayKind KINDS[] = { PLAY_LOCAL, PLAY_HOST, PLAY_JOIN };
                g_play = (PlayOptions){ KINDS[choice.kind], choice.players, 1, g_custom[0] ? g_custom : NULL,
                                        (uint32_t)SDL_GetTicks(), false, g_address, choice.port };
                set_screen(SCREEN_PLAY, -1);
                break;
            case MENU_QUIT: set_screen(SCREEN_QUIT, -1); break;
            default: break;
            }
            break;
        case SCREEN_PLAY:
            switch (play_frame(dt, &top_ten)) {
            case PLAY_TO_MENU:
                if (autoplay) {
                    g_play.seed++;
                    set_screen(SCREEN_PLAY, -1);
                } else {
                    set_screen(SCREEN_MENU, top_ten);
                }
                break;
            case PLAY_COMPLETED:
                g_top_ten = top_ten;
                set_screen(SCREEN_COMPLETRO, -1);
                break;
            default: break;
            }
            break;
        case SCREEN_COMPLETRO:
            if (completro_frame(dt)) set_screen(SCREEN_MENU, g_top_ten);
            break;
        default: break;
        }
        if (g_screen == SCREEN_QUIT) break;
        video_end_frame();
        frames++;
        if (shot_dir && record_ms > 0 && SDL_GetTicks() >= next_record) {
            char path[1100];
            snprintf(path, sizeof path, "%s/rec%06llu.bmp", shot_dir, (unsigned long long)SDL_GetTicks());
            video_save_screenshot(path);
            next_record = SDL_GetTicks() + (uint64_t)record_ms;
        }
        if (shot_dir && key_pressed(SDL_SCANCODE_F12)) {
            char path[1100];
            snprintf(path, sizeof path, "%s/shot%02d.png", shot_dir, shot_no++);
            if (!video_save_screenshot(path)) SDL_Log("screenshot: %s", SDL_GetError());
        }
        long at = g_screen == SCREEN_PLAY && play_frames() ? (long)play_frames() : frames; /* the lobby: drawn */
        if (shot && (shot_ms ? (long)SDL_GetTicks() >= shot_ms : at >= shot_at)) {
            if (!video_save_screenshot(shot)) SDL_Log("screenshot: %s", SDL_GetError());
            set_screen(SCREEN_QUIT, -1);
            break;
        }
        video_present();
    }

    settings_save();
    audio_shutdown();
    input_shutdown();
    if (g_vpad) SDL_CloseJoystick(g_vpad);
    font_free(&g_font);
    ui_shutdown();
    render_shutdown();
    video_shutdown();
    SDL_Quit();
    return 0;
}
