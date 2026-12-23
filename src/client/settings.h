/* Player settings and best scores, kept in a text file in the user's preferences directory
 * (SDL_GetPrefPath), one "key = value" per line. The defaults are those of the original's
 * settings.dat; the DirectPlay connection settings became an address and a port, and the
 * colour depth option became the scaling filter. */
#ifndef CAPMAN_CLIENT_SETTINGS_H
#define CAPMAN_CLIENT_SETTINGS_H

#include <SDL3/SDL_scancode.h>
#include <stdbool.h>
#include <stdint.h>

enum { ACT_UP, ACT_DOWN, ACT_LEFT, ACT_RIGHT, ACT_FIRE, ACT_SPECIAL, ACT_COUNT };

#define NAME_MAX_LEN 14 /* characters, as the menu allows */
#define BEST_SCORES  10
#define VOLUME_STEP  4
#define ADDRESS_MAX  64
#define PASSWORD_MAX 25 /* 24 characters, within NET_PASSWORD_MAX */

typedef struct BestScore {
    char name[NAME_MAX_LEN + 1];
    uint32_t score;
    uint8_t level;
} BestScore;

typedef struct Settings {
    int sound_volume, music_volume; /* 0..100 */
    SDL_Scancode keys[2][ACT_COUNT];
    /* gamepads (new): which one each player uses (1..PAD_MAX, 0 none), its buttons
     * (SDL_GamepadButton, PAD_BTN_LT/RT or PAD_BTN_NONE) and whether the left stick moves */
    int pad[2];
    int pad_buttons[2][ACT_COUNT];
    bool pad_stick[2];
    bool blood;
    char names[2][NAME_MAX_LEN + 1];
    int filter;
    bool fullscreen;
    BestScore best[BEST_SCORES];
    /* multiplayer (the original's network settings, 0x429c2c..0x429c7f) */
    int net_mode;                  /* GameMode: MODE_DEATHMATCH (the original's default), ... */
    int net_local_players;         /* 1 or 2 */
    char net_game_name[NAME_MAX_LEN + 1];
    char net_address[ADDRESS_MAX]; /* host[:port] to join; empty: search the LAN */
    int net_port;                  /* port of a game we create */
    char net_password[PASSWORD_MAX]; /* sent when joining (capman-server --password) */
    bool net_bugs;                 /* BUGS IN MULTIPLAYER GAME, default no */
    int net_dm_minutes;            /* DEATHMATCH NEW LEVEL IN, 2..30, default 4 */
} Settings;

extern Settings g_settings;

void settings_defaults(Settings *s);
/* Load the settings file, or the defaults when there is none. */
void settings_load(void);
bool settings_save(void);

/* UpdateBestScores 0x40ae40: insert a score into the table. Returns the row, or -1 if it is
 * not a top ten score. */
int best_scores_insert(const char *name, uint32_t score, int level);

/* KeyName 0x410ac0: the name the menus show for a key. */
const char *key_name(SDL_Scancode sc);

#endif
