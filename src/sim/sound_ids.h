/* Sound effect ids, shared by the simulation (which decides what is heard, including the
 * random variant picks of the original) and the client (which plays them). */
#ifndef CAPMAN_SIM_SOUND_IDS_H
#define CAPMAN_SIM_SOUND_IDS_H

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

#endif
