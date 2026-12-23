#include "client/settings.h"

#include "client/input.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

Settings g_settings;

void settings_defaults(Settings *s)
{
    static const SDL_Scancode KEYS[2][ACT_COUNT] = {
        { SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_RCTRL,
          SDL_SCANCODE_RALT },
        { SDL_SCANCODE_D, SDL_SCANCODE_C, SDL_SCANCODE_X, SDL_SCANCODE_V, SDL_SCANCODE_Q, SDL_SCANCODE_W },
    };
    memset(s, 0, sizeof *s);
    s->sound_volume = 100;
    s->music_volume = 20;
    memcpy(s->keys, KEYS, sizeof KEYS);
    static const int BUTTONS[ACT_COUNT] = { SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN,
                                            SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
                                            SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST };
    for (int p = 0; p < 2; p++) {
        s->pad[p] = p + 1;
        memcpy(s->pad_buttons[p], BUTTONS, sizeof BUTTONS);
        s->pad_stick[p] = true;
    }
    s->blood = true;
    strcpy(s->names[0], "CAPMAN1");
    strcpy(s->names[1], "CAPMAN2");
    s->net_mode = 1; /* MODE_DEATHMATCH */
    s->net_local_players = 1;
    strcpy(s->net_game_name, "CAPMAN");
    s->net_port = 26500;
    s->net_bugs = false;
    s->net_dm_minutes = 4;
    s->filter = 0;
    for (int i = 0; i < BEST_SCORES; i++) s->best[i] = (BestScore){ "CAPMAN", 1000, 1 };
}

static const char *const ACT_NAMES[ACT_COUNT] = { "up", "down", "left", "right", "fire", "special" };

/* Gamepad buttons in the file: SDL's names ("a", "dpup", ...), plus the triggers. */
static const char *button_to_string(int b)
{
    if (b == PAD_BTN_LT) return "lefttrigger";
    if (b == PAD_BTN_RT) return "righttrigger";
    const char *n = b >= 0 && b < SDL_GAMEPAD_BUTTON_COUNT ? SDL_GetGamepadStringForButton((SDL_GamepadButton)b) : NULL;
    return n ? n : "none";
}

static int button_from_string(const char *s)
{
    if (!strcmp(s, "lefttrigger")) return PAD_BTN_LT;
    if (!strcmp(s, "righttrigger")) return PAD_BTN_RT;
    SDL_GamepadButton b = SDL_GetGamepadButtonFromString(s);
    return b == SDL_GAMEPAD_BUTTON_INVALID ? PAD_BTN_NONE : (int)b;
}

