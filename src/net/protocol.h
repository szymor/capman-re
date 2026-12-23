/* The client-server protocol. Pure C, no SDL, no I/O: messages are encoded into and decoded
 * from byte buffers, which a transport (net/transport.h) carries.
 *
 * Every packet starts with a message id byte. Integers are little-endian. A client that
 * connects sends C_HELLO with PROTOCOL_VERSION; the server answers S_WELCOME or S_REJECT.
 *
 * Reliable, ordered messages: everything except C_INPUT and S_SNAPSHOT, which are sent
 * unreliably (a lost one is replaced by the next).
 *
 * The server sends, per simulation step, the step's events (S_EVENTS) and then a snapshot
 * (S_SNAPSHOT): a View, the list of sprites to draw plus the HUD values. The client keeps its
 * own copy of the level (S_LEVEL) and applies the level events (capsule eaten, mines, blood)
 * to it; a client that joins during a level gets the level and then all of its level events
 * so far, marked as a replay. */
#ifndef CAPMAN_NET_PROTOCOL_H
#define CAPMAN_NET_PROTOCOL_H

#include "net/wire.h"
#include "sim/game.h"

#define PROTOCOL_VERSION 3
#define NET_NAME_MAX     16 /* including the terminator */
#define NET_MAX_LOCAL    2  /* players per client (hotseat) */
#define NET_PACKET_MAX   (64 * 1024)
#define NET_INPUT_MAX    8  /* inputs per C_INPUT: the newest and the ones before it */

typedef enum MsgId {
    /* client -> server */
    C_HELLO = 1,   /* u16 version, u8 n, n x str name */
    C_INPUT,       /* u32 seq of the newest, u32 frame of the newest snapshot received (0 = none),
                      u8 n, u8 count, count x n x u8 input (IN_* bits), oldest first: one input
                      per simulation step, repeated in later packets so that a lost packet costs
                      nothing */
    C_CONFIRM,     /* continue: leave "get ready", next level, new game */
    C_PAUSE,       /* u8 on; honoured only when the server has a single client */
    C_START,       /* the host starts the game from the lobby */

    /* server -> client */
    S_WELCOME = 64, /* u16 version, u8 n, n x u8 player slot */
    S_REJECT,       /* str reason */
    S_ROSTER,       /* 4 x (u8 present, str name), u8 host slot, u8 started, u8 mode */
    S_LEVEL,        /* ViewLevel */
    S_EVENTS,       /* u8 replay, u16 n, n x (u8 type, u8 a, i16 x, i16 y) */
    S_SNAPSHOT,     /* View, as changes from a snapshot the client has (see msg_snapshot) */
} MsgId;

/* The level as the client needs it: tiles at the level start, before any events. */
typedef struct ViewLevel {
    uint8_t no;
    uint8_t mode; /* GameMode */
    char name[LEVEL_NAME_MAX];
    uint8_t w, h;
    uint8_t wall_color;
    uint8_t tiles[LEVEL_H][LEVEL_MAX_W];
    CellPos bonus_spawn[SIM_BONUS_SLOTS];
} ViewLevel;

enum { VS_HALF = 1 }; /* ViewSprite.flags: drawn at 50% (the original's translucent blit) */

/* One image to draw, in the original's screen coordinates (level origin at SIM_ORIGIN_X/Y).
 * id names the game object the sprite belongs to, so the client can interpolate between two
 * snapshots. */
typedef struct ViewSprite {
    uint16_t id;
    uint8_t sheet; /* SheetId */
    uint8_t flags; /* VS_* */
    uint16_t sx, sy;
    uint8_t w, h;
    int16_t x, y;
} ViewSprite;

typedef struct ViewPlayer {
    bool present;
    uint8_t weapon;  /* WEAPON_* */
    uint8_t special; /* BONUS_* or 0 */
    int16_t health;
    int16_t lives;
    int32_t score;
    PlayerMotion motion; /* for the client's prediction of its own players */
} ViewPlayer;

enum { VIEW_PAUSED = 1, VIEW_WON = 2 }; /* View.flags; VIEW_WON: the last level is done */

#define VIEW_MAX_SPRITES                                                                   \
    (SIM_MAX_FUSES + SIM_MAX_BLOOD + SIM_MAX_PLAYERS * (1 + SIM_BULLETS) +                \
     SIM_MAX_BUGS * (1 + SIM_BULLETS) + SIM_MAX_EFFECTS * (1 + SIM_SMOKE))

