/* The game simulation: a port of the original's in-game logic (Game_Frame 0x409a00 and
 * everything it calls). Pure C, no SDL, no I/O, deterministic: the same seed, levels and
 * inputs give the same game. The server owns a Game and steps it at SIM_HZ; clients read its
 * state (directly, or from snapshots) to draw it.
 *
 * Differences from the original, by design:
 * - Fixed timestep (1/SIM_HZ) instead of the measured frame time, and a simulated millisecond
 *   clock instead of timeGetTime().
 * - Up to four players in every mode. The original's single player and hotseat modes are one
 *   co-operative mode here; network deathmatch and eatmatch are the other two.
 * - Levels may be narrower or wider than 21 columns (up to LEVEL_MAX_W).
 * - Everything the original only did for drawing (level surface updates, sounds, messages)
 *   is reported as events for the client.
 *
 * Coordinates are the original's screen pixels: the level's top-left corner is at
 * (SIM_ORIGIN_X, SIM_ORIGIN_Y), so float rounding and truncation behave as in the original. */
#ifndef CAPMAN_SIM_GAME_H
#define CAPMAN_SIM_GAME_H

#include "sim/level.h"
#include "sim/sound_ids.h"
#include "sim/sprite.h"

#include <stdbool.h>
#include <stdint.h>

#define SIM_HZ 60
#define SIM_DT (1.0f / SIM_HZ)
#define SIM_ORIGIN_X 280
#define SIM_ORIGIN_Y 10

#define SIM_MAX_PLAYERS 4
#define SIM_MAX_BUGS    (3 * 32)
#define SIM_BULLETS     10
#define SIM_MAX_EFFECTS 10
#define SIM_SMOKE       16
#define SIM_MAX_BLOOD   50
#define SIM_MAX_FUSES   8
#define SIM_BONUS_SLOTS 4
#define SIM_MAX_EVENTS  512

#define NOBODY 0xff /* attacker / owner: no player */

typedef enum GameMode { MODE_COOP, MODE_DEATHMATCH, MODE_EATMATCH } GameMode;

typedef enum GamePhase {
    PHASE_READY,          /* level shown, waiting for the players (frozen) */
    PHASE_PLAYING,
    PHASE_LEVEL_COMPLETE, /* every capsule eaten (frozen) */
    PHASE_GAME_OVER,      /* no players left (co-op) */
} GamePhase;

/* Player input, one bit per key, sampled every step. */
enum { IN_UP = 1, IN_DOWN = 2, IN_LEFT = 4, IN_RIGHT = 8, IN_FIRE = 16, IN_DROP = 32 };

/* Bonus ids, as stored by the original (type + 1). */
enum {
    BONUS_NONE,
    BONUS_PISTOL, BONUS_SHOTGUN, BONUS_CHAINGUN,
    BONUS_MINE, BONUS_DYNAMITE, BONUS_NUKE,
    BONUS_HEALTH, BONUS_RUBBER, BONUS_SPEED,
};

enum { WEAPON_PISTOL, WEAPON_SHOTGUN, WEAPON_CHAINGUN };

enum { EXPLOSION_MINE = 1, EXPLOSION_NUKE = 2, EXPLOSION_DYNAMITE = 3 };

typedef enum EventType {
    EV_SOUND,           /* a = SoundId */
    EV_SOUND_STOP,      /* a = SoundId */
    EV_MESSAGE,         /* a = MessageId */
    EV_CAPSULE_EATEN,   /* x, y = cell */
    EV_MINE_PLACED,     /* x, y = cell */
    EV_MINE_EXPLODED,   /* x, y = cell */
    EV_BLOOD_DECAL,     /* x, y = pixel (24x24 splat) */
    EV_PLAYER_OUT,      /* a = player, out of lives */
} EventType;

typedef enum MessageId {
    MSG_SCORE_1000,
    MSG_EXTRA_LIFE,
    MSG_NEW_BUG_10,   /* NEW BUG..10 SECS */
    MSG_NEW_BUG_5,
    MSG_NEW_LEVEL_10, /* NEW LEVEL..10 SECS (deathmatch) */
    MSG_NEW_LEVEL_5,
} MessageId;

typedef struct GameEvent {
    uint8_t type, a;
    int16_t x, y;
} GameEvent;

typedef struct Weapon {
    Sprite bullets[SIM_BULLETS];
    uint8_t type;     /* WEAPON_* */
    uint8_t damage;
    bool rubber;      /* bullets bounce off walls */
    uint8_t next;     /* next bullet slot */
    uint32_t last_shot, interval; /* ms */
} Weapon;

typedef struct Player {
    bool present;
    Sprite spr;
    int16_t lives;     /* co-op: lives left; network modes: deaths */
    int32_t score;     /* co-op: score; deathmatch: kills; eatmatch: capsules */
    uint8_t attacker;  /* last player to hurt us, or NOBODY */
    uint8_t special;   /* BONUS_MINE..BONUS_SPEED held, or 0 */
    uint8_t extra_lives; /* score bands already rewarded with a life */
    int16_t health;
    uint8_t wish_dir;  /* direction of the last pressed arrow; 1 = none yet */
    bool firing;       /* fire was held last step */
    bool hurt;         /* playing the hurt animation */
    bool dying;        /* death or birth animation */
    bool blinking;     /* just spawned and not moved yet: invulnerable */
    bool bug_contact;
    bool smoke_contact;
    uint32_t bug_contact_time;
    float base_speed;
    Weapon weapon;
} Player;

