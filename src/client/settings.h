/* Player settings and best scores, kept in a text file in the user's preferences directory
 * (SDL_GetPrefPath), one "key = value" per line. The defaults are those of the original's
 * settings.dat; what the original stored there for DirectPlay is gone, and the colour depth
 * option became the scaling filter. */
#ifndef CAPMAN_CLIENT_SETTINGS_H
#define CAPMAN_CLIENT_SETTINGS_H

#include <SDL3/SDL_scancode.h>
#include <stdbool.h>
#include <stdint.h>

enum { ACT_UP, ACT_DOWN, ACT_LEFT, ACT_RIGHT, ACT_FIRE, ACT_SPECIAL, ACT_COUNT };

#define NAME_MAX_LEN 14 /* characters, as the menu allows */
#define BEST_SCORES  10
#define VOLUME_STEP  4

typedef struct BestScore {
    char name[NAME_MAX_LEN + 1];
    uint32_t score;
    uint8_t level;
} BestScore;

typedef struct Settings {
    int sound_volume, music_volume; /* 0..100 */
    SDL_Scancode keys[2][ACT_COUNT];
    bool blood;
    char names[2][NAME_MAX_LEN + 1];
    int filter;
    bool fullscreen;
    BestScore best[BEST_SCORES];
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