/* Sprite ids: one range per kind of game object, in slot order. */
enum {
    ID_FUSE = 0,
    ID_BLOOD = ID_FUSE + SIM_MAX_FUSES,
    ID_PLAYER = ID_BLOOD + SIM_MAX_BLOOD,
    ID_PLAYER_BULLET = ID_PLAYER + SIM_MAX_PLAYERS,
    ID_BUG = ID_PLAYER_BULLET + SIM_MAX_PLAYERS * SIM_BULLETS,
    ID_BUG_BULLET = ID_BUG + SIM_MAX_BUGS,
    ID_EFFECT = ID_BUG_BULLET + SIM_MAX_BUGS * SIM_BULLETS,
    ID_END = ID_EFFECT + SIM_MAX_EFFECTS * (1 + SIM_SMOKE),
};
_Static_assert(ID_END == VIEW_MAX_SPRITES, "sprite id ranges");

typedef struct View {
    uint32_t frame;    /* server frame, advances at SIM_HZ even while the game is frozen */
    uint32_t ack_seq;  /* seq of the last input of this client the server has stepped with */
    uint8_t phase;     /* GamePhase */
    uint8_t flags;     /* VIEW_* */
    int8_t shake_x, shake_y;
    ViewPlayer players[SIM_MAX_PLAYERS];
    uint8_t bonus[SIM_BONUS_SLOTS]; /* BONUS_* at the level's bonus spawns, 0 = none */
    uint16_t sprite_count;
    ViewSprite sprites[VIEW_MAX_SPRITES]; /* in drawing order */
} View;

#define NOBODY_SLOT 0xff

/* The players, and the game host: the client that starts the game from the lobby and moves
 * it on after a level, as the original's DirectPlay host did. */
typedef struct Roster {
    bool present[SIM_MAX_PLAYERS];
    char names[SIM_MAX_PLAYERS][NET_NAME_MAX];
    uint8_t host;  /* first player slot of the host's client, or NOBODY_SLOT */
    bool started;  /* false: waiting in the lobby for the host */
    uint8_t mode;  /* GameMode */
} Roster;

/* Building views from the simulation (server side). */
/* Call right after game_start_level: the client applies the level's events to these tiles. */
void view_level_from_game(ViewLevel *vl, const Game *g, int level_no);
void view_from_game(View *v, const Game *g);
/* Append a sprite (if visible and active). */
void view_add_sprite(View *v, int id, const Sprite *s, uint8_t flags);
/* Is this event one the level layer needs (kept for clients joining later)? */
bool event_is_level_event(const GameEvent *e);

/* Encoders: return the packet length, or 0 if it does not fit in cap. */
size_t msg_hello(uint8_t *buf, size_t cap, int n, const char *const names[]);
size_t msg_input(uint8_t *buf, size_t cap, uint32_t seq, uint32_t snapshot, int n, int count,
                 const uint8_t input[][NET_MAX_LOCAL]);
size_t msg_simple(uint8_t *buf, size_t cap, MsgId id); /* C_CONFIRM, C_START */
size_t msg_pause(uint8_t *buf, size_t cap, bool on);
size_t msg_welcome(uint8_t *buf, size_t cap, int n, const uint8_t slots[]);
size_t msg_reject(uint8_t *buf, size_t cap, const char *reason);
size_t msg_roster(uint8_t *buf, size_t cap, const Roster *r);
size_t msg_level(uint8_t *buf, size_t cap, const ViewLevel *vl);
size_t msg_events(uint8_t *buf, size_t cap, bool replay, int n, const GameEvent ev[]);
/* base: a snapshot the client has (fewer than 256 frames older), or NULL for a full one. */
size_t msg_snapshot(uint8_t *buf, size_t cap, const View *v, const View *base);
/* The frame of the snapshot an S_SNAPSHOT packet is encoded against, 0 for none. */
bool snapshot_base_frame(const uint8_t *data, size_t len, uint32_t *frame);

/* Decoders: read the body after the id byte; return false on malformed input. */
bool read_hello(Reader *r, int *version, int *n, char names[][NET_NAME_MAX]);
bool read_input(Reader *r, uint32_t *seq, uint32_t *snapshot, int *n, int *count,
                uint8_t input[NET_INPUT_MAX][NET_MAX_LOCAL]);
bool read_pause(Reader *r, bool *on);
bool read_welcome(Reader *r, int *version, int *n, uint8_t slots[NET_MAX_LOCAL]);
bool read_reject(Reader *r, char *reason, size_t max);
bool read_roster(Reader *r, Roster *out);
bool read_level(Reader *r, ViewLevel *vl);
/* Events go to out (up to max); *n is the count. */
bool read_events(Reader *r, bool *replay, int *n, GameEvent out[], int max);
/* base: the snapshot snapshot_base_frame names (NULL when it names none); fails without it. */
bool read_snapshot(Reader *r, View *v, const View *base);

#endif