typedef struct Bug {
    bool present;
    Sprite spr;
    uint8_t type;      /* BUG_YELLOW, BUG_RED, BUG_BLUE */
    uint8_t attacker;
    float base_speed;
    bool turning;      /* playing a turn animation */
    bool dying;        /* death or birth animation */
    int health;
    bool firing;
    uint8_t wish_dir;  /* 0xff = none */
    bool armed;        /* boss: has a weapon (type == wall colour) */
    bool smoke_contact;
    uint32_t last_decision;
    Weapon weapon;
} Bug;

typedef struct Explosion {
    bool present;
    uint8_t type, owner;
    Sprite bang;
    bool smoke_alive[SIM_SMOKE];
    Sprite smoke[SIM_SMOKE];
} Explosion;

typedef struct Fuse {
    bool present;
    uint8_t owner;
    Sprite spr;
} Fuse;

typedef struct BonusSlot {
    uint8_t type;  /* BONUS_*, 0 = empty */
    uint16_t age;  /* steps */
} BonusSlot;

typedef struct GameOptions {
    GameMode mode;
    bool bugs;   /* the original's network games have no bugs by default */
    bool blood;  /* gore setting; it also changes the random number sequence */
    uint8_t dm_minutes; /* deathmatch: a new level after this long (2..30; 0 = 4, the default) */
} GameOptions;

typedef struct Game {
    GameOptions opt;
    GamePhase phase;
    uint32_t rng;
    uint32_t tick;
    uint32_t now_ms;
    /* the original's 5 s window timer (WM_TIMER in WndProc 0x408a80): new bugs in co-op, the
     * deathmatch level time; it runs only while the game is played */
    uint32_t timer_steps; /* steps since the last tick */
    uint16_t timer_secs;  /* g_timerSecs 0x429900 */

    /* level */
    LevelData level;
    uint8_t tiles[LEVEL_H][LEVEL_MAX_W];
    uint8_t mine_owner[LEVEL_H][LEVEL_MAX_W];
    int wall_color;
    int capsules;
    SimBounds bounds;
    BonusSlot bonus[SIM_BONUS_SLOTS];
    uint32_t last_bonus_try;
    bool shaking;
    int shake_frames, shake_x, shake_y;

    Player players[SIM_MAX_PLAYERS];
    Bug bugs[SIM_MAX_BUGS];
    int bug_count;
    Explosion effects[SIM_MAX_EFFECTS];
    bool blood_alive[SIM_MAX_BLOOD];
    Sprite blood[SIM_MAX_BLOOD];
    Fuse fuses[SIM_MAX_FUSES];

    GameEvent events[SIM_MAX_EVENTS]; /* cleared by the caller (game_clear_events) */
    int event_count;
} Game;

void game_init(Game *g, const GameOptions *opt, uint32_t seed);
/* Add player idx (0..3) to the game. Takes effect at the next level start. */
void game_add_player(Game *g, int idx);
/* In co-op, the next step of play with no player left is game over. */
void game_remove_player(Game *g, int idx);
/* Start a level (StartGameObjects / ChangeLevel): picks the wall colour, resets the level,
 * respawns the players, creates the bugs. Phase becomes READY (co-op) or PLAYING. */
void game_start_level(Game *g, const LevelData *lv);
/* Leave PHASE_READY. */
void game_begin(Game *g);
/* The game carries on after a pause: the original re-armed its 5 s timer (SetTimer) when a
 * panel closed, so the period starts again. game_begin does this too. */
void game_restart_timer(Game *g);
/* One step of 1/SIM_HZ s. Does nothing unless the phase is PLAYING. */
void game_step(Game *g, const uint8_t input[SIM_MAX_PLAYERS]);
void game_clear_events(Game *g);

/* MSVC rand() and RandRange(lo, hi), inclusive; exposed for the server's level picks. */
int game_rand(Game *g);
int game_rand_range(Game *g, int lo, int hi);

/* Client-side prediction (not in the original): the state that moves a player, and the part
 * of Player_Update that moves it, run on a Game that holds only the level's walls. Firing,
 * pickups, damage and capsules stay with the server. */
typedef struct PlayerMotion {
    Sprite spr;
    uint8_t wish_dir;
    float base_speed;
    bool dying, hurt, blinking;
} PlayerMotion;
void game_player_motion(const Game *g, int idx, PlayerMotion *m);
/* Just the walls and the wrap-around bounds of a level: enough for game_predict_move. */
void game_setup_walls(Game *g, const uint8_t tiles[LEVEL_H][LEVEL_MAX_W], int w, int h);
/* One step of player movement with input in. */
void game_predict_move(const Game *g, PlayerMotion *m, uint8_t in);

/* Level geometry helpers (also used by the client). */
int game_tile_at(const Game *g, int px, int py); /* 0 outside the grid */
bool game_wall_at(const Game *g, int px, int py);

#endif
