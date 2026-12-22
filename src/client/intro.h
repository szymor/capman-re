/* The intro (Intro_ctor 0x408210, Intro_Frame 0x408370) and the game-completed screen
 * (Completro_ctor 0x403670, Completro_Frame 0x403870, Completro_CreateSprites 0x403c00). */
#ifndef CAPMAN_CLIENT_INTRO_H
#define CAPMAN_CLIENT_INTRO_H

#include <stdbool.h>

bool intro_start(void);
void intro_stop(void);
/* Returns true when the intro has finished (or a key skipped it). */
bool intro_frame(float dt);

bool completro_start(void);
void completro_stop(void);
/* Returns true when the player leaves (Esc). Enter on the message starts the credits. */
bool completro_frame(float dt);

#endif
