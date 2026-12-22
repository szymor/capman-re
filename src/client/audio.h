/* Audio: S3M music and sound effects through SDL3_mixer. */
#ifndef CAPMAN_CLIENT_AUDIO_H
#define CAPMAN_CLIENT_AUDIO_H

#include <stdbool.h>

/* One entry per sample of the original game (assets/sfx/): id, file, channel. The original
 * plays every sound on one of 8 fixed MIDAS channels, so a new sound cuts off the previous one
 * on the same channel; the channels below are taken from the Snd_* functions of Capman.exe. */
#define CAPMAN_SOUNDS(X)                                   \
    X(SND_MENU_CHOOSE, "menuchoose", 0)                       \
    X(SND_MENU_MOVE, "menumove", 1)                           \
    X(SND_ERROR, "error", 0)                                  \
    X(SND_MENU_IN, "menuin", 2)                               \
    X(SND_MENU_OUT, "menuout", 3)                             \
    X(SND_INTRO, "intro", 0)                                  \
    X(SND_PLAYER_DIE, "player/die", 7)                        \
    X(SND_PLAYER_BORN, "player/born", 5)                      \
    X(SND_PLAYER_DAMAGE, "player/damage", 4)                  \
    X(SND_PISTOL, "pistol", 0)                                \
    X(SND_SHOTGUN, "shotgun", 1)                              \
    X(SND_CHAINGUN, "chaingun", 2)                            \
    X(SND_BOUNCE1, "bounce1", 4)                              \
    X(SND_BOUNCE2, "bounce2", 4)                              \
    X(SND_BOUNCE3, "bounce3", 4)                              \
    X(SND_BIGBANG, "bigbang", 5)                              \
    X(SND_DYNYBANG, "dynybang", 5)                            \
    X(SND_MINEBANG, "minebang", 5)                            \
    X(SND_YELLOWBUG_DAMAGE1, "yellobug/damage1", 4)           \
    X(SND_YELLOWBUG_DAMAGE2, "yellobug/damage2", 4)           \
    X(SND_YELLOWBUG_DAMAGE3, "yellobug/damage3", 4)           \
    X(SND_YELLOWBUG_DIE, "yellobug/die", 7)                   \
    X(SND_YELLOWBUG_BORN, "yellobug/born", 5)                 \
    X(SND_REDBUG_DAMAGE1, "redbug/damage1", 4)                \
    X(SND_REDBUG_DAMAGE2, "redbug/damage2", 4)                \
    X(SND_REDBUG_DAMAGE3, "redbug/damage3", 4)                \
    X(SND_REDBUG_DIE, "redbug/die", 7)                        \
    X(SND_REDBUG_BORN, "redbug/born", 5)                      \
    X(SND_BLUEBUG_DAMAGE1, "bluebug/damage1", 4)              \
    X(SND_BLUEBUG_DAMAGE2, "bluebug/damage2", 4)              \
    X(SND_BLUEBUG_DAMAGE3, "bluebug/damage3", 4)              \
    X(SND_BLUEBUG_DIE, "bluebug/die", 7)                      \
    X(SND_BLUEBUG_BORN, "bluebug/born", 5)                    \
    X(SND_EAT, "eat", 6)                                      \
    X(SND_NEWBONUS, "newbonus", 6)                            \
    X(SND_BONUSGONE, "bonusgone", 6)                          \
    X(SND_GOTBONUS, "gotbonus", 6)                            \
    X(SND_FUSE, "fuse", 7)

typedef enum SoundId {
#define X(id, file, channel) id,
    CAPMAN_SOUNDS(X)
#undef X
    SND_COUNT
} SoundId;

typedef enum MusicId { MUSIC_TITLE, MUSIC_GAME, MUSIC_CREDITS, MUSIC_COUNT } MusicId;

#define VOLUME_MAX 64 /* as in the original (MIDAS volume scale) */

/* Returns false if audio is unavailable; the other functions are then no-ops. */
bool audio_init(void);
void audio_shutdown(void);

void audio_play(SoundId id);
void audio_stop(SoundId id); /* stops every playing instance (used for the fuse sound) */
void audio_music_play(MusicId id);
void audio_music_stop(void);

void audio_set_sound_volume(int v); /* 0..VOLUME_MAX */
void audio_set_music_volume(int v);
int audio_sound_volume(void);
int audio_music_volume(void);

#endif
