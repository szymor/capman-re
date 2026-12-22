/* The game screen: an embedded server on a thread, the client end of the protocol, the
 * level and HUD, and the panels over the frozen game (DoInitGame 0x4095f0, State_PauseMenu
 * 0x4097c0, GameOver 0x40afc0, UpdateBestScores 0x40ae40). */
#ifndef CAPMAN_CLIENT_PLAY_H
#define CAPMAN_CLIENT_PLAY_H

#include <stdbool.h>
#include <stdint.h>

typedef enum PlayResult {
    PLAY_RUNNING,
    PLAY_TO_MENU,   /* quit, or game over */
    PLAY_COMPLETED, /* the last level is done: the game-completed screen */
} PlayResult;

typedef struct PlayOptions {
    int players;              /* 1 or 2 (hotseat) */
    int first_level;          /* 1..32 */
    const char *custom_level; /* level file played instead, or NULL */
    uint32_t seed;
    bool autoplay;            /* random input and panels closed at once (testing) */
} PlayOptions;

bool play_start(const PlayOptions *opt);
void play_stop(void);
/* *top_ten: the best-score row of a new top ten score, or -1. */
PlayResult play_frame(float dt, int *top_ten);
/* Server frames received so far (for screenshots in tests). */
uint32_t play_frames(void);

#endif
