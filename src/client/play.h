/* The game screen: the client end of the protocol, the level and HUD, the panels over the
 * game (DoInitGame 0x4095f0, State_PauseMenu 0x4097c0, GameOver 0x40afc0, UpdateBestScores
 * 0x40ae40), and for network games the CURRENT PLAYERS lobby (Menu_DrawWaitStart 0x40f580).
 *
 * Single player and hotseat run an embedded server on a thread over the loopback transport.
 * A created network game runs the same embedded server, also listening on ENet and answering
 * LAN discovery; a joined game talks to a remote server over ENet. */
#ifndef CAPMAN_CLIENT_PLAY_H
#define CAPMAN_CLIENT_PLAY_H

#include <stdbool.h>
#include <stdint.h>

typedef enum PlayResult {
    PLAY_RUNNING,
    PLAY_TO_MENU,   /* quit, game over, or the connection failed (play_error) */
    PLAY_COMPLETED, /* the last level is done: the game-completed screen */
} PlayResult;

typedef enum PlayKind { PLAY_LOCAL, PLAY_HOST, PLAY_JOIN } PlayKind;

typedef struct PlayOptions {
    PlayKind kind;
    int players;              /* on this computer: 1 or 2 */
    int first_level;          /* 1..32 */
    const char *custom_level; /* level file played instead, or NULL */
    uint32_t seed;
    bool autoplay;            /* random input and panels closed at once (testing) */
    const char *address;      /* PLAY_JOIN: the server */
    uint16_t port;            /* PLAY_JOIN: the server's port; PLAY_HOST: ours */
} PlayOptions;

/* False if the game cannot start; play_error says why. */
bool play_start(const PlayOptions *opt);
void play_stop(void);
/* *top_ten: the best-score row of a new top ten score, or -1. */
PlayResult play_frame(float dt, int *top_ten);
/* After PLAY_TO_MENU or a failed start: up to three lines for the error screen, or NULL. */
const char *const *play_error(void);
/* Server frames received so far (for screenshots in tests). */
uint32_t play_frames(void);

#endif