static char *settings_path(void)
{
    static char path[1024];
    char *dir = SDL_GetPrefPath(NULL, "capman");
    if (!dir) return NULL;
    snprintf(path, sizeof path, "%ssettings.cfg", dir);
    SDL_free(dir);
    return path;
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

static void copy_name(char *dst, const char *src)
{
    snprintf(dst, NAME_MAX_LEN + 1, "%s", src);
}

static void parse_line(Settings *s, char *line, int *best_rows)
{
    char *eq = strchr(line, '=');
    if (!eq || line[0] == '#') return;
    *eq = 0;
    char *key = trim(line), *val = trim(eq + 1);
    int v = SDL_atoi(val);
    if (!strcmp(key, "sound_volume")) s->sound_volume = SDL_clamp(v, 0, 100);
    else if (!strcmp(key, "music_volume")) s->music_volume = SDL_clamp(v, 0, 100);
    else if (!strcmp(key, "blood")) s->blood = v != 0;
    else if (!strcmp(key, "filter")) s->filter = v;
    else if (!strcmp(key, "fullscreen")) s->fullscreen = v != 0;
    else if (!strcmp(key, "player1_name")) copy_name(s->names[0], val);
    else if (!strcmp(key, "player2_name")) copy_name(s->names[1], val);
    else if (!strcmp(key, "net_mode")) s->net_mode = SDL_clamp(v, 0, 2);
    else if (!strcmp(key, "net_local_players")) s->net_local_players = SDL_clamp(v, 1, 2);
    else if (!strcmp(key, "net_game_name")) copy_name(s->net_game_name, val);
    else if (!strcmp(key, "net_address")) snprintf(s->net_address, sizeof s->net_address, "%s", val);
    else if (!strcmp(key, "net_password")) snprintf(s->net_password, sizeof s->net_password, "%s", val);
    else if (!strcmp(key, "net_port")) s->net_port = v >= 1 && v <= 65535 ? v : 26500;
    else if (!strcmp(key, "net_bugs")) s->net_bugs = v != 0;
    else if (!strcmp(key, "net_dm_minutes")) s->net_dm_minutes = SDL_clamp(v & ~1, 2, 30);
    else if (!strcmp(key, "best") && *best_rows < BEST_SCORES) {
        /* best = <score> <level> <name> */
        unsigned score, level;
        int n = 0;
        if (sscanf(val, "%u %u %n", &score, &level, &n) >= 2 && n > 0) {
            BestScore *b = &s->best[(*best_rows)++];
            b->score = score;
            b->level = (uint8_t)SDL_clamp((int)level, 1, 255);
            copy_name(b->name, val + n);
        }
    } else {
        for (int p = 0; p < 2; p++) {
            char name[40];
            snprintf(name, sizeof name, "player%d_pad", p + 1);
            if (!strcmp(key, name)) s->pad[p] = SDL_clamp(v, 0, PAD_MAX);
            snprintf(name, sizeof name, "player%d_pad_stick", p + 1);
            if (!strcmp(key, name)) s->pad_stick[p] = v != 0;
            for (int a = 0; a < ACT_COUNT; a++) {
                snprintf(name, sizeof name, "player%d_%s", p + 1, ACT_NAMES[a]);
                if (!strcmp(key, name)) {
                    SDL_Scancode sc = SDL_GetScancodeFromName(val);
                    if (sc != SDL_SCANCODE_UNKNOWN) s->keys[p][a] = sc;
                }
                snprintf(name, sizeof name, "player%d_pad_%s", p + 1, ACT_NAMES[a]);
                if (!strcmp(key, name)) s->pad_buttons[p][a] = button_from_string(val);
            }
        }
    }
}

void settings_load(void)
{
    settings_defaults(&g_settings);
    const char *path = settings_path();
    FILE *f = path ? fopen(path, "r") : NULL;
    if (!f) return;
    char line[256];
    int best_rows = 0;
    while (fgets(line, sizeof line, f)) parse_line(&g_settings, line, &best_rows);
    fclose(f);
}

bool settings_save(void)
{
    const Settings *s = &g_settings;
    const char *path = settings_path();
    FILE *f = path ? fopen(path, "w") : NULL;
    if (!f) return false;
    fprintf(f, "# Capman settings\n");
    fprintf(f, "sound_volume = %d\nmusic_volume = %d\n", s->sound_volume, s->music_volume);
    fprintf(f, "blood = %d\nfilter = %d\nfullscreen = %d\n", s->blood, s->filter, s->fullscreen);
    fprintf(f, "player1_name = %s\nplayer2_name = %s\n", s->names[0], s->names[1]);
    for (int p = 0; p < 2; p++)
        for (int a = 0; a < ACT_COUNT; a++)
            fprintf(f, "player%d_%s = %s\n", p + 1, ACT_NAMES[a], SDL_GetScancodeName(s->keys[p][a]));
    for (int p = 0; p < 2; p++) {
        fprintf(f, "player%d_pad = %d\nplayer%d_pad_stick = %d\n", p + 1, s->pad[p], p + 1, s->pad_stick[p]);
        for (int a = 0; a < ACT_COUNT; a++)
            fprintf(f, "player%d_pad_%s = %s\n", p + 1, ACT_NAMES[a], button_to_string(s->pad_buttons[p][a]));
    }
    fprintf(f, "net_mode = %d\nnet_local_players = %d\nnet_game_name = %s\n", s->net_mode, s->net_local_players,
            s->net_game_name);
    fprintf(f, "net_address = %s\nnet_port = %d\nnet_bugs = %d\nnet_dm_minutes = %d\n", s->net_address, s->net_port,
            s->net_bugs, s->net_dm_minutes);
    fprintf(f, "net_password = %s\n", s->net_password);
    for (int i = 0; i < BEST_SCORES; i++)
        fprintf(f, "best = %u %u %s\n", s->best[i].score, s->best[i].level, s->best[i].name);
    return fclose(f) == 0;
}

int best_scores_insert(const char *name, uint32_t score, int level)
{
    BestScore *b = g_settings.best;
    int row = 0;
    while (row < BEST_SCORES && b[row].score >= score) row++; /* a tie does not get in */
    if (row == BEST_SCORES) return -1;
    memmove(&b[row + 1], &b[row], (BEST_SCORES - 1 - row) * sizeof *b);
    copy_name(b[row].name, name);
    b[row].score = score;
    b[row].level = (uint8_t)SDL_clamp(level, 1, 255);
    return row;
}

const char *key_name(SDL_Scancode sc)
{
    static const struct {
        SDL_Scancode sc;
        const char *name;
    } NAMES[] = {
        { SDL_SCANCODE_ESCAPE, "ESC" },        { SDL_SCANCODE_RETURN, "ENTER" },
        { SDL_SCANCODE_LCTRL, "L CONTROL" },   { SDL_SCANCODE_RCTRL, "R CONTROL" },
        { SDL_SCANCODE_LSHIFT, "L SHIFT" },    { SDL_SCANCODE_RSHIFT, "R SHIFT" },
        { SDL_SCANCODE_LALT, "L ALT" },        { SDL_SCANCODE_RALT, "R ALT" },
        { SDL_SCANCODE_LGUI, "L WIN" },        { SDL_SCANCODE_RGUI, "R WIN" },
        { SDL_SCANCODE_UP, "ARROW UP" },       { SDL_SCANCODE_DOWN, "ARROW DOWN" },
        { SDL_SCANCODE_LEFT, "ARROW LEFT" },   { SDL_SCANCODE_RIGHT, "ARROW RIGHT" },
        { SDL_SCANCODE_PAGEUP, "PAGEUP" },     { SDL_SCANCODE_PAGEDOWN, "PAGEDOWN" },
        { SDL_SCANCODE_CAPSLOCK, "CAPS LOCK" }, { SDL_SCANCODE_NUMLOCKCLEAR, "NUMLOCK" },
        { SDL_SCANCODE_SCROLLLOCK, "SCROLL LOCK" }, { SDL_SCANCODE_KP_ENTER, "NUMPAD ENTER" },
        { SDL_SCANCODE_APPLICATION, "APPS KEY" },
    };
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; i++)
        if (NAMES[i].sc == sc) return NAMES[i].name;
    static char buf[32];
    const char *n = SDL_GetScancodeName(sc);
    if (!n || !*n) return "?";
    size_t k = 0;
    for (; n[k] && k < sizeof buf - 1; k++) {
        char c = n[k];
        buf[k] = c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
    }
    buf[k] = 0;
    if (!strncmp(buf, "KEYPAD ", 7)) memcpy(buf, "NUMPAD ", 7); /* "NUMPAD 7" like the original */
    return buf;
}
